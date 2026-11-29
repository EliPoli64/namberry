#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>
#include <vector>

namespace namberry {

/// Pitch detector for the tuner display and the shared pitch stage.
/// Uses a long analysis window (independent of the host block size) and
/// first-peak autocorrelation so low notes and drop tunings are measured
/// reliably.
class DropTuner
{
public:
    DropTuner() = default;
    ~DropTuner() = default;

    void prepare (const juce::dsp::ProcessSpec& spec);
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi);
    void reset();

    void setTuningOffsetSemitones (float offset);
    float getTuningOffsetSemitones() const { return tuningOffsetSemitones_; }

    void setBypass (bool bypassed) { bypass_ = bypassed; }
    bool isBypassed() const { return bypass_; }

    /// Note/level snapshots are published atomically by the audio thread. The
    /// display name is formatted on the caller's (message) thread so the audio
    /// path never touches a ref-counted juce::String.
    juce::String getDetectedNote() const
    {
        return midiToName (detectedMidiNote_.load (std::memory_order_relaxed));
    }

    float getDetectedFrequency() const
    {
        return detectedFreqHz_.load (std::memory_order_relaxed);
    }

    int getDetectedMidiNote() const
    {
        return detectedMidiNote_.load (std::memory_order_relaxed);
    }

    float getDetectedPeriodSamples() const
    {
        return (float) detectedPeriodSamples_.load (std::memory_order_relaxed);
    }

    float getDetectionConfidence() const
    {
        return confidence_.load (std::memory_order_relaxed);
    }

    void setReferenceFrequency (float hz);
    float getReferenceFrequency() const
    {
        return referenceHz_.load (std::memory_order_relaxed);
    }

    float getTargetFrequency() const
    {
        return targetFreqHz_.load (std::memory_order_relaxed);
    }

    float getCentsDeviation() const
    {
        return centsDeviation_.load (std::memory_order_relaxed);
    }

    struct Params { float tuningOffset = 0.0f; bool bypass = false; };
    Params getParams() const;
    void setParams (const Params& p);

private:
    void runDetection();
    void pushMonoSample (float sample);
    int frequencyToMidi (float hz) const;
    static juce::String midiToName (int midiNote);

    double sampleRate_ = 44100.0;
    float tuningOffsetSemitones_ = 0.0f;
    std::atomic<float> referenceHz_ { 440.0f };
    bool bypass_ = false;

    int analysisSize_ = 4096;
    int decimation_ = 4;
    int detectionHop_ = 256;
    std::vector<float> analysis_;
    std::vector<float> detectionScratch_;
    std::vector<float> correlation_;
    int analysisWrite_ = 0;
    int analysisFilled_ = 0;
    int samplesSinceDetection_ = 0;

    std::atomic<double> detectedPeriodSamples_ { 0.0 };
    std::atomic<float> detectedFreqHz_ { 0.0f };
    std::atomic<float> targetFreqHz_ { 0.0f };
    std::atomic<float> centsDeviation_ { 0.0f };
    std::atomic<int> detectedMidiNote_ { -1 };
    std::atomic<float> confidence_ { 0.0f };

    std::array<float, 5> periodHistory_ {};
    int periodHistoryCount_ = 0;
    int periodHistoryIndex_ = 0;
};

} // namespace namberry
