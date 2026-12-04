#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include "namberry/ModulationEffects.h"

#include <array>
#include <atomic>
#include <cmath>

namespace namberry {

/// Shared resonant lowpass core for the wah/auto-wah/envelope-filter pedals.
/// Two independent filters (stereo) with smoothed cutoff, Q and mix.
class WahFilterCore
{
public:
    void prepare (double sampleRate, int numChannels);
    void reset();

    void setResonance (float q);
    void setMix (float mix);

    /// Advance the mix smoother once per sample and return the value, then use
    /// it for every channel with processSample(). This keeps the dry/wet blend
    /// identical across channels and at the host sample rate.
    float nextMix();

    /// Process one sample for one channel. Callers must set the cutoff before
    /// each sample with setCutoffFrequency().
    float processSample (int channel, float input, float mix);
    void setCutoffFrequency (float cutoffHz);

private:
    std::array<juce::dsp::StateVariableTPTFilter<float>, 2> filters_;
    juce::SmoothedValue<float> mixSmoothed_;
    double sampleRate_ = 44100.0;
    int numChannels_ = 2;
};

//==============================================================================
/// Manual/MIDI-controlled wah: a resonant lowpass whose cutoff is set by a
/// 0–100 % rocker position. The position can be driven by host automation or
/// the global MIDI learn system.
class ManualWah
{
public:
    void prepare (const juce::dsp::ProcessSpec& spec);
    void reset();
    void processBlock (juce::AudioBuffer<float>& buffer);

    void setPosition (float percent);          // 0–100 %
    void setQ (float q);                       // 0.5–10
    void setMix (float percent);               // 0–100 %
    void setBypass (bool bypassed)
    {
        if (bypassed && ! bypass_)
            reset();

        bypass_ = bypassed;
    }
    bool isBypassed() const { return bypass_; }

private:
    WahFilterCore core_;
    juce::SmoothedValue<float> cutoffSmoothed_;
    double sampleRate_ = 44100.0;
    float position_ = 50.0f;
    float q_ = 2.5f;
    float mix_ = 1.0f;
    bool bypass_ = true;
};

//==============================================================================
/// Timing-based auto-wah: an LFO sweeps the resonant filter around a centre
/// frequency. Waveform can be sine or triangle.
class AutoWah
{
public:
    void prepare (const juce::dsp::ProcessSpec& spec);
    void reset();
    void processBlock (juce::AudioBuffer<float>& buffer);

    void setRate (float hz);                   // 0.05–8 Hz
    void setDepth (float percent);             // 0–100 %
    void setFreq (float hz);                   // centre 100–2000 Hz
    void setQ (float q);                       // 0.5–10
    void setMix (float percent);               // 0–100 %
    void setWaveformSine (bool sine);          // true = sine, false = triangle
    void setBypass (bool bypassed)
    {
        if (bypassed && ! bypass_)
            reset();

        bypass_ = bypassed;
    }
    bool isBypassed() const { return bypass_; }

private:
    WahFilterCore core_;
    ModulationLfo lfo_ { ModulationLfo::Waveform::sine };
    juce::SmoothedValue<float> centreFreqSmoothed_;
    double sampleRate_ = 44100.0;
    float rate_ = 0.5f;
    float depth_ = 0.7f;
    float centreFreq_ = 700.0f;
    float q_ = 2.5f;
    float mix_ = 1.0f;
    bool waveformSine_ = true;
    bool bypass_ = true;
};

//==============================================================================
/// Dynamics-based envelope filter. A mono envelope follower drives the filter
/// cutoff up or down depending on the input level. Sensitivity maps the input
/// envelope to cutoff excursion; Mode flips the sweep direction.
class EnvelopeFilter
{
public:
    void prepare (const juce::dsp::ProcessSpec& spec);
    void reset();
    void processBlock (juce::AudioBuffer<float>& buffer);

    void setSensitivity (float percent);       // 0–100 %
    void setDepth (float percent);             // 0–100 %
    void setFreq (float hz);                   // base 100–1000 Hz
    void setQ (float q);                       // 0.5–10
    void setAttackMs (float ms);               // 1–100 ms
    void setReleaseMs (float ms);              // 20–1000 ms
    void setUpMode (bool up);                  // true = sweep up with input
    void setMix (float percent);               // 0–100 %
    void setBypass (bool bypassed)
    {
        if (bypassed && ! bypass_)
            reset();

        bypass_ = bypassed;
    }
    bool isBypassed() const { return bypass_; }

private:
    WahFilterCore core_;
    juce::SmoothedValue<float> baseFreqSmoothed_;
    double sampleRate_ = 44100.0;
    float sensitivity_ = 0.5f;
    float sensitivityGain_ = 0.51f;
    float depth_ = 0.7f;
    float baseFreq_ = 300.0f;
    float q_ = 2.5f;
    float attackMs_ = 5.0f;
    float releaseMs_ = 250.0f;
    float mix_ = 1.0f;
    bool upMode_ = true;
    bool bypass_ = true;

    // Envelope follower state and coefficients.
    float envelope_ = 0.0f;
    float attackCoef_ = 0.0f;
    float releaseCoef_ = 0.0f;
};

} // namespace namberry
