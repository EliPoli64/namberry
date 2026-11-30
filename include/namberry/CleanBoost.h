#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

namespace namberry {

/// Transparent gain stage for the Boost tab. A bypass footswitch and a level
/// knob from -12 dB to +12 dB. Gain changes are smoothed to avoid clicks.
class CleanBoost
{
public:
    void prepare (const juce::dsp::ProcessSpec& spec);
    void reset();
    void processBlock (juce::AudioBuffer<float>& buffer);

    void setLevelDb (float db);
    void setBypass (bool bypassed) { bypass_ = bypassed; }
    bool isBypassed() const { return bypass_; }

private:
    juce::SmoothedValue<float> gainSmoothed_;
    double sampleRate_ = 44100.0;
    float levelDb_ = 0.0f;
    bool bypass_ = false;
};

} // namespace namberry
