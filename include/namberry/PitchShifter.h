#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <memory>

namespace namberry {

/// Streaming pitch shifter used by the digital capo and the reverb shimmer voice.
///
/// The only engine is a self-contained ~29 ms time-domain splice shifter whose
/// fixed delay window covers a whole input period down to 41 Hz. Input channels
/// are summed to mono and the shifted result is copied to every output channel,
/// so the signal stays dead centre. It is wrapped in a fixed-size streaming
/// layer so arbitrary host block sizes and sample-rate changes cannot corrupt
/// its internal state. No heap allocation, locking or dynamic loading happens
/// in process().
class PitchShifter
{
public:
    PitchShifter();
    ~PitchShifter();

    void prepare (const juce::dsp::ProcessSpec& spec);
    void reset();

    void setTransposeSemitones (float semitones);

    int getLatencySamples() const noexcept;
    int getNumChannels() const noexcept { return numChannels_; }
    int getMaxBlockSize() const noexcept { return maxBlockSize_; }

    /// input and output must not be the same buffer.
    void process (const juce::AudioBuffer<float>& input,
                  juce::AudioBuffer<float>& output,
                  int numSamples);

    /// Raw-pointer overload used for fixed-quantum streaming.
    void process (const float* const* input,
                  float* const* output,
                  int numSamples);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;

    int numChannels_ = 2;
    int maxBlockSize_ = 512;
    bool prepared_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PitchShifter)
};

} // namespace namberry
