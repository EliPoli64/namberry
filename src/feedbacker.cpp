#include "namberry/Feedbacker.h"

#include <algorithm>
#include <cmath>

namespace namberry {

namespace {
float clamp01 (float value) { return juce::jlimit (0.0f, 1.0f, value); }

float msToCoefficient (float ms, float sampleRate)
{
    return 1.0f - std::exp (-1.0f / (0.001f * juce::jmax (0.1f, ms) * sampleRate));
}
}

void Feedbacker::prepare (const juce::dsp::ProcessSpec& spec)
{
    sampleRate_ = spec.sampleRate;

    maxDelaySamples_ = juce::jmax (64, (int) std::ceil (sampleRate_ * 0.05) + 4);
    loopBuffer_.assign ((size_t) maxDelaySamples_, 0.0f);

    pitchAnalysisSize_ = juce::jmax (1024, (int) (sampleRate_ * 0.045));
    pitchDecimation_ = juce::jmax (1, (int) std::lround (sampleRate_ / 12000.0));
    pitchDetectionHop_ = juce::jmax (128, (int) (sampleRate_ * 0.010));

    const int srDec = juce::jmax (1, (int) (sampleRate_ / pitchDecimation_));
    const int maxLag = juce::jmin (pitchAnalysisSize_ / (2 * pitchDecimation_),
                                   (int) (srDec / 70.0));
    pitchMinLag_ = juce::jmax (2, (int) (srDec / 1200.0));
    pitchMaxLag_ = juce::jmax (pitchMinLag_ + 2, maxLag);

    pitchScratch_.assign ((size_t) (pitchAnalysisSize_ / pitchDecimation_ + 1), 0.0f);
    pitchCorrelation_.assign ((size_t) (pitchMaxLag_ + 2), 0.0f);
    pitchBuffer_.assign ((size_t) pitchAnalysisSize_, 0.0f);

    mixSmoothed_.reset (sampleRate_, 0.02);

    updateCoefficients();
    reset();
}

void Feedbacker::reset()
{
    std::fill (loopBuffer_.begin(), loopBuffer_.end(), 0.0f);
    writePos_ = 0;

    feedback_ = duck_;
    env_ = 0.0f;
    playing_ = false;
    holdCounter_ = 0;
    wetGate_ = 0.0f;
    holdLatched_ = false;
    autoArmed_ = false;
    holdGate_ = 0.0f;
    autoGate_ = bypassed_ ? 0.0f : 1.0f;

    lowpass_ = 0.0f;
    dcX_ = 0.0f;
    dcY_ = 0.0f;

    targetFrequencyHz_ = 220.0f;
    targetDelaySamples_ = juce::jlimit (1.0f,
                                        juce::jmax (1.0f, (float) maxDelaySamples_ - 2.0f),
                                        (float) (sampleRate_ / targetFrequencyHz_) - 1.0f);
    delaySamples_ = targetDelaySamples_;

    resetPitchTracking();
    mixSmoothed_.setCurrentAndTargetValue (mix_);
}

void Feedbacker::updateCoefficients()
{
    const float sr = (float) sampleRate_;

    envAttackCoef_ = msToCoefficient (1.0f, sr);
    envReleaseCoef_ = msToCoefficient (60.0f, sr);
    duckCoef_ = msToCoefficient (15.0f, sr);
    delaySmoothCoef_ = msToCoefficient (20.0f, sr);
    wetGateCoefClose_ = msToCoefficient (5.0f, sr);
    wetGateCoefHoldOpen_ = msToCoefficient (8.0f, sr);
    holdGateCoefOpen_ = msToCoefficient (8.0f, sr);
    holdGateCoefClose_ = msToCoefficient (5.0f, sr);
    autoGateCoef_ = msToCoefficient (15.0f, sr);

    updateResponseCoefficients();
    updateToneCoefficient();
    updateThresholds();
}

void Feedbacker::updateResponseCoefficients()
{
    // Response is a macro speed control. At 50 % the multiplier is exactly 1.0,
    // so existing sessions keep the historical engage, bloom and fade timings.
    // The top of the range snaps the loop on in a few milliseconds; the bottom
    // stretches the same stages into a slow swell.
    responseFactor_ = response_ >= 0.5f
        ? juce::jmap (response_, 0.5f, 1.0f, 1.0f, 0.05f)
        : juce::jmap (response_, 0.0f, 0.5f, 3.0f, 1.0f);

    const float sr = (float) sampleRate_;

    // Automatic engage eases the wet path in over ~100 ms at the default.
    wetGateCoefOpen_ = msToCoefficient (100.0f * responseFactor_, sr);

    updateBloomCoefficient();
    updateHoldSamples();
}

void Feedbacker::updateBloomCoefficient()
{
    const float effectiveBloomMs = bloomMs_ * responseFactor_;

    // A zero Bloom time is a hard snap to the target loop gain rather than a
    // shortest-possible ramp.
    bloomCoef_ = effectiveBloomMs <= 0.0f
        ? 1.0f
        : msToCoefficient (effectiveBloomMs, (float) sampleRate_);
}

void Feedbacker::updateHoldSamples()
{
    holdSamples_ = juce::jmax (
        0, (int) (0.001f * holdMs_ * responseFactor_ * (float) sampleRate_));
    holdCounter_ = juce::jmin (holdCounter_, holdSamples_);
}

void Feedbacker::updateToneCoefficient()
{
    const float cutoff = juce::jlimit (100.0f,
                                       (float) sampleRate_ * 0.45f,
                                       toneHz_);
    lowpassCoef_ = 1.0f - std::exp (
        -2.0f * juce::MathConstants<float>::pi * cutoff / (float) sampleRate_);
}

void Feedbacker::updateThresholds()
{
    // Higher sensitivity lowers the level needed to count as "playing".
    thresholdHigh_ = juce::jmap (sensitivity_, 0.060f, 0.004f);
    thresholdLow_ = juce::jmax (0.0005f, thresholdHigh_ * 0.33f);
}

void Feedbacker::setSensitivityPercent (float percent)
{
    sensitivity_ = clamp01 (percent * 0.01f);
    updateThresholds();
}

void Feedbacker::setSustain (float gain)
{
    sustain_ = juce::jlimit (1.0f, 1.5f, gain);
}

void Feedbacker::setDuck (float gain)
{
    duck_ = juce::jlimit (0.0f, 1.0f, gain);
}

void Feedbacker::setHoldMs (float ms)
{
    holdMs_ = juce::jlimit (0.0f, 500.0f, ms);
    updateHoldSamples();
}

void Feedbacker::setBloomMs (float ms)
{
    bloomMs_ = juce::jlimit (0.0f, 5000.0f, ms);
    updateBloomCoefficient();
}

void Feedbacker::setResponsePercent (float percent)
{
    response_ = clamp01 (percent * 0.01f);
    updateResponseCoefficients();
}

void Feedbacker::setDrive (float drive)
{
    drive_ = juce::jlimit (1.0f, 20.0f, drive);
}

void Feedbacker::setToneHz (float hz)
{
    toneHz_ = juce::jlimit (200.0f, 12000.0f, hz);
    updateToneCoefficient();
}

void Feedbacker::setMixPercent (float percent)
{
    mix_ = clamp01 (percent * 0.01f);
    mixSmoothed_.setTargetValue (mix_);
}

void Feedbacker::resetPitchTracking()
{
    std::fill (pitchBuffer_.begin(), pitchBuffer_.end(), 0.0f);

    pitchWrite_ = 0;
    pitchFilled_ = 0;
    pitchSamplesSince_ = 0;
    periodHistoryCount_ = 0;
    periodHistoryIndex_ = 0;
    periodHistory_.fill (0.0f);
}

void Feedbacker::pushPitchSample (float sample)
{
    if (pitchBuffer_.empty())
        return;

    pitchBuffer_[(size_t) pitchWrite_] = sample;
    pitchWrite_ = (pitchWrite_ + 1) % (int) pitchBuffer_.size();

    if (pitchFilled_ < (int) pitchBuffer_.size())
        ++pitchFilled_;
}

void Feedbacker::setTargetFrequency (float hz)
{
    if (! std::isfinite (hz) || hz < 70.0f || hz > 1200.0f)
        return;

    targetFrequencyHz_ = hz;

    const float delay = (float) (sampleRate_ / hz) - 1.0f;
    targetDelaySamples_ = juce::jlimit (1.0f,
                                        juce::jmax (1.0f, (float) maxDelaySamples_ - 2.0f),
                                        delay);
}

void Feedbacker::runPitchDetection()
{
    const int dec = pitchDecimation_;
    const int m = pitchAnalysisSize_ / dec;

    if (m < 64 || pitchCorrelation_.size() < 4)
        return;

    int readIndex = pitchWrite_;
    double mean = 0.0;

    for (int i = 0; i < m; ++i)
    {
        float sum = 0.0f;

        for (int j = 0; j < dec; ++j)
        {
            sum += pitchBuffer_[(size_t) readIndex];
            readIndex = (readIndex + 1) % (int) pitchBuffer_.size();
        }

        const float value = sum / (float) dec;
        pitchScratch_[(size_t) i] = value;
        mean += value;
    }

    mean /= m;

    for (int i = 0; i < m; ++i)
        pitchScratch_[(size_t) i] -= (float) mean;

    const int minLag = juce::jmax (2, pitchMinLag_);
    const int maxLag = juce::jmin (juce::jmin (m / 2, pitchMaxLag_),
                                   (int) pitchCorrelation_.size() - 2);

    if (maxLag <= minLag + 2)
        return;

    std::fill (pitchCorrelation_.begin(), pitchCorrelation_.end(), 0.0f);

    float globalMax = -1.0f;

    for (int lag = minLag; lag <= maxLag; ++lag)
    {
        double corr = 0.0;
        double norm1 = 0.0;
        double norm2 = 0.0;

        for (int i = 0; i + lag < m; ++i)
        {
            const double a = pitchScratch_[(size_t) i];
            const double b = pitchScratch_[(size_t) (i + lag)];

            corr += a * b;
            norm1 += a * a;
            norm2 += b * b;
        }

        const double norm = std::sqrt (norm1 * norm2);

        if (norm > 0.0)
        {
            const float value = (float) (corr / norm);
            pitchCorrelation_[(size_t) lag] = value;
            globalMax = juce::jmax (globalMax, value);
        }
    }

    if (globalMax <= 0.0f)
        return;

    const float threshold = juce::jmax (0.5f, globalMax * 0.8f);
    int bestLag = 0;
    float bestValue = 0.0f;

    for (int lag = minLag + 1; lag < maxLag; ++lag)
    {
        const float value = pitchCorrelation_[(size_t) lag];

        if (value >= threshold
            && value >= pitchCorrelation_[(size_t) (lag - 1)]
            && value >= pitchCorrelation_[(size_t) (lag + 1)])
        {
            bestLag = lag;
            bestValue = value;
            break;
        }
    }

    if (bestLag == 0)
    {
        for (int lag = minLag; lag <= maxLag; ++lag)
        {
            if (pitchCorrelation_[(size_t) lag] > bestValue)
            {
                bestValue = pitchCorrelation_[(size_t) lag];
                bestLag = lag;
            }
        }
    }

    if (bestLag <= 0 || bestValue < 0.5f)
        return;

    float delta = 0.0f;
    const float c0 = pitchCorrelation_[(size_t) (bestLag - 1)];
    const float c1 = pitchCorrelation_[(size_t) bestLag];
    const float c2 = pitchCorrelation_[(size_t) (bestLag + 1)];
    const float denom = c0 - 2.0f * c1 + c2;

    if (std::abs (denom) > 1.0e-6f)
        delta = juce::jlimit (-1.0f, 1.0f, 0.5f * (c0 - c2) / denom);

    const float period = ((float) bestLag + delta) * (float) dec;

    if (period <= 0.0f)
        return;

    periodHistory_[(size_t) periodHistoryIndex_] = period;
    periodHistoryIndex_ = (periodHistoryIndex_ + 1) % (int) periodHistory_.size();
    periodHistoryCount_ = juce::jmin (periodHistoryCount_ + 1,
                                      (int) periodHistory_.size());

    float sorted[5];
    for (int i = 0; i < periodHistoryCount_; ++i)
        sorted[i] = periodHistory_[(size_t) i];

    std::sort (sorted, sorted + periodHistoryCount_);
    const float median = sorted[periodHistoryCount_ / 2];

    if (median <= 0.0f)
        return;

    setTargetFrequency ((float) (sampleRate_ / median));
}

void Feedbacker::processBlock (juce::AudioBuffer<float>& buffer)
{
    const int numSamples = buffer.getNumSamples();
    const int numChannels = juce::jmin (2, buffer.getNumChannels());

    if (numSamples <= 0 || numChannels <= 0 || loopBuffer_.empty())
        return;

    const int bufferSize = (int) loopBuffer_.size();

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // BYP only mutes the automatic path. The loop, tracker and HOLD stay
        // alive underneath, and HOLD uses its own gate so bypass never affects
        // the hold button.
        if (bypassed_)
            autoGate_ = 0.0f;
        else
            autoGate_ += (1.0f - autoGate_) * autoGateCoef_;

        const float left = buffer.getSample (0, sample);
        const float right = numChannels > 1 ? buffer.getSample (1, sample) : left;
        const float mono = 0.5f * (left + right);

        // 1. Dry-input envelope.
        const float magnitude = std::abs (mono);
        env_ += (magnitude > env_ ? envAttackCoef_ : envReleaseCoef_) * (magnitude - env_);

        // 2. Playing detector with hysteresis and hold. This is the sensitivity
        // that drives both auto-engage and the HOLD start gate.
        const bool wasPlaying = playing_;

        if (env_ > thresholdHigh_)
        {
            playing_ = true;
            holdCounter_ = holdSamples_;
        }
        else if (env_ < thresholdLow_)
        {
            if (holdCounter_ > 0)
                --holdCounter_;
            else
                playing_ = false;
        }

        if (playing_)
            autoArmed_ = true;

        // 3. HOLD latch. It is momentary, but only starts while a note is
        // present (the Sensitivity threshold) or while the loop is already
        // running. Once latched it opens instantly and overrides both the
        // playing detector and BYP.
        const bool holdGateOpen = playing_
                               || env_ > thresholdLow_
                               || wetGate_ > 0.25f;

        if (! holdNote_)
        {
            if (holdLatched_)
                autoArmed_ = false; // releasing a real hold stops the sustain

            holdLatched_ = false;
        }
        else if (holdLatched_ || holdGateOpen)
        {
            holdLatched_ = true;
        }

        const bool holdActive = holdLatched_;

        if (playing_ && ! wasPlaying && ! holdActive)
            resetPitchTracking();

        // 4. Pitch latching: only listen while the player is actually playing.
        // Holding a note freezes the tracker immediately.
        if (playing_ && ! holdActive)
        {
            pushPitchSample (mono);

            if (++pitchSamplesSince_ >= pitchDetectionHop_)
            {
                pitchSamplesSince_ = 0;

                if (pitchFilled_ >= pitchAnalysisSize_)
                    runPitchDetection();
            }
        }

        // 5. Loop gain. Auto-engage only after a real note and only once the
        // playing detector releases; HOLD overrides the detector instantly.
        const bool autoEngaged = ! bypassed_ && autoArmed_
                              && ! playing_ && ! holdActive;
        const bool circuitActive = holdActive || autoEngaged;
        const float holdGain = juce::jmax (1.02f, sustain_);
        const float targetFeedback = circuitActive ? holdGain : duck_;
        const float feedbackCoef = targetFeedback > feedback_ ? bloomCoef_ : duckCoef_;
        feedback_ += feedbackCoef * (targetFeedback - feedback_);

        delaySamples_ += delaySmoothCoef_ * (targetDelaySamples_ - delaySamples_);
        delaySamples_ = juce::jlimit (1.0f, (float) bufferSize - 2.0f, delaySamples_);

        // 6. Fractional delay read.
        float readPos = (float) writePos_ - delaySamples_;

        if (readPos < 0.0f)
            readPos += (float) bufferSize;

        const int i0 = (int) readPos % bufferSize;
        const int i1 = (i0 + 1) % bufferSize;
        const float fraction = readPos - std::floor (readPos);

        float wet = loopBuffer_[(size_t) i0]
                  + fraction * (loopBuffer_[(size_t) i1] - loopBuffer_[(size_t) i0]);

        // 7. In-loop tone, DC blocking and unity-small-signal saturation.
        lowpass_ += lowpassCoef_ * (wet - lowpass_);
        wet = lowpass_;

        const float dc = wet - dcX_ + 0.995f * dcY_;
        dcX_ = wet;
        dcY_ = dc;
        wet = dc;

        wet = std::tanh (drive_ * wet) / drive_;

        // 8. Close the loop. A tiny noise seed lets silence bloom. While a
        // latched HOLD is active, stop recording new input so the held note
        // stays put.
        const float seed = (random_.nextFloat() * 2.0f - 1.0f) * 1.0e-5f;
        const float loopInput = holdActive ? 0.0f : mono;
        loopBuffer_[(size_t) writePos_] = loopInput + feedback_ * wet + seed;
        writePos_ = (writePos_ + 1) % bufferSize;

        const float wetOut = wet * drive_;

        // The wet path opens for either path. HOLD opens faster (it is the
        // "right now" action); auto-engage keeps its slow ease-in.
        const float wetTarget = circuitActive ? 1.0f : 0.0f;
        const float openCoef = holdActive ? wetGateCoefHoldOpen_
                                          : wetGateCoefOpen_;
        const float gateCoef = wetTarget < wetGate_ ? wetGateCoefClose_ : openCoef;
        wetGate_ += gateCoef * (wetTarget - wetGate_);

        const float holdCoef = holdActive ? holdGateCoefOpen_ : holdGateCoefClose_;
        holdGate_ += ((holdActive ? 1.0f : 0.0f) - holdGate_) * holdCoef;

        // Ease the wet path in with the loop gain, not with the gate alone:
        // the effect stays quiet until the loop has actually started to bloom.
        const float gainRange = juce::jmax (0.001f, holdGain - duck_);
        const float bloomAmount = juce::jlimit (0.0f, 1.0f,
                                                (feedback_ - duck_) / gainRange);
        const float pathGate = juce::jmax (autoGate_, holdGate_);
        const float mix = mixSmoothed_.getNextValue() * wetGate_ * bloomAmount
                        * pathGate;

        buffer.setSample (0, sample, left * (1.0f - mix) + wetOut * mix);

        if (numChannels > 1)
            buffer.setSample (1, sample, right * (1.0f - mix) + wetOut * mix);
    }
}

} // namespace namberry
