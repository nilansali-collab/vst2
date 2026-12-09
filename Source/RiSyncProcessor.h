#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "Activation.h"
#include "RiserEngine.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

class RiSyncProcessor : public juce::AudioProcessor
{
public:
    static constexpr char activationProductId[] =
        "com.heavencode.risync.v" AETHERIS_ACTIVATION_VERSION;

    RiSyncProcessor();
    ~RiSyncProcessor() override;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    juce::AudioProcessorValueTreeState parameters;

    void prepareToPlay (double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Aetheris"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 48.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& destination) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    bool isActivated() const noexcept { return activated.load (std::memory_order_relaxed); }
    juce::String getCopyId() const { return machineCopyId; }
    juce::String getActivationError() const { return activationError; }
    bool activateWithCode (const juce::String& suppliedCode, juce::String& error);
    juce::File getActivationFile() const;

    bool loadVocalFile (const juce::File& file, juce::String& error);
    void clearAudio();
    juce::File getVocalFile() const { return vocalFile; }
    juce::String getVocalSourceError() const { return vocalSourceError; }
    bool startListening();
    void stopListening();
    bool isListening() const noexcept;
    bool isTransportPlaying() const noexcept { return transportPlaying.load (std::memory_order_relaxed); }
    bool hasCaptureReady() const noexcept { return captureReady.load (std::memory_order_acquire); }
    bool generateCapturedRiser (juce::String& error);
    bool generateRiser (juce::String& error);
    bool isRendering() const noexcept { return rendering.load (std::memory_order_acquire); }
    bool takeRenderCompletion (juce::String& message);
    bool exportRiser (const juce::File& file, juce::String& error) const;
    std::shared_ptr<const juce::AudioBuffer<float>> getRenderedRiser() const;
    std::shared_ptr<const juce::AudioBuffer<float>> getSourceAudio() const;
    int getRenderedRiserSamples() const;
    double getPlaybackPositionSamples() const noexcept
    {
        return playbackPosition.load (std::memory_order_relaxed);
    }
    double getHostBpm() const;

    bool playRiser (bool loop);
    void stopRiser() noexcept { playing.store (false, std::memory_order_relaxed); }
    void setLooping (bool shouldLoop) noexcept { looping.store (shouldLoop, std::memory_order_relaxed); }
    bool isPlaying() const noexcept { return playing.load (std::memory_order_relaxed); }
    bool isLooping() const noexcept { return looping.load (std::memory_order_relaxed); }

private:
    struct RenderedClip
    {
        juce::AudioBuffer<float> audio;
        double sampleRate = 44100.0;
        int riserSamples = 0;
        int sourceSamples = 0;
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameters();
    risync::RenderSettings getRenderSettings() const;
    bool queueRiserRender (std::shared_ptr<const juce::AudioBuffer<float>> source,
                           double sourceRate,
                           juce::String& error);
    void renderRiserOffline (std::shared_ptr<const juce::AudioBuffer<float>> source,
                             double sourceRate,
                             double outputRate,
                             risync::RenderSettings settings,
                             std::uint64_t renderId);
    bool isHostTransportPlaying() const;
    void finishCapture() noexcept;
    bool writeWaveFile (const juce::File& file,
                        const juce::AudioBuffer<float>& audio,
                        double sampleRate,
                        juce::String& error) const;
    void setRenderedRiserLocked (std::shared_ptr<RenderedClip> audio);
    void clearRenderedRiser();
    void setVocalSource (std::shared_ptr<juce::AudioBuffer<float>> audio);

    juce::AudioFormatManager formatManager;
    juce::File vocalFile;
    juce::AudioBuffer<float> captureBuffer;
    juce::ThreadPool renderThreadPool { 1 };
    std::shared_ptr<RenderedClip> renderedRiser;
    std::vector<std::shared_ptr<RenderedClip>> retiredRisers;
    std::shared_ptr<juce::AudioBuffer<float>> vocalSource;
    std::vector<std::shared_ptr<juce::AudioBuffer<float>>> retiredSources;
    juce::CriticalSection renderedRiserLock;
    juce::String machineCopyId, activationError, vocalSourceError;
    std::atomic<bool> activated { false };
    std::atomic<bool> playing { false }, looping { false };
    std::atomic<bool> listenRequested { false }, capturing { false }, captureReady { false };
    std::atomic<bool> stopCaptureRequested { false };
    std::atomic<bool> transportPlaying { false };
    std::atomic<bool> rendering { false }, renderCompletionReady { false };
    std::atomic<int> captureSamples { 0 };
    std::atomic<std::uint64_t> renderGeneration { 0 }, captureGeneration { 0 },
                               activeCaptureGeneration { 0 };
    std::atomic<double> playbackPosition { 0.0 };
    juce::CriticalSection renderStatusLock;
    juce::String renderStatus;
    std::atomic<double> currentSampleRate { 44100.0 };
    std::atomic<double> hostSampleRate { 44100.0 };
    double sourceSampleRate = 44100.0;
    std::atomic<double> captureSampleRate { 44100.0 };
};
