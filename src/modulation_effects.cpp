#include "namberry/ModulationEffects.h"

namespace namberry {

namespace {
float clamp01 (float x) { return juce::jlimit (0.0f, 1.0f, x); }

// The UI now caps mix at the old 50 % point. Boost the wet side so the
// stronger, capped mix remains clearly audible instead of getting quieter.
constexpr float kModWetGain = 2.0f;
}

//==============================================================================
void ModulationLfo::prepare (double sampleRate)
{
    sampleRate_ = sampleRate;
    rateSmoothed_.reset (sampleRate_, 0.02);
    reset();
}

void ModulationLfo::reset()
{
    phase_ = 0.0;
    rateSmoothed_.setCurrentAndTargetValue (rate_);
}

void ModulationLfo::setRate (float hz)
{
    rate_ = juce::jlimit (0.01f, 20.0f, hz);
    rateSmoothed_.setTargetValue (rate_);
}

float ModulationLfo::getValue (float phaseOffset) const noexcept
{
    double p = phase_ + static_cast<double> (phaseOffset);
    p -= std::floor (p);

    if (waveform_ == Waveform::triangle)
    {
        // Triangle in [-1, 1], starting at -1.
        return 1.0f - 4.0f * static_cast<float> (std::abs (p - 0.5));
    }

    return static_cast<float> (std::sin (2.0 * juce::MathConstants<double>::pi * p));
}

void ModulationLfo::advance() noexcept
{
    if (sampleRate_ <= 0.0)
        return;

    phase_ += static_cast<double> (rateSmoothed_.getNextValue()) / sampleRate_;
    phase_ -= std::floor (phase_);
}

//==============================================================================
ModulatedDelay::ModulatedDelay (float maxDelayMs,
                                ModulationLfo::Waveform waveform,
                                float phaseOffset,
                                float depthRangeMs)
    : maxDelayMs_ (juce::jlimit (1.0f, 100.0f, maxDelayMs)),
      phaseOffset_ (phaseOffset),
      depthRangeMs_ (juce::jmax (0.0f, depthRangeMs)),
      lfo_ (waveform)
{
}

void ModulatedDelay::prepare (const juce::dsp::ProcessSpec& spec)
{
    sampleRate_ = spec.sampleRate;

    const int maxDelaySamples = static_cast<int> (std::ceil (maxDelayMs_ * 0.001 * sampleRate_)) + 4;
    delayLine_.setMaximumDelayInSamples (maxDelaySamples);
    delayLine_.prepare (spec);

    lfo_.prepare (sampleRate_);

    baseDelaySmoothed_.reset (sampleRate_, 0.02);
    depthSmoothed_.reset (sampleRate_, 0.02);
    feedbackSmoothed_.reset (sampleRate_, 0.02);
    mixSmoothed_.reset (sampleRate_, 0.02);

    reset();
}

void ModulatedDelay::reset()
{
    delayLine_.reset();
    lfo_.reset();

    baseDelaySmoothed_.setCurrentAndTargetValue (baseDelayMs_);
    depthSmoothed_.setCurrentAndTargetValue (depth_);
    feedbackSmoothed_.setCurrentAndTargetValue (feedback_);
    mixSmoothed_.setCurrentAndTargetValue (mix_);
}

void ModulatedDelay::setRate (float hz)
{
    lfo_.setRate (juce::jlimit (0.01f, 20.0f, hz));
}

void ModulatedDelay::setBaseDelayMs (float ms)
{
    baseDelayMs_ = juce::jlimit (0.5f, maxDelayMs_, ms);
    baseDelaySmoothed_.setTargetValue (baseDelayMs_);
}

void ModulatedDelay::setDepthPercent (float percent)
{
    depth_ = clamp01 (percent * 0.01f);
    depthSmoothed_.setTargetValue (depth_);
}

void ModulatedDelay::setFeedbackPercent (float percent)
{
    feedback_ = juce::jlimit (-1.0f, 1.0f, percent * 0.01f);
    feedbackSmoothed_.setTargetValue (feedback_);
}

void ModulatedDelay::setMixPercent (float percent)
{
    mix_ = clamp01 (percent * 0.01f);
    mixSmoothed_.setTargetValue (mix_);
}

void ModulatedDelay::processBlock (juce::AudioBuffer<float>& buffer)
{
    const int numSamples = buffer.getNumSamples();
    const int numChannels = juce::jmin (2, buffer.getNumChannels());

    if (numSamples <= 0 || numChannels <= 0)
        return;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const float lfoLeft = lfo_.getValue (0.0f);
        const float lfoRight = lfo_.getValue (phaseOffset_);
        lfo_.advance();

        const float baseDelay = baseDelaySmoothed_.getNextValue();
        const float depth = depthSmoothed_.getNextValue();
        const float feedback = feedbackSmoothed_.getNextValue();
        const float mix = mixSmoothed_.getNextValue();
        const float modulation = depth * depthRangeMs_;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const float lfoValue = channel == 0 ? lfoLeft : lfoRight;
            const float delayMs = juce::jlimit (0.5f, maxDelayMs_, baseDelay + modulation * lfoValue);
            const float delaySamples = delayMs * 0.001f * static_cast<float> (sampleRate_);

            const float dry = buffer.getSample (channel, sample);
            const float delayed = delayLine_.popSample (channel, delaySamples, true);

            buffer.setSample (channel, sample,
                              dry * (1.0f - mix) + delayed * mix * kModWetGain);

            delayLine_.pushSample (channel, dry + delayed * feedback);
        }
    }
}

//==============================================================================
void Phaser::prepare (const juce::dsp::ProcessSpec& spec)
{
    sampleRate_ = spec.sampleRate;

    for (auto& filter : filters_)
    {
        filter.setType (juce::dsp::FirstOrderTPTFilterType::allpass);
        filter.prepare (spec);
    }

    lfo_.prepare (sampleRate_);

    depthSmoothed_.reset (sampleRate_, 0.02);
    mixSmoothed_.reset (sampleRate_, 0.02);

    const auto smoothingCoefficient = [] (float seconds, double sampleRate)
    {
        return 1.0f - std::exp (-1.0f / juce::jmax (1.0e-4f,
                                                    seconds * static_cast<float> (sampleRate)));
    };

    detectorCoeff_ = smoothingCoefficient (kDetectorTimeSeconds, sampleRate_);
    clashAttackCoeff_ = smoothingCoefficient (kClashAttackSeconds, sampleRate_);
    clashReleaseCoeff_ = smoothingCoefficient (kClashReleaseSeconds, sampleRate_);

    reset();
}

void Phaser::reset()
{
    for (auto& filter : filters_)
        filter.reset();

    lfo_.reset();
    updateCounter_ = 0;

    depthSmoothed_.setCurrentAndTargetValue (depth_);
    mixSmoothed_.setCurrentAndTargetValue (mix_);

    energyDry_ = 0.0f;
    energyWet_ = 0.0f;
    energyCross_ = 0.0f;
    clash_ = 0.0f;
}

void Phaser::setRate (float hz)
{
    lfo_.setRate (juce::jlimit (0.05f, 8.0f, hz));
}

void Phaser::setDepthPercent (float percent)
{
    depth_ = clamp01 (percent * 0.01f);
    depthSmoothed_.setTargetValue (depth_);
}

void Phaser::setMixPercent (float percent)
{
    mix_ = clamp01 (percent * 0.01f);
    mixSmoothed_.setTargetValue (mix_);
}

void Phaser::processBlock (juce::AudioBuffer<float>& buffer)
{
    if (bypass_)
        return;

    const int numSamples = buffer.getNumSamples();
    const int numChannels = juce::jmin (2, buffer.getNumChannels());

    if (numSamples <= 0 || numChannels <= 0)
        return;

    // Four first-order all-pass stages swept together. The stage spread keeps
    // the two notches from landing on exactly the same frequency, which is
    // what gives a real Phase 90 its slightly vocal character.
    static constexpr std::array<float, kNumStages> stageSpread {
        0.92f, 1.0f, 1.07f, 1.15f
    };

    const float centreHz = std::sqrt (kMinCutoffHz * kMaxCutoffHz);
    const float halfSpan = 0.5f * std::log (kMaxCutoffHz / kMinCutoffHz);
    const float maxCutoff = static_cast<float> (sampleRate_) * 0.45f;
    const float channelScale = 1.0f / static_cast<float> (numChannels);

    std::array<float, 2> dryValues {};
    std::array<float, 2> wetValues {};

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const float depth = depthSmoothed_.getNextValue();

        if (updateCounter_ == 0)
        {
            const float lfoValue = lfo_.getValue (0.0f); // triangle, -1..1
            const float cutoff = centreHz
                               * std::exp (lfoValue * depth * halfSpan);

            for (int stage = 0; stage < kNumStages; ++stage)
            {
                const float frequency =
                    juce::jlimit (20.0f, maxCutoff,
                                  cutoff * stageSpread[static_cast<size_t> (stage)]);
                filters_[static_cast<size_t> (stage)].setCutoffFrequency (frequency);
            }
        }

        lfo_.advance();

        // Run every channel through the cascade before choosing the wet gain so
        // both channels share one clash estimate and keep the stereo image.
        float frameDrySq = 0.0f;
        float frameWetSq = 0.0f;
        float frameCross = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto index = static_cast<size_t> (channel);
            const float dry = buffer.getSample (channel, sample);
            float wet = dry;

            for (auto& filter : filters_)
                wet = filter.processSample (channel, wet);

            dryValues[index] = dry;
            wetValues[index] = wet;

            frameDrySq += dry * dry;
            frameWetSq += wet * wet;
            frameCross += dry * wet;
        }

        energyDry_ += (frameDrySq * channelScale - energyDry_) * detectorCoeff_;
        energyWet_ += (frameWetSq * channelScale - energyWet_) * detectorCoeff_;
        energyCross_ += (frameCross * channelScale - energyCross_) * detectorCoeff_;

        // Normalised correlation: +1 means dry and wet are in phase, -1 means
        // they clash at 180 degrees. Map it to 0..1 so an in-phase signal leaves
        // the dry alone and a full anti-phase clash reaches the wet target.
        float clashTarget = 0.0f;
        const float denominator = std::sqrt (energyDry_ * energyWet_);

        if (denominator > 1.0e-9f)
        {
            const float correlation =
                juce::jlimit (-1.0f, 1.0f, energyCross_ / denominator);
            clashTarget = 0.5f * (1.0f - correlation);
        }

        const float clashCoeff = clashTarget > clash_ ? clashAttackCoeff_
                                                      : clashReleaseCoeff_;
        clash_ += (clashTarget - clash_) * clashCoeff;
        clash_ = juce::jlimit (0.0f, 1.0f, clash_);

        // Add the all-pass signal in proportion to the clash, then compensate
        // the sum by 1 / (1 + wet). At the 180 degree point wet reaches the
        // full Mix amount and the output nulls; the compensation means the
        // detector lag can never turn the add into a level surge, and the
        // in-phase regions stay at the dry level instead of a bare all-pass.
        const float wetGain = mixSmoothed_.getNextValue() * clash_;
        const float compensation = 1.0f / (1.0f + wetGain);

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto index = static_cast<size_t> (channel);
            buffer.setSample (channel, sample,
                              (dryValues[index] + wetGain * wetValues[index])
                                  * compensation);
        }

        updateCounter_ = (updateCounter_ + 1) % kCoefficientUpdateInterval;
    }
}

} // namespace namberry
