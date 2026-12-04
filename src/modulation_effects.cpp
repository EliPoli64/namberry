#include "namberry/ModulationEffects.h"

namespace namberry {

namespace {
float clamp01 (float x) { return juce::jlimit (0.0f, 1.0f, x); }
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
void Flanger::prepare (const juce::dsp::ProcessSpec& spec)
{
    sampleRate_ = juce::jmax (1.0, spec.sampleRate);

    const auto bufferSize = static_cast<size_t> (
        std::ceil (kMaxDelayMs * 0.001 * sampleRate_)) + 8;

    for (auto& buffer : buffers_)
        buffer.assign (bufferSize, 0.0f);

    maxDelaySamples_ = static_cast<float> (bufferSize - 8);

    lfo_.prepare (sampleRate_);

    delaySmoothCoefficient_ = 1.0f - std::exp (
        -1.0f / juce::jmax (1.0f,
                            kDelaySmoothingSeconds
                                * static_cast<float> (sampleRate_)));

    depthSmoothed_.reset (sampleRate_, 0.02);
    feedbackSmoothed_.reset (sampleRate_, 0.02);
    mixSmoothed_.reset (sampleRate_, 0.02);

    setDamping (dampingHz_);
    reset();
}

void Flanger::reset()
{
    for (auto& buffer : buffers_)
        std::fill (buffer.begin(), buffer.end(), 0.0f);

    writePos_ = 0;
    lfo_.reset();

    delaySamples_ = juce::jlimit (1.0f, maxDelaySamples_,
                                  baseDelayMs_ * 0.001f
                                      * static_cast<float> (sampleRate_));

    dampingState_.fill (0.0f);
    dcX_.fill (0.0f);
    dcY_.fill (0.0f);

    depthSmoothed_.setCurrentAndTargetValue (depth_);
    feedbackSmoothed_.setCurrentAndTargetValue (feedback_);
    mixSmoothed_.setCurrentAndTargetValue (mix_);
}

void Flanger::setRate (float hz)
{
    lfo_.setRate (juce::jlimit (0.05f, 10.0f, hz));
}

void Flanger::setBaseDelayMs (float ms)
{
    baseDelayMs_ = juce::jlimit (0.5f, 10.0f, ms);
}

void Flanger::setDepthPercent (float percent)
{
    depth_ = clamp01 (percent * 0.01f);
    depthSmoothed_.setTargetValue (depth_);
}

void Flanger::setFeedbackPercent (float percent)
{
    feedback_ = juce::jlimit (-0.95f, 0.95f, percent * 0.01f);
    feedbackSmoothed_.setTargetValue (feedback_);
}

void Flanger::setMixPercent (float percent)
{
    // The UI exposes 0–50 %; the top of that range is the classic equal-level
    // dry/wet blend, so 50 % maps to an internal mix of 1.
    mix_ = clamp01 (percent / 50.0f);
    mixSmoothed_.setTargetValue (mix_);
}

void Flanger::setDamping (float hz)
{
    dampingHz_ = juce::jlimit (200.0f,
                               static_cast<float> (sampleRate_) * 0.45f,
                               hz);
    dampingCoefficient_ = 1.0f - std::exp (
        -2.0f * juce::MathConstants<float>::pi * dampingHz_
            / static_cast<float> (sampleRate_));
}

void Flanger::processBlock (juce::AudioBuffer<float>& buffer)
{
    const int numSamples = buffer.getNumSamples();
    const int numChannels = juce::jmin (kMaxChannels, buffer.getNumChannels());

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto bufferSize = buffers_[0].size();

    if (bufferSize < 2)
        return;

    const float bufferLength = static_cast<float> (bufferSize);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const float lfoValue = lfo_.getValue (0.0f);
        lfo_.advance();

        const float depth = depthSmoothed_.getNextValue();
        const float feedback = feedbackSmoothed_.getNextValue();
        const float mix = mixSmoothed_.getNextValue();

        // Exponential sweep around the manual setting: the delay time moves by
        // a musical interval either side of centre instead of a fixed offset.
        const float targetMs = baseDelayMs_
                             * std::exp2 (depth * kMaxSweepOctaves * lfoValue);
        const float targetSamples = juce::jlimit (
            1.0f, maxDelaySamples_,
            targetMs * 0.001f * static_cast<float> (sampleRate_));
        delaySamples_ += delaySmoothCoefficient_ * (targetSamples - delaySamples_);

        float readPos = static_cast<float> (writePos_) - delaySamples_;

        if (readPos < 0.0f)
            readPos += bufferLength;

        const auto i0 = static_cast<size_t> (readPos);
        const auto i1 = (i0 + 1) % bufferSize;
        const float frac = readPos - static_cast<float> (i0);

        // At the top of the Mix range this is an equal-level blend; the
        // feedback path is damped, DC-blocked and soft-limited for stability.
        const float wetGain = 0.5f * mix;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto index = static_cast<size_t> (channel);
            auto& bufferChannel = buffers_[index];

            const float wet = bufferChannel[i0]
                            + frac * (bufferChannel[i1] - bufferChannel[i0]);

            dampingState_[index] += dampingCoefficient_ * (wet - dampingState_[index]);

            const float highPassed = dampingState_[index] - dcX_[index]
                                   + kDcCoefficient * dcY_[index];
            dcX_[index] = dampingState_[index];
            dcY_[index] = highPassed;

            const float feedbackSignal = std::tanh (highPassed);
            const float dry = buffer.getSample (channel, sample);

            bufferChannel[writePos_] = dry + feedback * feedbackSignal;

            buffer.setSample (channel, sample,
                              dry * (1.0f - wetGain) + wet * wetGain);
        }

        writePos_ = (writePos_ + 1) % bufferSize;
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
