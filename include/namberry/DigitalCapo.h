#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include "namberry/PitchShifter.h"

namespace namberry {

/// Shared pitch stage for the digital capo and drop tuner.
///
/// The stage uses a single ~29 ms time-domain splice engine. It reports a fixed
/// latency to the host; the dry path is delayed to match the wet path and both
/// paths are mono-summed so the output stays dead centre.
class DigitalCapo
{
public:
    DigitalCapo() = default;
    ~DigitalCapo() = default;

    void prepare (const juce::dsp::ProcessSpec& spec);
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi);
    void reset();

    void setSemitones (float semitones);
    float getSemitones() const { return semitones_; }

    void setMix (float mix);
    float getMix() const { return mix_; }

    void setBypass (bool bypassed) { bypass_ = bypassed; }
    bool isBypassed() const { return bypass_; }

    /// Latency introduced by the pitch engine, in samples.
    int getLatencySamples() const noexcept { return latencySamples_; }

    /// Latency currently reported to the host: zero while pitch shifting is
    /// inactive, the engine's latency while it is active.
    int getReportedLatencySamples() const noexcept
    {
        return active_ ? latencySamples_ : 0;
    }

    bool isActive() const noexcept { return active_; }

    struct Params { float semitones = 0.0f; float mix = 1.0f; bool bypass = false; };
    Params getParams() const { return { semitones_, mix_, bypass_ }; }
    void setParams (const Params& p);

private:
    PitchShifter shifter_;

    juce::AudioBuffer<float> wet_;
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None> dryDelay_;
    juce::SmoothedValue<float> mixSmoothed_;
    juce::SmoothedValue<float> semitoneSmoothed_;

    double sampleRate_ = 44100.0;
    int maxBlockSize_ = 512;
    int latencySamples_ = 0;

    float semitones_ = 0.0f;
    float mix_ = 1.0f;
    bool bypass_ = false;
    bool active_ = false;
    bool prepared_ = false;
    int activationSamplesRemaining_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DigitalCapo)
};

} // namespace namberry
