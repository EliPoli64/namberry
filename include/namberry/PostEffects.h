#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include "namberry/ChorusEnsemble.h"
#include "namberry/ModulationEffects.h"
#include "namberry/PitchShifter.h"

namespace namberry {

/// Post-amp effects: Chorus, Flanger, Delay and Reverb. The Phaser has moved
/// to the Envelope/Phase tab and is now owned by the processor.
class PostEffects
{
public:
    PostEffects() = default;
    ~PostEffects() = default;

    void prepare (const juce::dsp::ProcessSpec& spec);
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi);
    void reset();

    void setBypass (bool bypassed)
    {
        if (bypassed && ! bypass_)
        {
            chorus_.reset();
            flanger_.reset();
            delayLine_.reset();
            reverbShifter_.reset();
            reverbShimmerToneFilter_.reset();
        }

        bypass_ = bypassed;
        updateReverbShimmerTarget();
    }

    bool isBypassed() const { return bypass_; }

    void setChorusMix (float value);
    void setChorusRate (float value);
    void setChorusDepth (float value);
    void setChorusFeedback (float value);
    void setChorusDelay (float value);
    void setChorusStereo (bool value);
    void setChorusBypass (bool value)
    {
        if (value && ! chorusBypass_)
            chorus_.reset();

        chorusBypass_ = value;
    }

    void setFlangerMix (float value);
    void setFlangerRate (float value);
    void setFlangerDepth (float value);
    void setFlangerManual (float value);
    void setFlangerFeedback (float value);
    void setFlangerBypass (bool value)
    {
        if (value && ! flangerBypass_)
            flanger_.reset();

        flangerBypass_ = value;
    }

    void setDelayMix (float value);
    void setDelayTimeMs (float value);
    void setDelayFeedback (float value);
    void setDelayPingPong (bool value);
    void setDelayTone (float value);
    void setDelayFuzz (float value);
    void setDelayBypass (bool value)
    {
        if (value != delayBypass_)
        {
            delayBypass_ = value;

            // Switching the delay off discards its existing feedback tail.
            if (value)
                delayLine_.reset();
        }
    }

    void setReverbMix (float value);
    void setReverbDecay (float value);
    void setReverbWidth (float value);
    void setReverbTone (float value);
    void setReverbShimmer (bool value);
    void setReverbBypass (bool value);

private:
    void updateReverb();
    void updateReverbShimmerTarget();

    double sampleRate_ = 44100.0;
    bool bypass_ = false;

    bool chorusBypass_ = true;
    bool flangerBypass_ = true;

    bool delayBypass_ = true;
    bool delayPingPong_ = true;
    float delayMix_ = 0.25f;
    float delayTimeMs_ = 200.0f;
    float delayFeedback_ = 0.4f;
    float delayTone_ = 0.0f;
    float delayFuzz_ = 0.0f;

    bool reverbBypass_ = true;
    float reverbMix_ = 0.2f;
    float reverbDecay_ = 0.5f;
    float reverbWidth_ = 0.7f;
    float reverbTone_ = 0.0f;
    bool reverbShimmer_ = false;

    ChorusEnsemble chorus_;
    Flanger flanger_;
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::Linear> delayLine_;
    juce::dsp::FirstOrderTPTFilter<float> delayToneFilter_;
    juce::dsp::Reverb reverb_;
    PitchShifter reverbShifter_;
    juce::dsp::FirstOrderTPTFilter<float> reverbToneFilter_;
    juce::dsp::FirstOrderTPTFilter<float> reverbShimmerToneFilter_;
    juce::SmoothedValue<float> delayToneSmoothed_;
    juce::SmoothedValue<float> delayFuzzSmoothed_;
    juce::SmoothedValue<float> reverbToneSmoothed_;
    juce::SmoothedValue<float> reverbShimmerAmount_;
    juce::AudioBuffer<float> reverbDry_;
    juce::AudioBuffer<float> reverbShimmerWet_;

    float maxDelaySamples_ = 1.0f;
};

} // namespace namberry
