#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <vector>

namespace namberry {

/// Envelope-driven feedbacker/sustainer.
///
/// The loop has two ways to activate:
///
/// - Automatic: while the BYP footswitch is active (not bypassed) the pedal is
///   bypassed during playing and blooms as soon as the Sensitivity-driven
///   playing detector releases, so the last note sustains when you stop.
/// - HOLD: a momentary, Sensitivity-gated override. While a note is present it
///   latches and opens the circuit instantly, even if you keep playing. It
///   works whether or not automatic sustain is enabled, and bypass never
///   affects it. Releasing HOLD stops the sustain.
///
/// A pitch tracker is fed while the detector says the player is playing, so the
/// loop latches onto the last note and keeps ringing at that pitch. The loop is
/// mono-summed and written to both output channels so the sustain stays
/// centred.
class Feedbacker
{
public:
    void prepare (const juce::dsp::ProcessSpec& spec);
    void reset();
    void processBlock (juce::AudioBuffer<float>& buffer);

    void setBypass (bool bypassed)
    {
        // BYP only disables the automatic sustain. HOLD is independent, so
        // never reset the loop on a bypass toggle.
        if (bypassed && ! bypassed_)
            autoGate_ = 0.0f;

        bypassed_ = bypassed;
    }
    bool isBypassed() const { return bypassed_; }

    void setSensitivityPercent (float percent);
    void setSustain (float gain);
    void setDuck (float gain);
    void setHoldMs (float ms);
    void setBloomMs (float ms);

    /// Macro speed control for the automatic path. 50 % keeps the historical
    /// timing, higher values shorten the engage delay, bloom and wet fade, and
    /// lower values stretch them into a slow swell.
    void setResponsePercent (float percent);
    void setDrive (float drive);
    void setToneHz (float hz);
    void setMixPercent (float percent);
    void setHoldNote (bool held) { holdNote_ = held; }

    /// Latest latched loop pitch, exposed for diagnostics and tests.
    float getTargetFrequencyHz() const { return targetFrequencyHz_; }

    /// Latest smoothed loop gain, exposed for diagnostics and tests.
    float getLoopGain() const { return feedback_; }

private:
    void updateCoefficients();
    void updateResponseCoefficients();
    void updateBloomCoefficient();
    void updateHoldSamples();
    void updateToneCoefficient();
    void updateThresholds();
    void resetPitchTracking();
    void pushPitchSample (float sample);
    void runPitchDetection();
    void setTargetFrequency (float hz);

    double sampleRate_ = 44100.0;
    bool bypassed_ = true;

    // Automatic-path output gate. BYP mutes it instantly (auto-sustain off)
    // but the loop keeps running; un-bypassing fades it back in. HOLD uses
    // holdGate_ instead, so it stays audible while BYP is on.
    float autoGate_ = 0.0f;
    float autoGateCoef_ = 0.0f;

    // HOLD output gate. Smoothed so taking over from, or handing back to, the
    // automatic path cannot click.
    float holdGate_ = 0.0f;
    float holdGateCoefOpen_ = 0.0f;
    float holdGateCoefClose_ = 0.0f;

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
    float response_ = 0.5f;
    float responseFactor_ = 1.0f;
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
    float wetGateCoefHoldOpen_ = 0.0f;
    float wetGateCoefClose_ = 0.0f;
    float wetGate_ = 0.0f;
    float thresholdHigh_ = 0.03f;
    float thresholdLow_ = 0.01f;
    int holdSamples_ = 0;
    int holdCounter_ = 0;
    bool playing_ = false;
    bool holdNote_ = false;

    // HOLD is latched only while a note is present (Sensitivity gate), and
    // auto-engage is armed only after a real note so silence cannot bloom.
    bool holdLatched_ = false;
    bool autoArmed_ = false;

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
