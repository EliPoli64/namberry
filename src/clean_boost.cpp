#include "namberry/CleanBoost.h"

#include <cmath>

namespace namberry {

void CleanBoost::prepare (const juce::dsp::ProcessSpec& spec)
{
    sampleRate_ = spec.sampleRate;
    gainSmoothed_.reset (sampleRate_, 0.02);
    setLevelDb (levelDb_);
    reset();
}

void CleanBoost::reset()
{
    gainSmoothed_.setCurrentAndTargetValue (gainSmoothed_.getTargetValue());
}

void CleanBoost::setLevelDb (float db)
{
    levelDb_ = juce::jlimit (-12.0f, 12.0f, db);
    gainSmoothed_.setTargetValue (juce::Decibels::decibelsToGain (levelDb_));
}

void CleanBoost::processBlock (juce::AudioBuffer<float>& buffer)
{
    if (bypass_ || buffer.getNumSamples() <= 0 || buffer.getNumChannels() == 0)
        return;

    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const float gain = gainSmoothed_.getNextValue();

        for (int ch = 0; ch < numChannels; ++ch)
            buffer.setSample (ch, sample, buffer.getSample (ch, sample) * gain);
    }
}

} // namespace namberry
