#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <algorithm>
#include <cmath>
#include <memory>

namespace risync
{
enum class SourceMode
{
    vocal,
    instrument
};

struct RenderSettings
{
    SourceMode mode = SourceMode::vocal;
    double bars = 1.0;
    double bpm = 120.0;
    int tailMode = 2;
    float outputGain = 0.9f;
    float wet = 0.9f;
    float decaySeconds = 4.0f;
    float drive = 0.0f;
    float driveToneHz = 7000.0f;
    float phone = 0.0f;
    float phoneCutoffHz = 1800.0f;
    float tremolo = 0.0f;
    float tremoloRateHz = 4.0f;
    bool tremoloSync = true;
    int tremoloDivision = 3;
    bool cleanSibilance = true;
};

inline float getTremoloDivisionRateHz (double bpm, int division)
{
    static constexpr double cyclesPerBeat[] = { 0.25, 0.5, 1.0, 2.0, 4.0, 3.0, 6.0 };
    bpm = juce::jlimit (40.0, 300.0, bpm > 0.0 ? bpm : 120.0);
    division = juce::jlimit (0, 6, division);
    return (float) (bpm * cyclesPerBeat[division] / 60.0);
}

inline float getTremoloRateHz (const RenderSettings& settings)
{
    if (! settings.tremoloSync)
        return juce::jlimit (0.5f, 30.0f, settings.tremoloRateHz);

    return getTremoloDivisionRateHz (settings.bpm, settings.tremoloDivision);
}

inline float readLinear (const juce::AudioBuffer<float>& input, int channel, double position)
{
    if (input.getNumSamples() == 0 || input.getNumChannels() == 0)
        return 0.0f;

    const auto last = input.getNumSamples() - 1;
    const auto left = juce::jlimit (0, last, (int) position);
    const auto right = juce::jmin (left + 1, last);
    const auto fraction = (float) (position - std::floor (position));
    const auto c = juce::jlimit (0, input.getNumChannels() - 1, channel);
    return input.getSample (c, left) + (input.getSample (c, right) - input.getSample (c, left)) * fraction;
}

inline juce::AudioBuffer<float> render (const juce::AudioBuffer<float>* source,
                                        double sourceRate, double outputRate,
                                        const RenderSettings& settings)
{
    if (source == nullptr || source->getNumSamples() <= 0 || source->getNumChannels() <= 0)
        return {};

    const auto inputRate = juce::jlimit (22050.0, 96000.0,
                                          sourceRate > 0.0 ? sourceRate : 44100.0);
    const auto sampleRate = juce::jlimit (22050.0, 96000.0, outputRate);
    const auto bpm = juce::jlimit (40.0, 300.0, settings.bpm > 0.0 ? settings.bpm : 120.0);
    const auto bars = juce::jlimit (0.5, 8.0, settings.bars);
    const auto riserSeconds = bars * 4.0 * 60.0 / bpm;
    const auto riserSamples = juce::jmax (1, (int) std::round (riserSeconds * sampleRate));
    const auto drySamples = juce::jmax (1, (int) std::round (
        (double) source->getNumSamples() * sampleRate / inputRate));
    const auto channels = juce::jlimit (1, 2, source->getNumChannels());
    const auto decaySeconds = juce::jlimit (0.5f, 12.0f, settings.decaySeconds);
    const auto tailMode = juce::jlimit (0, 3, settings.tailMode);
    const auto tailSeconds = tailMode == 0 ? decaySeconds
        : tailMode == 1 ? juce::jmin (decaySeconds, 1.0f)
        : tailMode == 2 ? juce::jmin (decaySeconds, 0.25f)
        : 0.0f;
    const auto decayTailSamples = tailMode == 3 ? 0
        : juce::jmax (2, (int) std::round (tailSeconds * sampleRate));
    constexpr double reverbReleaseSeconds = 0.2;
    const auto reverbReleaseSamples = tailMode == 3 ? 0
        : juce::jmax (2, (int) std::round (reverbReleaseSeconds * sampleRate));
    const auto selectedTailSamples = decayTailSamples + reverbReleaseSamples;
    const auto renderTailSamples = juce::jmax (riserSamples, selectedTailSamples);
    const auto renderSamples = drySamples + renderTailSamples;

    juce::AudioBuffer<float> wetRender (channels, renderSamples);
    wetRender.clear();
    float sourcePeak = 0.0f;
    for (int channel = 0; channel < channels; ++channel)
        for (int sample = 0; sample < drySamples; ++sample)
        {
            const auto value = readLinear (*source, channel, (double) sample * inputRate / sampleRate);
            wetRender.setSample (channel, sample, value);
            sourcePeak = juce::jmax (sourcePeak, std::abs (value));
        }

    if (settings.mode == SourceMode::vocal && settings.cleanSibilance)
    {
        const auto highPassCoefficient = (float) (1.0 - std::exp (
            -2.0 * juce::MathConstants<double>::pi * 4500.0 / sampleRate));
        const auto attackCoefficient = (float) std::exp (-1.0 / (0.001 * sampleRate));
        const auto releaseCoefficient = (float) std::exp (-1.0 / (0.060 * sampleRate));
        for (int channel = 0; channel < channels; ++channel)
        {
            float lowPass = 0.0f;
            float highEnvelope = 0.0f;
            for (int sample = 0; sample < drySamples; ++sample)
            {
                const auto input = wetRender.getSample (channel, sample);
                lowPass += highPassCoefficient * (input - lowPass);
                const auto high = input - lowPass;
                const auto magnitude = std::abs (high);
                const auto coefficient = magnitude > highEnvelope
                    ? attackCoefficient : releaseCoefficient;
                highEnvelope = coefficient * highEnvelope + (1.0f - coefficient) * magnitude;
                const auto reduction = highEnvelope > 0.08f
                    ? juce::jlimit (0.25f, 1.0f, 0.08f / highEnvelope)
                    : 1.0f;
                wetRender.setSample (channel, sample, lowPass + high * reduction);
            }
        }
    }

    juce::Reverb reverb;
    reverb.setSampleRate (sampleRate);
    const auto effectiveDecay = (double) decaySeconds;
    const auto targetFeedback = std::pow (0.001, 0.035 / juce::jmax (0.5, effectiveDecay));
    juce::Reverb::Parameters reverbParameters;
    reverbParameters.roomSize = juce::jlimit (0.0f, 1.0f,
        (float) ((targetFeedback - 0.7) / 0.28));
    reverbParameters.damping = 0.25f;
    reverbParameters.wetLevel = 1.0f;
    reverbParameters.dryLevel = 0.0f;
    reverbParameters.width = channels == 2 ? 1.0f : 0.0f;
    reverbParameters.freezeMode = 0.0f;
    reverb.setParameters (reverbParameters);
    reverb.reset();
    if (channels == 1)
        reverb.processMono (wetRender.getWritePointer (0), renderSamples);
    else
        reverb.processStereo (wetRender.getWritePointer (0), wetRender.getWritePointer (1), renderSamples);

    const auto outputTailSamples = tailMode == 3 ? 0 : selectedTailSamples - 1;
    juce::AudioBuffer<float> result (channels, riserSamples + outputTailSamples);
    result.clear();
    float reverbPeak = 0.0f;
    for (int channel = 0; channel < channels; ++channel)
    {
        for (int sample = 0; sample < riserSamples; ++sample)
            reverbPeak = juce::jmax (reverbPeak,
                std::abs (wetRender.getSample (channel, drySamples + riserSamples - 1 - sample)));
    }

    const auto normalizedSourcePeak = juce::jmax (sourcePeak, 0.15f);
    const auto riserLevel = juce::jmin (0.95f, normalizedSourcePeak
        * juce::jlimit (0.0f, 1.0f, settings.outputGain)
        * juce::jlimit (0.0f, 1.0f, settings.wet));
    const auto wetScale = reverbPeak > 1.0e-8f && settings.wet > 0.0f
        ? riserLevel / reverbPeak : 0.0f;
    const auto edgeFadeSamples = juce::jmin (riserSamples / 2,
        juce::jmax (1, (int) std::round (0.005 * sampleRate)));

    juce::AudioBuffer<float> reverseSwell (channels, riserSamples);
    for (int channel = 0; channel < channels; ++channel)
    {
        for (int sample = 0; sample < riserSamples; ++sample)
        {
            const auto reversedSample = wetRender.getSample (
                channel, drySamples + riserSamples - 1 - sample);
            const auto fadeIn = juce::jmin (1.0f, (float) sample / (float) edgeFadeSamples);
            const auto progress = riserSamples > 1
                ? (float) sample / (float) (riserSamples - 1) : 1.0f;
            const auto riseEnvelope = std::pow (progress, 0.7f);
            reverseSwell.setSample (channel, sample,
                                    reversedSample * wetScale * fadeIn * riseEnvelope);
        }

        for (int sample = 1; sample < selectedTailSamples; ++sample)
            result.setSample (channel, riserSamples + sample - 1,
                              wetRender.getSample (channel, drySamples + sample) * wetScale);
        for (int sample = 0; sample < riserSamples; ++sample)
            result.setSample (channel, sample, reverseSwell.getSample (channel, sample));
    }

    juce::AudioBuffer<float> preEffects (result);
    const auto totalSamples = result.getNumSamples();
    for (int channel = 0; channel < channels; ++channel)
    {
        float phoneLowpass = 0.0f;
        float phoneHighpass = 0.0f;
        float driveLowpass = 0.0f;
        const auto phone = juce::jlimit (0.0f, 1.0f, settings.phone);
        const auto phoneCutoff = juce::jlimit (600.0f, 5000.0f, settings.phoneCutoffHz);
        const auto drive = juce::jlimit (0.0f, 1.0f, settings.drive);
        const auto driveTone = juce::jlimit (800.0f, 12000.0f, settings.driveToneHz);
        const auto tremolo = juce::jlimit (0.0f, 1.0f, settings.tremolo);
        const auto tremoloRate = getTremoloRateHz (settings);
        const auto phoneLowCoefficient = (float) (1.0 - std::exp (
            -2.0 * juce::MathConstants<double>::pi * 300.0 / sampleRate));
        const auto phoneHighCoefficient = (float) (1.0 - std::exp (
            -2.0 * juce::MathConstants<double>::pi * phoneCutoff / sampleRate));
        const auto driveToneCoefficient = (float) (1.0 - std::exp (
            -2.0 * juce::MathConstants<double>::pi * driveTone / sampleRate));
        for (int sample = 0; sample < totalSamples; ++sample)
        {
            auto value = preEffects.getSample (channel, sample);
            phoneLowpass += (value - phoneLowpass) * phoneLowCoefficient;
            phoneHighpass += (value - phoneHighpass) * phoneHighCoefficient;
            const auto phoneBand = phoneHighpass - phoneLowpass;
            value += (phoneBand - value) * phone;

            if (drive > 0.001f)
            {
                const auto driven = std::tanh (value * (1.0f + drive * 5.0f));
                driveLowpass += (driven - driveLowpass) * driveToneCoefficient;
                value = driveLowpass;
            }
            if (tremolo > 0.001f)
            {
                const auto time = (double) sample / sampleRate;
                const auto phase = 2.0 * juce::MathConstants<double>::pi * tremoloRate * time;
                value *= 1.0f - tremolo * (0.5f - 0.5f * (float) std::sin (phase));
            }
            result.setSample (channel, sample, value);
        }
    }

    if (outputTailSamples > 0 || tailMode == 3)
    {
        const auto fadeDuration = tailMode == 3 ? 0.005 : reverbReleaseSeconds;
        const auto tailFadeSamples = juce::jmin (tailMode == 3 ? riserSamples : outputTailSamples,
            juce::jmax (2, (int) std::round (fadeDuration * sampleRate)));
        const auto tailFadeStart = totalSamples - tailFadeSamples;
        for (int channel = 0; channel < channels; ++channel)
            for (int sample = tailFadeStart; sample < totalSamples; ++sample)
            {
                const auto progress = tailFadeSamples > 1
                    ? (float) (sample - tailFadeStart) / (float) (tailFadeSamples - 1) : 1.0f;
                const auto fadeOut = 0.5f * (1.0f + std::cos (
                    juce::MathConstants<float>::pi * progress));
                result.setSample (channel, sample, result.getSample (channel, sample) * fadeOut);
            }
    }

    float swellPeak = 0.0f;
    for (int channel = 0; channel < channels; ++channel)
        for (int sample = 0; sample < totalSamples; ++sample)
            swellPeak = juce::jmax (swellPeak, std::abs (result.getSample (channel, sample)));
    if (swellPeak > 0.98f)
    {
        const auto safetyGain = 0.98f / swellPeak;
        for (int channel = 0; channel < channels; ++channel)
            for (int sample = 0; sample < totalSamples; ++sample)
                result.setSample (channel, sample, result.getSample (channel, sample) * safetyGain);
    }

    return result;
}
}
