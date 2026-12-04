#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <cmath>
#include <vector>

namespace namberry {

/// Shared low-frequency oscillator used by the modulation effects.
class ModulationLfo
{
public:
    enum class Waveform { sine, triangle };

    explicit ModulationLfo (Waveform waveform = Waveform::sine)
        : waveform_ (waveform)
    {
    }

    void prepare (double sampleRate);
    void reset();
    void setRate (float hz);

    float getValue (float phaseOffset) const noexcept;
    void advance() noexcept;

private:
    double sampleRate_ = 44100.0;
    double phase_ = 0.0;
    float rate_ = 1.0f;
    Waveform waveform_ = Waveform::sine;
    juce::SmoothedValue<float> rateSmoothed_;
};

//==============================================================================
/// BBD-style flanger with an exponential delay sweep. A sine LFO moves the
/// delay time by a musical interval around Manual, the feedback path is
/// damped, DC-blocked and softly limited, and Mix fades to an equal-level
/// dry/wet blend at the parameter's 50 % maximum.
class Flanger
{
public:
    void prepare (const juce::dsp::ProcessSpec& spec);
    void reset();
    void processBlock (juce::AudioBuffer<float>& buffer);

    void setRate (float hz);
    void setBaseDelayMs (float ms);
    void setDepthPercent (float percent);
    void setFeedbackPercent (float percent);
    void setMixPercent (float percent);
    void setDamping (float hz);

private:
    static constexpr int kMaxChannels = 2;
    static constexpr float kMaxDelayMs = 40.0f;
    static constexpr float kMaxSweepOctaves = 1.5f;
    static constexpr float kDefaultDampingHz = 6000.0f;
    static constexpr float kDcCoefficient = 0.995f;
    static constexpr float kDelaySmoothingSeconds = 0.012f;

    double sampleRate_ = 44100.0;
    float maxDelaySamples_ = 1.0f;
    float delaySmoothCoefficient_ = 0.0f;
    float dampingCoefficient_ = 0.0f;

    ModulationLfo lfo_ { ModulationLfo::Waveform::sine };

    std::array<std::vector<float>, kMaxChannels> buffers_;
    size_t writePos_ = 0;

    float delaySamples_ = 1.0f;
    std::array<float, kMaxChannels> dampingState_ {};
    std::array<float, kMaxChannels> dcX_ {};
    std::array<float, kMaxChannels> dcY_ {};

    juce::SmoothedValue<float> depthSmoothed_;
    juce::SmoothedValue<float> feedbackSmoothed_;
    juce::SmoothedValue<float> mixSmoothed_;

    float baseDelayMs_ = 2.0f;
    float depth_ = 0.6f;
    float feedback_ = 0.4f;
    float mix_ = 1.0f;
    float dampingHz_ = kDefaultDampingHz;
};

//==============================================================================
/// Four-stage first-order all-pass phaser modelled on the script-logo MXR
/// Phase 90: one triangle LFO sweeps the four stages. There is no feedback.
///
/// Mix is not a plain dry/wet crossfade. The dry signal stays at unity and the
/// all-pass signal is added in proportion to how far the two are out of phase,
/// so the wet gain rises to the full Mix amount exactly where the waves clash
/// (180 degrees). The sum is level-compensated so the detector lag cannot turn
/// the add into a surge. At 100 % the phaser produces the deepest notches
/// instead of collapsing into the near-inaudible all-pass-only signal.
class Phaser
{
public:
    void prepare (const juce::dsp::ProcessSpec& spec);
    void reset();
    void processBlock (juce::AudioBuffer<float>& buffer);

    void setRate (float hz);
    void setDepthPercent (float percent);
    void setMixPercent (float percent);
    void setBypass (bool bypassed)
    {
        if (bypassed && ! bypass_)
            reset();

        bypass_ = bypassed;
    }
    bool isBypassed() const { return bypass_; }

private:
    static constexpr int kNumStages = 4;
    static constexpr int kCoefficientUpdateInterval = 16;
    static constexpr float kMinCutoffHz = 100.0f;
    static constexpr float kMaxCutoffHz = 3500.0f;

    // Dry/all-pass correlation detector. It estimates how much of the signal is
    // currently anti-phase so the wet gain can surge on the clash. The energy
    // window is short enough to follow the sweep; the clash follows quickly on
    // attack and relaxes slowly so the notch does not flicker.
    static constexpr float kDetectorTimeSeconds = 0.03f;
    static constexpr float kClashAttackSeconds = 0.012f;
    static constexpr float kClashReleaseSeconds = 0.10f;

    std::array<juce::dsp::FirstOrderTPTFilter<float>, kNumStages> filters_;
    ModulationLfo lfo_ { ModulationLfo::Waveform::triangle };

    juce::SmoothedValue<float> depthSmoothed_;
    juce::SmoothedValue<float> mixSmoothed_;

    double sampleRate_ = 44100.0;
    int updateCounter_ = 0;
    bool bypass_ = true;

    float depth_ = 1.0f;
    float mix_ = 0.5f;

    float energyDry_ = 0.0f;
    float energyWet_ = 0.0f;
    float energyCross_ = 0.0f;
    float detectorCoeff_ = 0.0f;
    float clashAttackCoeff_ = 0.0f;
    float clashReleaseCoeff_ = 0.0f;
    float clash_ = 0.0f;
};

} // namespace namberry
