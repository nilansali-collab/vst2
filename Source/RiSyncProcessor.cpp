#include "RiSyncProcessor.h"
#include "RiSyncEditor.h"
#include <algorithm>

namespace
{
juce::StringArray durationNames() { return { "1/2 BAR", "1 BAR", "2 BARS", "4 BARS" }; }
juce::StringArray modeNames() { return { "VOX", "INST" }; }
juce::StringArray tailNames() { return { "LONG TAIL", "SHORT TAIL", "EXTRA SHORT", "NO TAIL" }; }
juce::StringArray tremoloDivisionNames()
{
    return { "1 BAR", "1/2", "1/4", "1/8", "1/16", "1/8T", "1/16T" };
}

juce::AudioParameterFloatAttributes twoDecimalFloatAttributes()
{
    return juce::AudioParameterFloatAttributes().withStringFromValueFunction (
        [] (float value, int maximumStringLength)
        {
            const auto formatted = juce::String (value, 2);
            return maximumStringLength > 0
                ? formatted.substring (0, maximumStringLength)
                : formatted;
        });
}

float getValue (const juce::AudioProcessorValueTreeState& state, const char* id)
{
    return state.getRawParameterValue (id)->load (std::memory_order_relaxed);
}
}

RiSyncProcessor::RiSyncProcessor()
    : AudioProcessor (BusesProperties()
        .withInput ("Input", juce::AudioChannelSet::stereo(), true)
        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      parameters (*this, nullptr, "RI-SYNC", createParameters())
{
    formatManager.registerBasicFormats();
    std::string id, error;
    if (! activation::getMachineCopyId (id, error))
    {
        activationError = error;
        return;
    }

    machineCopyId = id;
    const auto file = getActivationFile();
    if (! file.existsAsFile())
        return;

    const auto savedCode = file.loadFileAsString().trim().toStdString();
    if (activation::verifyCode (activationProductId, machineCopyId.toStdString(), savedCode, error))
        activated.store (true, std::memory_order_relaxed);
    else
        activationError = "Saved activation code is invalid for this PC.";
}

RiSyncProcessor::~RiSyncProcessor()
{
    renderThreadPool.removeAllJobs (false, 120000);
}

juce::AudioProcessorValueTreeState::ParameterLayout RiSyncProcessor::createParameterLayout()
{
    return createParameters();
}

juce::AudioProcessorValueTreeState::ParameterLayout RiSyncProcessor::createParameters()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    const auto twoDecimalValues = twoDecimalFloatAttributes();
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "mode", 1 }, "Mode", modeNames(), 0));
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "bars", 1 }, "Length", durationNames(), 0));
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "tail", 1 }, "Tail", tailNames(), 2));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "mix", 1 }, "Riser Level", juce::NormalisableRange<float> (0.0f, 1.0f), 0.9f,
        twoDecimalValues));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "wet", 1 }, "Reverb Amount", juce::NormalisableRange<float> (0.0f, 1.0f), 0.9f,
        twoDecimalValues));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "decay", 1 }, "Reverb Decay", juce::NormalisableRange<float> (0.5f, 12.0f), 4.0f,
        twoDecimalValues));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "drive", 1 }, "Drive", juce::NormalisableRange<float> (0.0f, 1.0f), 0.0f,
        twoDecimalValues));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "driveTone", 1 }, "Drive Tone",
        juce::NormalisableRange<float> (800.0f, 12000.0f, 100.0f), 7000.0f, twoDecimalValues));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "phone", 1 }, "Phone", juce::NormalisableRange<float> (0.0f, 1.0f), 0.0f,
        twoDecimalValues));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "phoneCutoff", 1 }, "Phone Cutoff",
        juce::NormalisableRange<float> (600.0f, 5000.0f, 10.0f), 1800.0f, twoDecimalValues));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "tremolo", 1 }, "Tremolo", juce::NormalisableRange<float> (0.0f, 1.0f), 0.0f,
        twoDecimalValues));
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "tremoloRate", 1 }, "Tremolo Rate",
        juce::NormalisableRange<float> (0.5f, 30.0f, 0.1f), 4.0f, twoDecimalValues));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "tremoloSync", 1 }, "Tremolo Tempo Sync", true));
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "tremoloDivision", 1 }, "Tremolo Division",
        tremoloDivisionNames(), 3));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "cleanSibilance", 1 }, "Sibilance Cleanup", true));
    return layout;
}

void RiSyncProcessor::prepareToPlay (double sampleRate, int)
{
    const auto preparedRate = juce::jmax (22050.0, sampleRate);
    hostSampleRate.store (preparedRate, std::memory_order_relaxed);
    currentSampleRate.store (juce::jlimit (22050.0, 96000.0, preparedRate), std::memory_order_relaxed);
    captureSampleRate.store (preparedRate, std::memory_order_relaxed);
    const auto maximumCaptureSamples = juce::jmax (1, (int) std::round (preparedRate * 48.0));
    captureBuffer.setSize (2, maximumCaptureSamples, false, true, true);
    captureSamples.store (0, std::memory_order_relaxed);
    captureReady.store (false, std::memory_order_relaxed);
    listenRequested.store (false, std::memory_order_relaxed);
    capturing.store (false, std::memory_order_relaxed);
    stopCaptureRequested.store (false, std::memory_order_relaxed);
    transportPlaying.store (false, std::memory_order_relaxed);
    playbackPosition.store (0.0, std::memory_order_relaxed);
    playing.store (false, std::memory_order_relaxed);
}

void RiSyncProcessor::releaseResources()
{
    playing.store (false, std::memory_order_relaxed);
    listenRequested.store (false, std::memory_order_relaxed);
    finishCapture();
}

bool RiSyncProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto input = layouts.getMainInputChannelSet();
    const auto output = layouts.getMainOutputChannelSet();
    return input == output
        && (output == juce::AudioChannelSet::mono() || output == juce::AudioChannelSet::stereo());
}

void RiSyncProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    if (! isActivated())
    {
        buffer.clear();
        midiMessages.clear();
        playing.store (false, std::memory_order_relaxed);
        playbackPosition.store (0.0, std::memory_order_relaxed);
        return;
    }

    const auto captureIdAtBlockStart = captureGeneration.load (std::memory_order_acquire);
    const auto hostIsPlaying = isHostTransportPlaying();
    transportPlaying.store (hostIsPlaying, std::memory_order_relaxed);

    if (listenRequested.load (std::memory_order_relaxed) && hostIsPlaying)
    {
        captureSamples.store (0, std::memory_order_relaxed);
        activeCaptureGeneration.store (captureIdAtBlockStart, std::memory_order_release);
        listenRequested.store (false, std::memory_order_relaxed);
        capturing.store (true, std::memory_order_relaxed);
    }

    if (capturing.load (std::memory_order_relaxed))
    {
        playing.store (false, std::memory_order_relaxed);
        if (! hostIsPlaying)
        {
            finishCapture();
        }
        else if (stopCaptureRequested.exchange (false, std::memory_order_relaxed))
        {
            finishCapture();
        }
        else
        {
            auto captured = captureSamples.load (std::memory_order_relaxed);
            const auto capacity = captureBuffer.getNumSamples();
            const auto samplesToCopy = juce::jmin (buffer.getNumSamples(), capacity - captured);
            const auto inputChannels = juce::jmax (1, getTotalNumInputChannels());
            for (int channel = 0; channel < captureBuffer.getNumChannels(); ++channel)
            {
                const auto inputChannel = juce::jmin (channel, inputChannels - 1);
                for (int sample = 0; sample < samplesToCopy; ++sample)
                    captureBuffer.setSample (channel, captured + sample,
                                             buffer.getSample (inputChannel, sample));
            }
            captured += samplesToCopy;
            if (activeCaptureGeneration.load (std::memory_order_acquire)
                == captureGeneration.load (std::memory_order_acquire))
                captureSamples.store (captured, std::memory_order_release);
            else
            {
                captureSamples.store (0, std::memory_order_release);
                captureReady.store (false, std::memory_order_release);
                capturing.store (false, std::memory_order_release);
            }
            if (captured >= capacity && capturing.load (std::memory_order_acquire))
                finishCapture();
        }
    }

    midiMessages.clear();

    const auto clip = std::atomic_load_explicit (&renderedRiser, std::memory_order_acquire);
    if (clip == nullptr || clip->audio.getNumSamples() == 0
        || ! playing.load (std::memory_order_relaxed))
        return;

    auto position = playbackPosition.load (std::memory_order_relaxed);
    const auto totalSamples = clip->audio.getNumSamples();
    for (int sample = 0; sample < buffer.getNumSamples(); ++sample)
    {
        if (position >= (double) totalSamples)
        {
            if (looping.load (std::memory_order_relaxed))
                position = 0.0;
            else
            {
                playing.store (false, std::memory_order_relaxed);
                for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                    buffer.clear (channel, sample, buffer.getNumSamples() - sample);
                break;
            }
        }
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto sourceChannel = juce::jmin (channel, clip->audio.getNumChannels() - 1);
            const auto leftIndex = juce::jlimit (0, totalSamples - 1, (int) position);
            const auto rightIndex = juce::jmin (leftIndex + 1, totalSamples - 1);
            const auto fraction = (float) (position - leftIndex);
            const auto value = clip->audio.getSample (sourceChannel, leftIndex)
                             + (clip->audio.getSample (sourceChannel, rightIndex)
                                - clip->audio.getSample (sourceChannel, leftIndex)) * fraction;
            buffer.setSample (channel, sample, value);
        }
        position += clip->sampleRate / hostSampleRate.load (std::memory_order_relaxed);
    }
    playbackPosition.store (position, std::memory_order_relaxed);
}

juce::AudioProcessorEditor* RiSyncProcessor::createEditor()
{
    return new RiSyncEditor (*this);
}

void RiSyncProcessor::getStateInformation (juce::MemoryBlock& destination)
{
    auto state = parameters.copyState();
    state.setProperty ("vocalFile", vocalFile.getFullPathName(), nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destination);
}

void RiSyncProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        auto state = juce::ValueTree::fromXml (*xml);
        if (state.hasType (parameters.state.getType()))
        {
            const auto sourcePath = state.getProperty ("vocalFile").toString();
            parameters.replaceState (state);
            if (sourcePath.isNotEmpty())
            {
                juce::String error;
                loadVocalFile (juce::File (sourcePath), error);
            }
        }
    }
}

juce::File RiSyncProcessor::getActivationFile() const
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("HeavenCode")
        .getChildFile ("RiSync")
        .getChildFile (juce::String (AETHERIS_ACTIVATION_VERSION))
        .getChildFile ("activation.dat");
}

bool RiSyncProcessor::activateWithCode (const juce::String& suppliedCode, juce::String& error)
{
    if (machineCopyId.isEmpty())
    {
        error = activationError.isNotEmpty() ? activationError : "Plugin Copy ID is unavailable.";
        return false;
    }

    std::string verificationError;
    const auto code = suppliedCode.trim().toStdString();
    if (! activation::verifyCode (activationProductId, machineCopyId.toStdString(), code, verificationError))
    {
        error = verificationError;
        return false;
    }

    const auto file = getActivationFile();
    const auto directoryResult = file.getParentDirectory().createDirectory();
    if (directoryResult.failed())
    {
        error = "Could not save activation: " + directoryResult.getErrorMessage();
        return false;
    }
    if (! file.replaceWithText (juce::String (code).toUpperCase()))
    {
        error = "Could not save the activation code.";
        return false;
    }

    activationError.clear();
    activated.store (true, std::memory_order_relaxed);
    return true;
}

bool RiSyncProcessor::loadVocalFile (const juce::File& file, juce::String& error)
{
    if (isListening() || isRendering())
    {
        error = "Wait for the current capture or render to finish before loading another source.";
        return false;
    }

    std::unique_ptr<juce::AudioFormatReader> reader (formatManager.createReaderFor (file));
    if (reader == nullptr)
    {
        error = "Could not open that audio file. Choose WAV, AIFF, or another supported format.";
        vocalSourceError = error;
        return false;
    }
    if (reader->lengthInSamples <= 0 || reader->lengthInSamples > (juce::int64) reader->sampleRate * 60 * 3)
    {
        error = "The source audio must be between 0 and 3 minutes long.";
        vocalSourceError = error;
        return false;
    }

    const auto channels = juce::jlimit (1, 2, (int) reader->numChannels);
    juce::AudioBuffer<float> loaded (channels, (int) reader->lengthInSamples);
    loaded.clear();
    if (! reader->read (&loaded, 0, loaded.getNumSamples(), 0, true, channels > 1))
    {
        error = "Could not read the selected audio file.";
        vocalSourceError = error;
        return false;
    }

    clearRenderedRiser();
    stopRiser();
    vocalFile = file;
    captureReady.store (false, std::memory_order_relaxed);
    sourceSampleRate = reader->sampleRate;
    vocalSourceError.clear();
    setVocalSource (std::make_shared<juce::AudioBuffer<float>> (std::move (loaded)));
    return true;
}

void RiSyncProcessor::clearAudio()
{
    captureGeneration.fetch_add (1, std::memory_order_acq_rel);
    listenRequested.store (false, std::memory_order_release);
    stopCaptureRequested.store (false, std::memory_order_release);
    capturing.store (false, std::memory_order_release);
    captureReady.store (false, std::memory_order_release);
    captureSamples.store (0, std::memory_order_release);
    clearRenderedRiser();
    setVocalSource ({});
    vocalFile = {};
    vocalSourceError.clear();
    sourceSampleRate = captureSampleRate.load (std::memory_order_relaxed);
}

bool RiSyncProcessor::startListening()
{
    if (! isActivated() || isListening() || isRendering() || captureBuffer.getNumSamples() == 0)
        return false;

    captureGeneration.fetch_add (1, std::memory_order_acq_rel);
    stopRiser();
    clearRenderedRiser();
    setVocalSource ({});
    vocalFile = {};
    vocalSourceError.clear();
    sourceSampleRate = captureSampleRate.load (std::memory_order_relaxed);
    captureSamples.store (0, std::memory_order_relaxed);
    captureReady.store (false, std::memory_order_relaxed);
    stopCaptureRequested.store (false, std::memory_order_relaxed);
    renderCompletionReady.store (false, std::memory_order_relaxed);
    playing.store (false, std::memory_order_relaxed);
    listenRequested.store (true, std::memory_order_release);
    return true;
}

void RiSyncProcessor::stopListening()
{
    const auto wasArmed = listenRequested.exchange (false, std::memory_order_relaxed);
    if (capturing.load (std::memory_order_relaxed))
        stopCaptureRequested.store (true, std::memory_order_release);
    else if (wasArmed)
        captureReady.store (true, std::memory_order_release);
}

bool RiSyncProcessor::isListening() const noexcept
{
    return listenRequested.load (std::memory_order_relaxed)
        || capturing.load (std::memory_order_relaxed);
}

bool RiSyncProcessor::generateCapturedRiser (juce::String& error)
{
    if (! captureReady.exchange (false, std::memory_order_acquire))
    {
        error = "Play audio on the track while LISTEN is active, then pause playback.";
        return false;
    }

    const auto sampleCount = captureSamples.load (std::memory_order_acquire);
    if (sampleCount <= 0)
    {
        error = "No audio was captured. Play the track while LISTEN is active.";
        return false;
    }

    auto capturedAudio = std::make_shared<juce::AudioBuffer<float>> (2, sampleCount);
    for (int channel = 0; channel < capturedAudio->getNumChannels(); ++channel)
        capturedAudio->copyFrom (channel, 0, captureBuffer, channel, 0, sampleCount);

    vocalFile = {};
    const auto capturedRate = captureSampleRate.load (std::memory_order_relaxed);
    sourceSampleRate = capturedRate;
    vocalSourceError.clear();
    setVocalSource (std::move (capturedAudio));
    const auto sharedSource = std::atomic_load_explicit (&vocalSource, std::memory_order_acquire);
    return queueRiserRender (sharedSource, capturedRate, error);
}

bool RiSyncProcessor::isHostTransportPlaying() const
{
    if (auto* currentPlayHead = getPlayHead())
        if (auto position = currentPlayHead->getPosition())
            return position->getIsPlaying();
    return false;
}

void RiSyncProcessor::finishCapture() noexcept
{
    listenRequested.store (false, std::memory_order_relaxed);
    stopCaptureRequested.store (false, std::memory_order_relaxed);
    const auto hadCaptureSession = capturing.exchange (false, std::memory_order_acq_rel);
    if (hadCaptureSession
        && activeCaptureGeneration.load (std::memory_order_acquire)
            == captureGeneration.load (std::memory_order_acquire))
        captureReady.store (true, std::memory_order_release);
    if (activeCaptureGeneration.load (std::memory_order_acquire)
        != captureGeneration.load (std::memory_order_acquire))
        captureReady.store (false, std::memory_order_release);
}

bool RiSyncProcessor::generateRiser (juce::String& error)
{
    const auto source = std::atomic_load_explicit (&vocalSource, std::memory_order_acquire);
    if (source == nullptr || source->getNumSamples() == 0)
    {
        error = vocalSourceError.isNotEmpty()
            ? vocalSourceError
            : "Capture or import source audio before generating a reverse reverb.";
        return false;
    }

    return queueRiserRender (source, sourceSampleRate, error);
}

bool RiSyncProcessor::queueRiserRender (std::shared_ptr<const juce::AudioBuffer<float>> source,
                                        double sourceRate,
                                        juce::String& error)
{
    if (! isActivated())
    {
        error = "Activate Aetheris before rendering audio.";
        return false;
    }

    if (source == nullptr || source->getNumSamples() <= 0)
    {
        error = "The audio source is empty.";
        return false;
    }

    if (rendering.exchange (true, std::memory_order_acq_rel))
    {
        error = "A riser render is already in progress.";
        return false;
    }

    renderCompletionReady.store (false, std::memory_order_relaxed);
    {
        const juce::ScopedLock lock (renderStatusLock);
        renderStatus.clear();
    }
    const auto settings = getRenderSettings();
    const auto outputRate = currentSampleRate.load (std::memory_order_relaxed);
    const auto renderId = renderGeneration.load (std::memory_order_acquire);
    renderThreadPool.addJob ([this, source = std::move (source), sourceRate, outputRate, settings, renderId]
    {
        renderRiserOffline (source, sourceRate, outputRate, settings, renderId);
    });
    return true;
}

void RiSyncProcessor::renderRiserOffline (std::shared_ptr<const juce::AudioBuffer<float>> source,
                                          double sourceRate,
                                          double outputRate,
                                          risync::RenderSettings settings,
                                          std::uint64_t renderId)
{
    juce::String error;
    auto clip = std::make_shared<RenderedClip>();
    clip->audio = risync::render (source.get(), sourceRate, outputRate, settings);
    clip->sampleRate = outputRate;
    const auto renderRate = juce::jlimit (22050.0, 96000.0, outputRate);
    const auto bpm = juce::jlimit (40.0, 300.0, settings.bpm > 0.0 ? settings.bpm : 120.0);
    const auto bars = juce::jlimit (0.5, 8.0, settings.bars);
    clip->riserSamples = juce::jmin (clip->audio.getNumSamples(),
        juce::jmax (1, (int) std::round (bars * 4.0 * 60.0 / bpm * renderRate)));
    if (clip->audio.getNumSamples() <= 0)
    {
        error = "Could not render the reverse reverb.";
    }

    {
        const juce::ScopedLock resultLock (renderedRiserLock);
        if (renderId == renderGeneration.load (std::memory_order_acquire))
        {
            if (error.isEmpty() && clip->audio.getNumSamples() > 0)
                setRenderedRiserLocked (std::move (clip));
            else if (error.isEmpty())
                error = "Could not render the reverse reverb.";
            {
                const juce::ScopedLock statusLock (renderStatusLock);
                renderStatus = error;
            }
            renderCompletionReady.store (true, std::memory_order_release);
        }
    }
    rendering.store (false, std::memory_order_release);
}

bool RiSyncProcessor::takeRenderCompletion (juce::String& message)
{
    if (! renderCompletionReady.exchange (false, std::memory_order_acq_rel))
        return false;
    const juce::ScopedLock lock (renderStatusLock);
    message = renderStatus;
    return true;
}

risync::RenderSettings RiSyncProcessor::getRenderSettings() const
{
    risync::RenderSettings settings;
    settings.mode = (int) getValue (parameters, "mode") == 0
        ? risync::SourceMode::vocal : risync::SourceMode::instrument;
    const auto index = juce::jlimit (0, 3, juce::roundToInt (getValue (parameters, "bars")));
    static constexpr double durations[] = { 0.5, 1.0, 2.0, 4.0 };
    settings.bars = durations[index];
    settings.tailMode = juce::jlimit (0, 3, juce::roundToInt (getValue (parameters, "tail")));
    settings.bpm = getHostBpm();
    settings.outputGain = getValue (parameters, "mix");
    settings.wet = getValue (parameters, "wet");
    settings.decaySeconds = getValue (parameters, "decay");
    settings.drive = getValue (parameters, "drive");
    settings.driveToneHz = getValue (parameters, "driveTone");
    settings.phone = getValue (parameters, "phone");
    settings.phoneCutoffHz = getValue (parameters, "phoneCutoff");
    settings.tremolo = getValue (parameters, "tremolo");
    settings.tremoloRateHz = getValue (parameters, "tremoloRate");
    settings.tremoloSync = getValue (parameters, "tremoloSync") > 0.5f;
    settings.tremoloDivision = juce::roundToInt (getValue (parameters, "tremoloDivision"));
    settings.cleanSibilance = getValue (parameters, "cleanSibilance") > 0.5f;
    return settings;
}

double RiSyncProcessor::getHostBpm() const
{
    if (auto* currentPlayHead = getPlayHead())
        if (auto position = currentPlayHead->getPosition())
            if (auto bpm = position->getBpm())
                return juce::jlimit (40.0, 300.0, *bpm);
    return 120.0;
}

bool RiSyncProcessor::exportRiser (const juce::File& file, juce::String& error) const
{
    const auto clip = std::atomic_load_explicit (&renderedRiser, std::memory_order_acquire);
    if (clip == nullptr)
    {
        error = "Capture or import audio and wait for the riser to render before exporting.";
        return false;
    }
    return writeWaveFile (file, clip->audio, clip->sampleRate, error);
}

bool RiSyncProcessor::writeWaveFile (const juce::File& file,
                                    const juce::AudioBuffer<float>& audio,
                                    double sampleRate,
                                    juce::String& error) const
{
    if (! file.getParentDirectory().createDirectory().wasOk())
    {
        error = "Could not create the export folder.";
        return false;
    }
    auto stream = file.createOutputStream();
    if (stream == nullptr)
    {
        error = "Could not create the WAV file.";
        return false;
    }

    juce::WavAudioFormat format;
    auto* rawWriter = format.createWriterFor (stream.get(), sampleRate,
                                               (unsigned int) audio.getNumChannels(), 24, {}, 0);
    if (rawWriter == nullptr)
    {
        error = "Could not initialize the WAV writer.";
        return false;
    }
    stream.release();
    std::unique_ptr<juce::AudioFormatWriter> writer (rawWriter);
    if (! writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()))
    {
        error = "Could not write the WAV audio.";
        return false;
    }
    writer.reset();
    return true;
}

std::shared_ptr<const juce::AudioBuffer<float>> RiSyncProcessor::getRenderedRiser() const
{
    const auto clip = std::atomic_load_explicit (&renderedRiser, std::memory_order_acquire);
    return clip != nullptr
        ? std::shared_ptr<const juce::AudioBuffer<float>> (clip, &clip->audio)
        : std::shared_ptr<const juce::AudioBuffer<float>> {};
}

std::shared_ptr<const juce::AudioBuffer<float>> RiSyncProcessor::getSourceAudio() const
{
    return std::atomic_load_explicit (&vocalSource, std::memory_order_acquire);
}

int RiSyncProcessor::getRenderedRiserSamples() const
{
    const auto clip = std::atomic_load_explicit (&renderedRiser, std::memory_order_acquire);
    return clip != nullptr ? clip->riserSamples : 0;
}

void RiSyncProcessor::setRenderedRiserLocked (std::shared_ptr<RenderedClip> audio)
{
    const auto restartPreview = playing.exchange (false, std::memory_order_acq_rel);
    retiredRisers.erase (std::remove_if (retiredRisers.begin(), retiredRisers.end(),
                                         [] (const auto& item) { return item.use_count() == 1; }),
                         retiredRisers.end());
    const auto previous = std::atomic_load_explicit (&renderedRiser, std::memory_order_acquire);
    if (previous != nullptr)
        retiredRisers.push_back (previous);
    std::atomic_store_explicit (&renderedRiser, std::move (audio), std::memory_order_release);
    playbackPosition.store (0.0, std::memory_order_relaxed);
    playing.store (restartPreview, std::memory_order_release);
}

void RiSyncProcessor::clearRenderedRiser()
{
    renderGeneration.fetch_add (1, std::memory_order_acq_rel);
    stopRiser();
    playbackPosition.store (0.0, std::memory_order_relaxed);
    const juce::ScopedLock resultLock (renderedRiserLock);
    setRenderedRiserLocked ({});
    playing.store (false, std::memory_order_release);
    looping.store (false, std::memory_order_release);
    {
        const juce::ScopedLock statusLock (renderStatusLock);
        renderStatus.clear();
    }
    renderCompletionReady.store (false, std::memory_order_release);
}

void RiSyncProcessor::setVocalSource (std::shared_ptr<juce::AudioBuffer<float>> audio)
{
    retiredSources.erase (std::remove_if (retiredSources.begin(), retiredSources.end(),
                                          [] (const auto& item) { return item.use_count() == 1; }),
                          retiredSources.end());
    const auto previous = std::atomic_load_explicit (&vocalSource, std::memory_order_acquire);
    if (previous != nullptr)
        retiredSources.push_back (previous);
    std::atomic_store_explicit (&vocalSource, std::move (audio), std::memory_order_release);
}

bool RiSyncProcessor::playRiser (bool loop)
{
    const auto clip = std::atomic_load_explicit (&renderedRiser, std::memory_order_acquire);
    if (! isActivated() || clip == nullptr)
        return false;
    looping.store (loop, std::memory_order_relaxed);
    playbackPosition.store (0, std::memory_order_relaxed);
    playing.store (true, std::memory_order_relaxed);
    return true;
}
