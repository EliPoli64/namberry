#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <vector>

namespace namberry {

/// Envelope-driven feedbacker/sustainer.
///
/// The loop gain follows the dry input envelope: it ducks quickly while the
/// guitarist is playing and blooms slowly once the note decays. A momentary
/// Hold button can freeze the current note manually. The wet path is muted
/// while playing, so the effect only becomes audible after the note is
/// released or Hold is pressed. A pitch tracker is fed only while the detector
/// says the player is playing, so the loop latches onto the last note and keeps
/// ringing at that pitch. The loop is mono-summed and written to both output
/// channels so the sustain stays centred.
class Feedbacker
{
public:
    void prepare (const juce::dsp::ProcessSpec& spec);
    void reset();
    void processBlock (juce::AudioBuffer<float>& buffer);

    void setBypass (bool bypassed)
    {
        if (bypassed && ! bypassed_)
            reset();

        bypassed_ = bypassed;
    }
    bool isBypassed() const { return bypassed_; }

    void setSensitivityPercent (float percent);
    void setSustain (float gain);
    void setDuck (float gain);
    void setHoldMs (float ms);
    void setBloomMs (float ms);
    void setDrive (float drive);
    void setToneHz (float hz);
    void setMixPercent (float percent);
    void setHoldNote (bool held) { holdNote_ = held; }

    /// Latest latched loop pitch, exposed for diagnostics and tests.
    float getTargetFrequencyHz() const { return targetFrequencyHz_; }

private:
    void updateCoefficients();
    void updateBloomCoefficient();
    void updateToneCoefficient();
    void updateThresholds();
    void resetPitchTracking();
    void pushPitchSample (float sample);
    void runPitchDetection();
    void setTargetFrequency (float hz);

    double sampleRate_ = 44100.0;
    bool bypassed_ = true;

    // Loop delay line and smoothed loop gain.
    std::vector<float> loopBuffer_;
    int writePos_ = 0;
    int maxDelaySamples_ = 1;
    float delaySamples_ = 200.0f;
    float targetDelaySamples_ = 200.0f;
    float delaySmoothCoef_ = 0.001f;
    float feedback_ = 0.35f;

    // User parameters.
    float sensitivity_ = 0.5f;
    float sustain_ = 1.15f;
    float duck_ = 0.35f;
    float holdMs_ = 120.0f;
    float bloomMs_ = 900.0f;
    float drive_ = 4.0f;
    float toneHz_ = 3000.0f;
    float mix_ = 0.6f;

    juce::SmoothedValue<float> mixSmoothed_;

    // Dry-input envelope and playing detector.
    float env_ = 0.0f;
    float envAttackCoef_ = 0.0f;
    float envReleaseCoef_ = 0.0f;
    float duckCoef_ = 0.0f;
    float bloomCoef_ = 0.0f;
    float wetGateCoefOpen_ = 0.0f;
    float wetGateCoefClose_ = 0.0f;
    float wetGate_ = 0.0f;
    float thresholdHigh_ = 0.03f;
    float thresholdLow_ = 0.01f;
    int holdSamples_ = 0;
    int holdCounter_ = 0;
    bool playing_ = false;
    bool holdNote_ = false;

    // In-loop tone and DC blocking.
    float lowpass_ = 0.0f;
    float lowpassCoef_ = 0.3f;
    float dcX_ = 0.0f;
    float dcY_ = 0.0f;

    juce::Random random_ { 1234 };

    // Latched pitch tracker. Samples are pushed only while playing.
    std::vector<float> pitchBuffer_;
    std::vector<float> pitchScratch_;
    std::vector<float> pitchCorrelation_;
    int pitchWrite_ = 0;
    int pitchFilled_ = 0;
    int pitchSamplesSince_ = 0;
    int pitchAnalysisSize_ = 2048;
    int pitchDecimation_ = 4;
    int pitchDetectionHop_ = 256;
    int pitchMinLag_ = 2;
    int pitchMaxLag_ = 100;
    std::array<float, 5> periodHistory_ {};
    int periodHistoryCount_ = 0;
    int periodHistoryIndex_ = 0;
    float targetFrequencyHz_ = 220.0f;
};

} // namespace namberry
