#include "namberry/PostEffects.h"

#include <cmath>

namespace namberry {

namespace {
float clamp01 (float x) { return juce::jlimit (0.0f, 1.0f, x); }
}

//==============================================================================
void PostEffects::prepare (const juce::dsp::ProcessSpec& spec)
{
    sampleRate_ = spec.sampleRate;
    maxDelaySamples_ = static_cast<float> (juce::jmax (4.0, spec.sampleRate * 2.05));

    chorus_.prepare (spec);
    flanger_.prepare (spec);

    delayLine_.setMaximumDelayInSamples (static_cast<int> (maxDelaySamples_));
    delayLine_.prepare (spec);

    auto toneSpec = spec;
    toneSpec.numChannels = 2;
    delayToneFilter_.prepare (toneSpec);
    delayToneFilter_.setType (juce::dsp::FirstOrderTPTFilterType::lowpass);
    delayToneFilter_.setCutoffFrequency (juce::jmin (800.0f,
                                                     static_cast<float> (spec.sampleRate * 0.45)));

    reverbToneFilter_.prepare (toneSpec);
    reverbToneFilter_.setType (juce::dsp::FirstOrderTPTFilterType::lowpass);
    reverbToneFilter_.setCutoffFrequency (juce::jmin (1000.0f,
                                                      static_cast<float> (spec.sampleRate * 0.45)));

    reverbShimmerToneFilter_.prepare (toneSpec);
    reverbShimmerToneFilter_.setType (juce::dsp::FirstOrderTPTFilterType::lowpass);
    reverbShimmerToneFilter_.setCutoffFrequency (juce::jmin (2400.0f,
                                                             static_cast<float> (spec.sampleRate * 0.45)));

    delayToneSmoothed_.reset (spec.sampleRate, 0.02);
    delayFuzzSmoothed_.reset (spec.sampleRate, 0.02);
    reverbToneSmoothed_.reset (spec.sampleRate, 0.02);
    reverbShimmerAmount_.reset (spec.sampleRate, 0.05);

    const int scratchSamples = juce::jmax (static_cast<int> (spec.maximumBlockSize), 8192);
    reverbDry_.setSize (2, scratchSamples);
    reverbShimmerWet_.setSize (2, scratchSamples);

    // The higher-latency phase-vocoder is confined to the added shimmer voice;
    // the dry and unshifted reverb paths keep their existing timing.
    reverbShifter_.prepare (spec, PitchShifter::QualityMode::quality);
    // One fixed octave voice; shimmer does not generate additional intervals.
    reverbShifter_.setTransposeSemitones (12.0f);
    reverbShifter_.setTone (0.35f);

    reverb_.prepare (spec);

    updateReverb();

    reset();
}

void PostEffects::reset()
{
    chorus_.reset();
    flanger_.reset();
    delayLine_.reset();
    delayToneFilter_.reset();
    delayToneSmoothed_.setCurrentAndTargetValue (delayTone_);
    delayFuzzSmoothed_.setCurrentAndTargetValue (delayFuzz_);
    reverbToneFilter_.reset();
    reverbShimmerToneFilter_.reset();
    reverbToneSmoothed_.setCurrentAndTargetValue (reverbTone_);
    reverbShimmerAmount_.setCurrentAndTargetValue (
        reverbShimmer_ && ! reverbBypass_ && ! bypass_ ? 1.0f : 0.0f);
    reverbDry_.clear();
    reverbShimmerWet_.clear();
    reverbShifter_.reset();
    reverb_.reset();
}

//==============================================================================
void PostEffects::setChorusMix (float value)      { chorus_.setMixPercent (value); }
void PostEffects::setChorusRate (float value)     { chorus_.setRate (juce::jlimit (0.1f, 5.0f, value)); }
void PostEffects::setChorusDepth (float value)    { chorus_.setDepthPercent (value); }
void PostEffects::setChorusFeedback (float value) { chorus_.setFeedbackPercent (value); }
void PostEffects::setChorusDelay (float value)    { chorus_.setBaseDelayMs (value); }
void PostEffects::setChorusStereo (bool value)    { chorus_.setStereo (value); }

void PostEffects::setFlangerMix (float value)      { flanger_.setMixPercent (value); }
void PostEffects::setFlangerRate (float value)     { flanger_.setRate (juce::jlimit (0.05f, 10.0f, value)); }
void PostEffects::setFlangerDepth (float value)    { flanger_.setDepthPercent (value); }
void PostEffects::setFlangerManual (float value)   { flanger_.setBaseDelayMs (value); }
void PostEffects::setFlangerFeedback (float value) { flanger_.setFeedbackPercent (juce::jlimit (-95.0f, 95.0f, value)); }

void PostEffects::setDelayMix (float value)      { delayMix_ = clamp01 (value); }
void PostEffects::setDelayTimeMs (float value)   { delayTimeMs_ = juce::jlimit (10.0f, 2000.0f, value); }

void PostEffects::setDelayFeedback (float value)
{
    // User range 0..10. Zero leaves one repeat; 10 is an almost endless tail
    // without allowing an unbounded feedback loop.
    const float amount = juce::jlimit (0.0f, 10.0f, value) * 0.1f;
    delayFeedback_ = juce::jlimit (0.0f, 0.999f, amount * 0.999f);
}

void PostEffects::setDelayPingPong (bool value)
{
    if (value == delayPingPong_)
        return;

    // Cross-fed left/right state is meaningless in the other mode.
    delayPingPong_ = value;
    delayLine_.reset();
}

void PostEffects::setDelayTone (float value)
{
    delayTone_ = juce::jlimit (-1.0f, 1.0f, value * 0.01f);
    delayToneSmoothed_.setTargetValue (delayTone_);
}

void PostEffects::setDelayFuzz (float value)
{
    delayFuzz_ = clamp01 (value * 0.01f);
    delayFuzzSmoothed_.setTargetValue (delayFuzz_);
}

void PostEffects::setReverbMix (float value)   { reverbMix_ = clamp01 (value); }
void PostEffects::setReverbDecay (float value) { reverbDecay_ = clamp01 (value); updateReverb(); }
void PostEffects::setReverbWidth (float value) { reverbWidth_ = clamp01 (value); updateReverb(); }

void PostEffects::setReverbTone (float value)
{
    // -1 is dark, +1 is bright and 0 is neutral.
    reverbTone_ = juce::jlimit (-1.0f, 1.0f, value * 0.01f);
    reverbToneSmoothed_.setTargetValue (reverbTone_);
}

void PostEffects::setReverbShimmer (bool value)
{
    if (value == reverbShimmer_)
        return;

    reverbShimmer_ = value;

    if (value)
    {
        reverbShifter_.reset();
        reverbShimmerToneFilter_.reset();
    }

    updateReverbShimmerTarget();
}

void PostEffects::setReverbBypass (bool value)
{
    if (value == reverbBypass_)
        return;

    reverbBypass_ = value;

    if (value)
    {
        reverbShifter_.reset();
        reverbShimmerToneFilter_.reset();
    }

    updateReverbShimmerTarget();
}

void PostEffects::updateReverbShimmerTarget()
{
    const float target = reverbShimmer_ && ! reverbBypass_ && ! bypass_ ? 1.0f : 0.0f;

    if (! juce::approximatelyEqual (reverbShimmerAmount_.getTargetValue(), target))
        reverbShimmerAmount_.setTargetValue (target);
}

//==============================================================================
void PostEffects::updateReverb()
{
    juce::Reverb::Parameters params;
    params.roomSize = juce::jlimit (0.0f, 1.0f, reverbDecay_);
    params.damping = 0.4f;

    // Run the reverb wet-only at unity so Tone can shape the tail before the
    // explicit dry/wet mix below. The 3x wet scale is internal to JUCE.
    params.wetLevel = 1.0f / 3.0f;
    params.dryLevel = 0.0f;
    params.width = juce::jlimit (0.0f, 1.0f, reverbWidth_);
    params.freezeMode = 0.0f;
    reverb_.setParameters (params);
}

//==============================================================================
void PostEffects::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& /*midi*/)
{
    if (bypass_ || buffer.getNumSamples() <= 0 || buffer.getNumChannels() == 0)
        return;

    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();

    juce::dsp::AudioBlock<float> block (buffer);
    juce::dsp::ProcessContextReplacing<float> context (block);

    // Modulation effects.
    if (! chorusBypass_)
        chorus_.processBlock (buffer);

    if (! flangerBypass_)
        flanger_.processBlock (buffer);

    // Feedback delay. Ping-pong folds the input to mono and bounces the echo
    // between left and right; mono mode keeps a single centred repeat. Tone
    // tilts the repeats between dark and bright, fuzz adds tape-like
    // saturation. Both are shaped on the delay-line input so every repeat
    // compounds the character.
    if (! delayBypass_)
    {
        const float delaySamples = juce::jlimit (1.0f, maxDelaySamples_ - 2.0f,
                                                 delayTimeMs_ * 0.001f * static_cast<float> (sampleRate_));
        const bool pingPong = delayPingPong_ && numChannels > 1;

        for (int i = 0; i < numSamples; ++i)
        {
            const float tone = delayToneSmoothed_.getNextValue();
            const float fuzz = delayFuzzSmoothed_.getNextValue();

            // Negative tone keeps the lows, positive keeps the highs; 0 is flat.
            const float lowGain = 1.0f - juce::jmax (0.0f, tone);
            const float highGain = 1.0f + juce::jmin (0.0f, tone);

            const float drive = 1.0f + fuzz * 5.0f;
            const float driveComp = 1.0f / drive;

            auto shape = [fuzz, drive, driveComp] (float x)
            {
                const float saturated = std::tanh (x * drive) * driveComp;
                return x + fuzz * (saturated - x);
            };

            auto toneShape = [this, lowGain, highGain] (int channel, float x)
            {
                const float low = delayToneFilter_.processSample (channel, x);
                return low * lowGain + (x - low) * highGain;
            };

            float mono = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                mono += buffer.getSample (ch, i);

            mono /= static_cast<float> (numChannels);

            if (pingPong)
            {
                const float leftTap = delayLine_.popSample (0, delaySamples, true);
                const float rightTap = delayLine_.popSample (1, delaySamples, true);

                // Right repeats the previous left echo; left receives the mono
                // input plus the right echo scaled by feedback. One feedback
                // gain is applied per round trip (two delay times).
                delayLine_.pushSample (0, toneShape (0, shape (mono + rightTap * delayFeedback_)));
                delayLine_.pushSample (1, toneShape (1, shape (leftTap)));

                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const float wet = (ch % 2 == 0) ? leftTap : rightTap;
                    const float dry = buffer.getSample (ch, i);
                    buffer.setSample (ch, i, dry * (1.0f - delayMix_) + wet * delayMix_);
                }
            }
            else
            {
                const float tap = delayLine_.popSample (0, delaySamples, true);
                delayLine_.pushSample (0, toneShape (0, shape (mono + tap * delayFeedback_)));

                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const float dry = buffer.getSample (ch, i);
                    buffer.setSample (ch, i, dry * (1.0f - delayMix_) + tap * delayMix_);
                }
            }
        }
    }

    // Algorithmic reverb. The wet-only tail is tone-shaped before the explicit
    // dry/wet mix, so Tone never changes the dry guitar. Shimmer adds a bright,
    // octave-up layer to the wet return without feeding back into the dry path.
    if (! reverbBypass_ && numSamples <= reverbDry_.getNumSamples())
    {
        for (int ch = 0; ch < numChannels; ++ch)
            reverbDry_.copyFrom (ch, 0, buffer, ch, 0, numSamples);

        reverb_.process (context);

        const bool shimmerActive = reverbShimmer_ || reverbShimmerAmount_.isSmoothing()
                                || reverbShimmerAmount_.getCurrentValue() > 0.0001f;

        if (shimmerActive)
        {
            reverbShimmerWet_.clear (0, numSamples);
            reverbShimmerWet_.clear (1, numSamples);
            reverbShifter_.process (buffer, reverbShimmerWet_, numSamples);
        }

        for (int i = 0; i < numSamples; ++i)
        {
            // Negative tone keeps the lows, positive keeps the highs; 0 is flat.
            const float tone = reverbToneSmoothed_.getNextValue();
            const float lowGain = 1.0f - juce::jmax (0.0f, tone);
            const float highGain = 1.0f + juce::jmin (0.0f, tone);
            const float shimmerAmount = shimmerActive
                ? reverbShimmerAmount_.getNextValue() : 0.0f;

            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float dry = reverbDry_.getSample (ch, i);
                const float wet = buffer.getSample (ch, i);
                float shimmerWet = 0.0f;

                if (shimmerActive)
                {
                    const float octave = reverbShimmerWet_.getSample (ch, i);
                    const float lowOctave = reverbShimmerToneFilter_.processSample (ch, octave);
                    const float brightOctave = lowOctave * 0.95f
                                             + (octave - lowOctave) * 1.05f;
                    shimmerWet = brightOctave * (0.32f * shimmerAmount);
                }

                const float layeredWet = wet + shimmerWet;
                const float low = reverbToneFilter_.processSample (ch, layeredWet);
                const float shaped = low * lowGain + (layeredWet - low) * highGain;

                buffer.setSample (ch, i,
                                  dry * (1.0f - reverbMix_) + shaped * reverbMix_);
            }
        }
    }
}

} // namespace namberry
