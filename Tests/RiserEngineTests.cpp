#include "../Source/RiserEngine.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>

static void require (bool condition, const char* message)
{
    if (! condition)
    {
        std::fprintf (stderr, "%s\n", message);
        std::exit (1);
    }
}

int main()
{
    constexpr double sampleRate = 44100.0;
    constexpr int sourceSamples = 4096;
    juce::AudioBuffer<float> monoSource (1, sourceSamples);
    monoSource.clear();
    monoSource.setSample (0, 0, 0.8f);
    for (int i = 1; i < sourceSamples; ++i)
    {
        const auto time = (float) i / (float) sampleRate;
        const auto envelope = std::exp (-time * 8.0f);
        const auto piano = std::sin (2.0f * juce::MathConstants<float>::pi * 220.0f * time)
                         + 0.35f * std::sin (2.0f * juce::MathConstants<float>::pi * 440.0f * time)
                         + 0.12f * std::sin (2.0f * juce::MathConstants<float>::pi * 660.0f * time);
        monoSource.setSample (0, i, 0.18f * envelope * piano);
    }

    risync::RenderSettings settings;
    settings.mode = risync::SourceMode::instrument;
    settings.bars = 1;
    settings.bpm = 120.0;
    settings.tailMode = 0;
    settings.decaySeconds = 2.0f;
    settings.wet = 0.8f;
    settings.outputGain = 0.7f;
    settings.cleanSibilance = true;

    auto monoResult = risync::render (&monoSource, sampleRate, sampleRate, settings);
    constexpr int riserSamples = 88200;
    const auto reverbTailSamples = (int) std::round (settings.decaySeconds * sampleRate);
    const auto reverbReleaseSamples = (int) std::round (0.2 * sampleRate);
    const auto expectedSamples = riserSamples + reverbTailSamples + reverbReleaseSamples - 1;
    require (monoResult.getNumChannels() == 1, "Mono input must produce mono output.");
    require (monoResult.getNumSamples() == expectedSamples,
             "Rendered output must contain only the rise and its reverb tail.");

    auto shortSettings = settings;
    shortSettings.bars = 0.5;
    auto halfBarResult = risync::render (&monoSource, sampleRate, sampleRate, shortSettings);
    const auto halfBarSamples = (int) std::round (0.5 * 4.0 * 60.0 / settings.bpm * sampleRate);
    require (halfBarResult.getNumSamples()
                 == halfBarSamples + reverbTailSamples + reverbReleaseSamples - 1,
             "A half-bar duration must shorten the rise while retaining its reverb tail.");

    auto extraShortSettings = settings;
    extraShortSettings.tailMode = 2;
    auto extraShortResult = risync::render (&monoSource, sampleRate, sampleRate, extraShortSettings);
    require (extraShortResult.getNumSamples()
                 == riserSamples + (int) std::round (0.25 * sampleRate)
                    + reverbReleaseSamples - 1,
             "Extra-short tail mode must render only a brief reverb tail.");
    auto shortTailSettings = settings;
    shortTailSettings.tailMode = 1;
    auto shortTailResult = risync::render (&monoSource, sampleRate, sampleRate, shortTailSettings);
    require (shortTailResult.getNumSamples()
                 == riserSamples + (int) std::round (sampleRate)
                    + reverbReleaseSamples - 1,
             "Short-tail mode must be shorter than the full reverb decay.");
    auto noTailSettings = settings;
    noTailSettings.tailMode = 3;
    auto noTailResult = risync::render (&monoSource, sampleRate, sampleRate, noTailSettings);
    require (noTailResult.getNumSamples() == riserSamples,
             "No-tail mode must output only the reverse swell.");
    require (std::abs (noTailResult.getSample (0, riserSamples - 1)) < 1.0e-8f,
             "No-tail mode must end with a short click-free fade.");

    float swellPeak = 0.0f;
    double earlyEnergy = 0.0;
    double lateEnergy = 0.0;
    for (int i = 0; i < riserSamples; ++i)
    {
        const auto sample = monoResult.getSample (0, i);
        require (std::isfinite (sample), "The reverse reverb contains a non-finite sample.");
        swellPeak = juce::jmax (swellPeak, std::abs (sample));
        if (i >= riserSamples / 10 && i < riserSamples * 4 / 10)
            earlyEnergy += sample * sample;
        if (i >= riserSamples * 6 / 10 && i < riserSamples * 9 / 10)
            lateEnergy += sample * sample;
    }
    require (swellPeak > 0.005f, "A piano-like input must create an audible reverse reverb swell.");
    require (lateEnergy > earlyEnergy,
             "The reversed wet reverb should grow toward the original onset.");
    double endingReverbEnergy = 0.0;
    const auto edgeFadeSamples = (int) std::round (sampleRate * 0.005);
    for (int i = riserSamples - edgeFadeSamples; i < riserSamples; ++i)
        endingReverbEnergy += monoResult.getSample (0, i) * monoResult.getSample (0, i);
    require (endingReverbEnergy > 1.0e-8,
             "The rise must end with audible reversed reverb, not a fade-to-silence gap.");
    double appendedDryDifference = 0.0;
    for (int i = 0; i < sourceSamples; ++i)
        appendedDryDifference += std::abs (monoResult.getSample (0, riserSamples + i)
                                           - monoSource.getSample (0, i));
    require (appendedDryDifference > 0.01,
             "The captured original must not be appended or mixed into the generated riser.");

    double earlyTailEnergy = 0.0;
    double lateTailEnergy = 0.0;
    const auto tailWindow = (int) std::round (0.1 * sampleRate);
    for (int i = 0; i < tailWindow; ++i)
    {
        const auto early = monoResult.getSample (0, riserSamples + i);
        const auto late = monoResult.getSample (0, expectedSamples - tailWindow + i);
        earlyTailEnergy += early * early;
        lateTailEnergy += late * late;
    }
    require (earlyTailEnergy > lateTailEnergy,
             "The reverb after the rise must spread out and decay naturally.");
    require (std::abs (monoResult.getSample (0, expectedSamples - 1)) < 1.0e-8f,
             "The generated reverb tail must fade smoothly to silence.");
    for (const auto* result : { &monoResult, &shortTailResult, &extraShortResult })
    {
        double releaseEnergy = 0.0;
        const auto releaseStart = result->getNumSamples() - reverbReleaseSamples;
        for (int sample = releaseStart; sample < result->getNumSamples(); ++sample)
        {
            const auto value = result->getSample (0, sample);
            releaseEnergy += value * value;
        }
        require (releaseEnergy > 1.0e-10,
                 "Long, short, and extra-short tails must retain an audible reverb release.");
        require (std::abs (result->getSample (0, result->getNumSamples() - 1)) < 1.0e-8f,
                 "Every selected reverb tail must smoothly fade to silence.");
    }

    juce::AudioBuffer<float> quietSource (1, sourceSamples);
    for (int i = 0; i < sourceSamples; ++i)
        quietSource.setSample (0, i, monoSource.getSample (0, i) * 0.01f);
    auto quietResult = risync::render (&quietSource, sampleRate, sampleRate, settings);
    float quietSwellPeak = 0.0f;
    for (int i = 0; i < riserSamples; ++i)
        quietSwellPeak = juce::jmax (quietSwellPeak, std::abs (quietResult.getSample (0, i)));
    require (quietSwellPeak > 0.07f,
             "Quiet source audio must still produce a clearly audible normalized swell.");

    juce::AudioBuffer<float> stereoSource (2, sourceSamples);
    for (int i = 0; i < sourceSamples; ++i)
    {
        const auto sample = monoSource.getSample (0, i);
        stereoSource.setSample (0, i, sample);
        stereoSource.setSample (1, i, sample * 0.6f + 0.03f * std::sin ((float) i * 0.07f));
    }
    settings.mode = risync::SourceMode::vocal;
    auto stereoResult = risync::render (&stereoSource, sampleRate, sampleRate, settings);
    require (stereoResult.getNumChannels() == 2, "Stereo input must produce stereo output.");
    require (stereoResult.getNumSamples() == expectedSamples,
             "Stereo output must contain only the rise and its reverb tail.");

    auto tempWav = juce::File::createTempFile (".wav");
    auto outputStream = tempWav.createOutputStream();
    require (outputStream != nullptr, "Could not create the generated-audio WAV test file.");
    juce::WavAudioFormat wavFormat;
    auto* rawWriter = wavFormat.createWriterFor (outputStream.get(), sampleRate, 1, 24, {}, 0);
    require (rawWriter != nullptr, "Could not create the generated-audio WAV writer.");
    outputStream.release();
    std::unique_ptr<juce::AudioFormatWriter> writer (rawWriter);
    require (writer->writeFromAudioSampleBuffer (monoResult, 0, monoResult.getNumSamples()),
             "Could not write the generated reverse-reverb WAV.");
    writer.reset();
    juce::AudioFormatManager formatManager;
    formatManager.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formatManager.createReaderFor (tempWav));
    require (reader != nullptr && reader->lengthInSamples == monoResult.getNumSamples(),
             "The generated WAV must contain the complete swell and reverb tail.");
    juce::AudioBuffer<float> wavTail (1, 256);
    require (reader->read (&wavTail, 0, 256, riserSamples, true, false),
             "Could not read the reverb tail from the generated WAV.");
    for (int i = 0; i < 256; ++i)
        require (std::abs (wavTail.getSample (0, i)
                           - monoResult.getSample (0, riserSamples + i)) < 1.0e-5f,
                 "Exported WAV must retain the trailing reverb tail.");
    reader.reset();
    require (tempWav.deleteFile(), "Could not remove the temporary generated-audio WAV.");

    juce::AudioBuffer<float> sibilantSource (1, sourceSamples);
    for (int i = 0; i < sourceSamples; ++i)
    {
        const auto time = (float) i / (float) sampleRate;
        sibilantSource.setSample (0, i, 0.35f * std::sin (
            2.0f * juce::MathConstants<float>::pi * 8000.0f * time));
    }
    settings.mode = risync::SourceMode::vocal;
    settings.cleanSibilance = true;
    auto cleanedVocal = risync::render (&sibilantSource, sampleRate, sampleRate, settings);
    settings.cleanSibilance = false;
    auto uncleanedVocal = risync::render (&sibilantSource, sampleRate, sampleRate, settings);
    float sibilanceDifference = 0.0f;
    for (int i = 0; i < riserSamples; ++i)
        sibilanceDifference += std::abs (cleanedVocal.getSample (0, i)
                                         - uncleanedVocal.getSample (0, i));
    require (sibilanceDifference > 0.01f,
             "Vocal sibilance cleanup must change the wet reverse reverb.");
    settings.mode = risync::SourceMode::instrument;
    settings.cleanSibilance = true;
    auto untreatedInstrument = risync::render (&sibilantSource, sampleRate, sampleRate, settings);
    float instrumentModeDifference = 0.0f;
    for (int i = 0; i < riserSamples; ++i)
        instrumentModeDifference += std::abs (untreatedInstrument.getSample (0, i)
                                               - uncleanedVocal.getSample (0, i));
    require (instrumentModeDifference < 1.0e-5f,
             "Instrument mode must bypass vocal-only sibilance processing.");

    settings.mode = risync::SourceMode::instrument;
    settings.decaySeconds = 0.5f;
    auto shortDecay = risync::render (&monoSource, sampleRate, sampleRate, settings);
    settings.decaySeconds = 2.0f;
    auto longDecay = risync::render (&monoSource, sampleRate, sampleRate, settings);
    float decayDifference = 0.0f;
    for (int i = 0; i < riserSamples; ++i)
        decayDifference += std::abs (shortDecay.getSample (0, i) - longDecay.getSample (0, i));
    require (decayDifference > 0.01f,
             "The decay control must audibly change the generated reverse reverb.");

    auto effectSettings = settings;
    effectSettings.mode = risync::SourceMode::instrument;
    effectSettings.phone = 0.0f;
    effectSettings.drive = 0.0f;
    effectSettings.tremolo = 0.0f;
    effectSettings.cleanSibilance = false;
    const auto effectBaseline = risync::render (&monoSource, sampleRate, sampleRate, effectSettings);
    auto effectDifference = [&] (const risync::RenderSettings& changedSettings)
    {
        const auto changed = risync::render (&monoSource, sampleRate, sampleRate, changedSettings);
        double difference = 0.0;
        for (int i = 0; i < effectBaseline.getNumSamples(); ++i)
            difference += std::abs (effectBaseline.getSample (0, i) - changed.getSample (0, i));
        return difference;
    };

    auto changedEffectSettings = effectSettings;
    changedEffectSettings.phone = 0.75f;
    require (effectDifference (changedEffectSettings) > 0.01,
             "Phone must audibly change the generated rise and reverb tail.");
    changedEffectSettings = effectSettings;
    changedEffectSettings.drive = 0.75f;
    require (effectDifference (changedEffectSettings) > 0.01,
             "Drive must audibly change the generated rise and reverb tail.");
    changedEffectSettings = effectSettings;
    changedEffectSettings.tremolo = 0.75f;
    require (effectDifference (changedEffectSettings) > 0.01,
             "Tremolo must audibly change the generated rise and reverb tail.");

    auto optionDifference = [&] (risync::RenderSettings first, risync::RenderSettings second)
    {
        const auto firstRender = risync::render (&monoSource, sampleRate, sampleRate, first);
        const auto secondRender = risync::render (&monoSource, sampleRate, sampleRate, second);
        double difference = 0.0;
        for (int i = 0; i < firstRender.getNumSamples(); ++i)
            difference += std::abs (firstRender.getSample (0, i) - secondRender.getSample (0, i));
        return difference;
    };

    auto optionA = effectSettings;
    auto optionB = effectSettings;
    optionA.phone = optionB.phone = 0.75f;
    optionA.phoneCutoffHz = 800.0f;
    optionB.phoneCutoffHz = 4500.0f;
    require (optionDifference (optionA, optionB) > 0.01,
             "The Phone tone slider must change its filtered output.");
    optionA = effectSettings;
    optionB = effectSettings;
    optionA = effectSettings;
    optionB = effectSettings;
    optionA.drive = optionB.drive = 0.75f;
    optionA.driveToneHz = 1000.0f;
    optionB.driveToneHz = 11000.0f;
    require (optionDifference (optionA, optionB) > 0.01,
             "The Drive tone slider must change its shaped output.");
    optionA = effectSettings;
    optionB = effectSettings;
    optionA.tremolo = optionB.tremolo = 0.75f;
    optionA.tremoloSync = optionB.tremoloSync = false;
    optionA.tremoloRateHz = 1.0f;
    optionB.tremoloRateHz = 10.0f;
    require (optionDifference (optionA, optionB) > 0.01,
             "The Tremolo rate slider must change its modulation.");

    auto syncedTremolo = effectSettings;
    syncedTremolo.tremolo = 0.75f;
    syncedTremolo.tremoloSync = true;
    syncedTremolo.tremoloDivision = 3;
    syncedTremolo.bpm = 120.0;
    require (std::abs (risync::getTremoloRateHz (syncedTremolo) - 4.0f) < 1.0e-5f,
             "The Tremolo eighth-note lock must resolve from 120 BPM.");
    syncedTremolo.bpm = 90.0;
    require (std::abs (risync::getTremoloRateHz (syncedTremolo) - 3.0f) < 1.0e-5f,
             "The Tremolo locked rate must follow host BPM changes.");
    require (std::abs (risync::getTremoloDivisionRateHz (120.0, 5) - 6.0f) < 1.0e-5f
             && std::abs (risync::getTremoloDivisionRateHz (120.0, 6) - 12.0f) < 1.0e-5f,
             "Triplet Tremolo slider magnets must resolve to their BPM-derived rates.");

    settings.wet = 0.0f;
    auto dryOnlyRiser = risync::render (&monoSource, sampleRate, sampleRate, settings);
    float zeroWetPeak = 0.0f;
    for (int i = 0; i < dryOnlyRiser.getNumSamples(); ++i)
        zeroWetPeak = juce::jmax (zeroWetPeak, std::abs (dryOnlyRiser.getSample (0, i)));
    require (zeroWetPeak == 0.0f,
             "A zero reverb amount must silence the rise and its reverb tail.");

    require (risync::render (nullptr, 0.0, sampleRate, settings).getNumSamples() == 0,
             "No input must not produce an unrelated synth or noise riser.");
}
