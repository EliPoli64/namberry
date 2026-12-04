#include "namberry/WahEffects.h"

namespace namberry {

namespace {
constexpr float kMinCutoffHz = 80.0f;
constexpr float kMaxCutoffHz = 4000.0f;

float positionToCutoff (float percent)
{
    const float norm = juce::jlimit (0.0f, 1.0f, percent * 0.01f);
    return kMinCutoffHz * std::pow (kMaxCutoffHz / kMinCutoffHz, norm);
}
} // namespace

//==============================================================================
void WahFilterCore::prepare (double sampleRate, int numChannels)
{
    sampleRate_ = sampleRate;
    numChannels_ = juce::jlimit (1, 2, numChannels);

    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sampleRate;
    spec.maximumBlockSize = static_cast<juce::uint32> (512);
    spec.numChannels = 1;

    for (int ch = 0; ch < numChannels_; ++ch)
    {
        filters_[static_cast<size_t> (ch)].prepare (spec);
        filters_[static_cast<size_t> (ch)].setType (juce::dsp::StateVariableTPTFilterType::lowpass);
    }

    mixSmoothed_.reset (sampleRate, 0.02);
    reset();
}

void WahFilterCore::reset()
{
    for (int ch = 0; ch < numChannels_; ++ch)
        filters_[static_cast<size_t> (ch)].reset();

    mixSmoothed_.setCurrentAndTargetValue (mixSmoothed_.getTargetValue());
}

void WahFilterCore::setResonance (float q)
{
    const float clamped = juce::jlimit (0.5f, 10.0f, q);

    for (int ch = 0; ch < numChannels_; ++ch)
        filters_[static_cast<size_t> (ch)].setResonance (clamped);
}

void WahFilterCore::setMix (float mix)
{
    mixSmoothed_.setTargetValue (juce::jlimit (0.0f, 1.0f, mix));
}

void WahFilterCore::setCutoffFrequency (float cutoffHz)
{
    const float clamped = juce::jlimit (kMinCutoffHz,
                                        static_cast<float> (sampleRate_ * 0.45),
                                        cutoffHz);

    for (int ch = 0; ch < numChannels_; ++ch)
        filters_[static_cast<size_t> (ch)].setCutoffFrequency (clamped);
}

float WahFilterCore::nextMix()
{
    return mixSmoothed_.getNextValue();
}

float WahFilterCore::processSample (int channel, float input, float mix)
{
    if (channel < 0 || channel >= numChannels_)
        return input;

    const float wet = filters_[static_cast<size_t> (channel)].processSample (0, input);
    return input * (1.0f - mix) + wet * mix;
}

//==============================================================================
void ManualWah::prepare (const juce::dsp::ProcessSpec& spec)
{
    sampleRate_ = spec.sampleRate;
    core_.prepare (sampleRate_, static_cast<int> (spec.numChannels));
    cutoffSmoothed_.reset (sampleRate_, 0.02);

    setPosition (position_);
    setQ (q_);
    setMix (mix_);

    reset();
}

void ManualWah::reset()
{
    core_.reset();
    cutoffSmoothed_.setCurrentAndTargetValue (cutoffSmoothed_.getTargetValue());
}

void ManualWah::setPosition (float percent)
{
    position_ = juce::jlimit (0.0f, 100.0f, percent);
    cutoffSmoothed_.setTargetValue (positionToCutoff (position_));
}

void ManualWah::setQ (float q)
{
    q_ = juce::jlimit (0.5f, 10.0f, q);
    core_.setResonance (q_);
}

void ManualWah::setMix (float percent)
{
    mix_ = juce::jlimit (0.0f, 100.0f, percent) * 0.01f;
    core_.setMix (mix_);
}

void ManualWah::processBlock (juce::AudioBuffer<float>& buffer)
{
    if (bypass_ || buffer.getNumSamples() <= 0 || buffer.getNumChannels() == 0)
        return;

    const int numSamples = buffer.getNumSamples();
    const int numChannels = juce::jmin (2, buffer.getNumChannels());

    for (int sample = 0; sample < numSamples; ++sample)
    {
        core_.setCutoffFrequency (cutoffSmoothed_.getNextValue());
        const float mix = core_.nextMix();

        for (int ch = 0; ch < numChannels; ++ch)
        {
            const float in = buffer.getSample (ch, sample);
            buffer.setSample (ch, sample, core_.processSample (ch, in, mix));
        }
    }
}

//==============================================================================
void AutoWah::prepare (const juce::dsp::ProcessSpec& spec)
{
    sampleRate_ = spec.sampleRate;
    core_.prepare (sampleRate_, static_cast<int> (spec.numChannels));
    centreFreqSmoothed_.reset (sampleRate_, 0.02);
    lfo_.prepare (sampleRate_);

    setRate (rate_);
    setDepth (depth_);
    setFreq (centreFreq_);
    setQ (q_);
    setMix (mix_);

    reset();
}

void AutoWah::reset()
{
    core_.reset();
    centreFreqSmoothed_.setCurrentAndTargetValue (centreFreqSmoothed_.getTargetValue());
    lfo_.reset();
}

void AutoWah::setRate (float hz)
{
    rate_ = juce::jlimit (0.05f, 8.0f, hz);
    lfo_.setRate (rate_);
}

void AutoWah::setDepth (float percent)
{
    depth_ = juce::jlimit (0.0f, 100.0f, percent) * 0.01f;
}

void AutoWah::setFreq (float hz)
{
    centreFreq_ = juce::jlimit (100.0f, 2000.0f, hz);
    centreFreqSmoothed_.setTargetValue (centreFreq_);
}

void AutoWah::setQ (float q)
{
    q_ = juce::jlimit (0.5f, 10.0f, q);
    core_.setResonance (q_);
}

void AutoWah::setMix (float percent)
{
    mix_ = juce::jlimit (0.0f, 100.0f, percent) * 0.01f;
    core_.setMix (mix_);
}

void AutoWah::setWaveformSine (bool sine)
{
    if (sine == waveformSine_)
        return;

    waveformSine_ = sine;
    lfo_ = ModulationLfo (sine ? ModulationLfo::Waveform::sine
                                : ModulationLfo::Waveform::triangle);
    lfo_.prepare (sampleRate_);
    lfo_.setRate (rate_);
}

void AutoWah::processBlock (juce::AudioBuffer<float>& buffer)
{
    if (bypass_ || buffer.getNumSamples() <= 0 || buffer.getNumChannels() == 0)
        return;

    const int numSamples = buffer.getNumSamples();
    const int numChannels = juce::jmin (2, buffer.getNumChannels());

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const float lfoValue = lfo_.getValue (0.0f);
        lfo_.advance();

        // Depth controls how far the cutoff swings around the centre frequency.
        const float centre = centreFreqSmoothed_.getNextValue();
        const float ratio = std::pow (2.0f, depth_ * 1.5f * lfoValue);
        core_.setCutoffFrequency (juce::jlimit (kMinCutoffHz,
                                                static_cast<float> (sampleRate_ * 0.45),
                                                centre * ratio));
        const float mix = core_.nextMix();

        for (int ch = 0; ch < numChannels; ++ch)
        {
            const float in = buffer.getSample (ch, sample);
            buffer.setSample (ch, sample, core_.processSample (ch, in, mix));
        }
    }
}

//==============================================================================
void EnvelopeFilter::prepare (const juce::dsp::ProcessSpec& spec)
{
    sampleRate_ = spec.sampleRate;
    core_.prepare (sampleRate_, static_cast<int> (spec.numChannels));
    baseFreqSmoothed_.reset (sampleRate_, 0.02);

    setSensitivity (sensitivity_ * 100.0f);
    setDepth (depth_);
    setFreq (baseFreq_);
    setQ (q_);

    // The setters short-circuit when the value is unchanged, so recompute the
    // coefficients here for the new sample rate.
    attackCoef_ = 1.0f - std::exp (-1.0f / (0.001f * attackMs_
                                              * static_cast<float> (sampleRate_)));
    releaseCoef_ = 1.0f - std::exp (-1.0f / (0.001f * releaseMs_
                                               * static_cast<float> (sampleRate_)));
    setMix (mix_);

    reset();
}

void EnvelopeFilter::reset()
{
    core_.reset();
    baseFreqSmoothed_.setCurrentAndTargetValue (baseFreqSmoothed_.getTargetValue());
    envelope_ = 0.0f;
}

void EnvelopeFilter::setSensitivity (float percent)
{
    sensitivity_ = juce::jlimit (0.0f, 100.0f, percent) * 0.01f;

    // Keep the lower half close to the previous response but curve the top
    // hard: 100 % now reaches 4x the old envelope gain, so even quiet playing
    // drives the filter all the way open.
    const float s = sensitivity_;
    sensitivityGain_ = s * (1.0f + 3.0f * s * s * s * s);
}

void EnvelopeFilter::setDepth (float percent)
{
    depth_ = juce::jlimit (0.0f, 100.0f, percent) * 0.01f;
}

void EnvelopeFilter::setFreq (float hz)
{
    baseFreq_ = juce::jlimit (100.0f, 1000.0f, hz);
    baseFreqSmoothed_.setTargetValue (baseFreq_);
}

void EnvelopeFilter::setQ (float q)
{
    q_ = juce::jlimit (0.5f, 10.0f, q);
    core_.setResonance (q_);
}

void EnvelopeFilter::setAttackMs (float ms)
{
    const float clamped = juce::jlimit (1.0f, 100.0f, ms);

    if (std::abs (clamped - attackMs_) < 1.0e-6f)
        return;

    attackMs_ = clamped;
    attackCoef_ = 1.0f - std::exp (-1.0f / (0.001f * attackMs_ * static_cast<float> (sampleRate_)));
}

void EnvelopeFilter::setReleaseMs (float ms)
{
    const float clamped = juce::jlimit (20.0f, 1000.0f, ms);

    if (std::abs (clamped - releaseMs_) < 1.0e-6f)
        return;

    releaseMs_ = clamped;
    releaseCoef_ = 1.0f - std::exp (-1.0f / (0.001f * releaseMs_ * static_cast<float> (sampleRate_)));
}

void EnvelopeFilter::setUpMode (bool up)
{
    upMode_ = up;
}

void EnvelopeFilter::setMix (float percent)
{
    mix_ = juce::jlimit (0.0f, 100.0f, percent) * 0.01f;
    core_.setMix (mix_);
}

void EnvelopeFilter::processBlock (juce::AudioBuffer<float>& buffer)
{
    if (bypass_ || buffer.getNumSamples() <= 0 || buffer.getNumChannels() == 0)
        return;

    const int numSamples = buffer.getNumSamples();
    const int numChannels = juce::jmin (2, buffer.getNumChannels());

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // Mono envelope for a consistent filter response.
        float peak = 0.0f;

        for (int ch = 0; ch < numChannels; ++ch)
            peak = juce::jmax (peak, std::abs (buffer.getSample (ch, sample)));

        const float target = peak * (sensitivityGain_ + 0.01f);
        const float coef = target > envelope_ ? attackCoef_ : releaseCoef_;
        envelope_ += coef * (target - envelope_);

        const float base = baseFreqSmoothed_.getNextValue();
        const float octaves = depth_ * 2.5f * envelope_ * 10.0f;
        const float ratio = upMode_ ? std::pow (2.0f, octaves)
                                    : std::pow (2.0f, -octaves);
        core_.setCutoffFrequency (juce::jlimit (kMinCutoffHz,
                                                static_cast<float> (sampleRate_ * 0.45),
                                                base * ratio));
        const float mix = core_.nextMix();

        for (int ch = 0; ch < numChannels; ++ch)
        {
            const float in = buffer.getSample (ch, sample);
            buffer.setSample (ch, sample, core_.processSample (ch, in, mix));
        }
    }
}

} // namespace namberry
