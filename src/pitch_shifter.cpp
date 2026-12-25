#include "namberry/PitchShifter.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

namespace namberry {

namespace {

//==============================================================================
// Time-domain splice shifter used by the pitch stage and the shimmer voice.
//
// A phase vocoder needs an analysis window spanning many periods, so it cannot
// work at a few milliseconds. This engine instead plays the input back at the
// transposition ratio with two short read heads and jumps a head back to the
// other end of a delay line whenever it reaches a boundary. The jump is hidden
// by a short equal-power crossfade. An 80 ms input history feeds period and
// chord analysis. At each splice, a bounded normalized cross-correlation search
// matches outgoing and incoming waveform windows; period-phase scoring remains
// a stabilizing term when the composite chord has several plausible matches.
// Transient samples get extra weight so a splice is less likely to smear a pick
// attack. Analysis never adds latency.
//
// The delay window is sized so a whole input period down to kLowestSpliceHz
// always fits inside one jump, including crossfade drift room at the worst-case
// ratio. The fixed delay keeps host latency and dry alignment independent of
// the currently detected note.
//
// The whole wet signal stays inside [minDelay, maxDelay] behind the write head,
// so the reported latency is the maximum delay and the dry path can be aligned
// with a plain fixed delay.
//
// Input channels are summed to mono before the delay line and the shifted result
// is copied to every output channel. One stateful engine serves the whole signal,
// so the shifted output stays dead centre like the dry path.
//==============================================================================
// Lowest input fundamental the splice window can cover with a whole-period
// jump, plus the guard band the crossfade needs for drift and search margin.
// This sets a fixed ~29 ms latency budget at every sample rate.
constexpr double kLowestSpliceHz = 41.0;        // 8-string low E
constexpr double kSpliceGuardSeconds = 0.0045;  // crossfade drift + margin
constexpr int kCorrelationPoints = 32;
constexpr int kMaxCorrelationPoints = 96;
constexpr int kShortlist = 4;
// Swept across 0.10..0.50 on the guitar-like fixtures: 0.10 gave the best
// aggregate and the widest margin on the steady chord gate.
constexpr double kLongRerankWeight = 0.10;

class SpliceEngine
{
public:
    void prepare (const juce::dsp::ProcessSpec& spec)
    {
        numChannels_ = std::min (8, std::max (1, static_cast<int> (spec.numChannels)));
        maxBlockSize_ = std::max (1, static_cast<int> (spec.maximumBlockSize));
        sampleRate_ = spec.sampleRate;
        fastRelease_ = static_cast<float> (std::exp (-1.0 / (0.002 * sampleRate_)));
        slowFollow_ = static_cast<float> (1.0 - std::exp (-1.0 / (0.012 * sampleRate_)));
        transientDecay_ = fastRelease_;

        maxDelay_ = std::max (16, static_cast<int> (std::lround (
            (1.0 / kLowestSpliceHz + kSpliceGuardSeconds) * sampleRate_)));
        minDelay_ = std::max (4, static_cast<int> (std::lround (0.00017 * sampleRate_)));

        if (minDelay_ >= maxDelay_ - 8)
            minDelay_ = std::max (4, maxDelay_ / 8);

        span_ = maxDelay_ - minDelay_;
        latencySamples_ = maxDelay_;

        // The crossfade is long enough to hide the splice but short enough that
        // the incoming grain still has drift room. The actual length is chosen
        // per block from the ratio; this is the upper bound.
        desiredFadeLength_ = std::max (16, std::min (
            static_cast<int> (std::lround (0.002 * sampleRate_)),
            span_ / 2 - 2));
        fadeLength_ = desiredFadeLength_;

        // Analysis history for the period tracker. It is read behind the write
        // head and does not contribute to the reported latency.
        pitchAnalysisSize_ = std::max (512, static_cast<int> (std::lround (0.060 * sampleRate_)));
        pitchDecimation_ = std::max (1, static_cast<int> (std::lround (sampleRate_ / 8000.0)));
        pitchHop_ = std::max (128, static_cast<int> (std::lround (0.010 * sampleRate_)));

        // A longer window feeds the spectral chord detector. More history does
        // not add latency because it is read behind the write head.
        fftOrder_ = 11;

        while ((1 << fftOrder_) < static_cast<int> (0.080 * sampleRate_))
            ++fftOrder_;

        fftSize_ = 1 << fftOrder_;
        pitchAnalysisSize_ = std::max (fftSize_, pitchAnalysisSize_);

        fft_ = std::make_unique<juce::dsp::FFT> (fftOrder_);
        fftData_.assign (static_cast<size_t> (fftSize_ * 2), 0.0f);
        fftWindow_.assign (static_cast<size_t> (fftSize_), 0.0f);

        for (int i = 0; i < fftSize_; ++i)
        {
            fftWindow_[static_cast<size_t> (i)] = 0.5f - 0.5f * std::cos (
                2.0f * juce::MathConstants<float>::pi * static_cast<float> (i)
                / static_cast<float> (fftSize_ - 1));
        }

        const int srDec = std::max (1, static_cast<int> (sampleRate_ / pitchDecimation_));
        pitchMinLag_ = std::max (2, static_cast<int> (std::lround (srDec / 1200.0)));
        pitchMaxLag_ = std::max (
            pitchMinLag_ + 2,
            std::min (pitchAnalysisSize_ / (2 * pitchDecimation_),
                      static_cast<int> (std::lround (srDec / 35.0))));

        capacity_ = 1;

        while (capacity_ < std::max (maxDelay_ + 256 + 8, pitchAnalysisSize_ + 8))
            capacity_ <<= 1;

        mask_ = capacity_ - 1;

        monoRing_.assign (static_cast<size_t> (capacity_), 0.0f);
        transientMask_.assign (static_cast<size_t> (capacity_), 0.0f);

        analysis_.assign (static_cast<size_t> (pitchAnalysisSize_), 0.0f);
        pitchScratch_.assign (
            static_cast<size_t> (pitchAnalysisSize_ / pitchDecimation_ + 1), 0.0f);
        pitchDifference_.assign (static_cast<size_t> (pitchMaxLag_ + 2), 1.0f);

        fadeGains_.assign (static_cast<size_t> (desiredFadeLength_ + 1), 0.0f);

        for (int i = 0; i <= desiredFadeLength_; ++i)
        {
            const float t = static_cast<float> (i) / static_cast<float> (desiredFadeLength_);
            fadeGains_[static_cast<size_t> (i)] =
                std::sin (t * juce::MathConstants<float>::halfPi);
        }

        for (auto* window : { &shortWindow_, &longWindow_ })
        {
            window->grain.assign (static_cast<size_t> (kMaxCorrelationPoints), 0.0f);
            window->weight.assign (static_cast<size_t> (kMaxCorrelationPoints), 0.0f);
            window->length = desiredFadeLength_;
            window->points = kCorrelationPoints;
        }

        reset();
    }

    void reset()
    {
        std::fill (monoRing_.begin(), monoRing_.end(), 0.0f);
        std::fill (transientMask_.begin(), transientMask_.end(), 0.0f);
        writePos_ = 0;
        fastEnvelope_ = 0.0f;
        slowEnvelope_ = 0.0f;
        transientWeight_ = 0.0f;
        transientHoldoff_ = 0;

        std::fill (analysis_.begin(), analysis_.end(), 0.0f);
        analysisWrite_ = 0;
        analysisFilled_ = 0;
        pitchSamplesSince_ = 0;
        periodHistory_.fill (0.0f);
        periodHistoryCount_ = 0;
        periodHistoryIndex_ = 0;
        periodSamples_ = 0.0;
        trackerConfidence_ = 0.5;
        phaseWeight_ = 0.28;
        periodCount_ = 0;
        fundamentalCount_ = 0;
        periods_.fill (0.0);
        periodWeights_.fill (0.0f);
        phaseErrors_.fill (0.0);

        headDelay_[0] = static_cast<double> (maxDelay_);
        headDelay_[1] = static_cast<double> (maxDelay_);
        activeHead_ = 0;
        fading_ = false;
        fadePos_ = 0;
        fadeLength_ = desiredFadeLength_;
        fadeInvert_ = false;
    }

    void setTransposeSemitones (float semitones)
    {
        semitones_ = juce::jlimit (-12.0f, 12.0f, semitones);
        ratio_ = std::pow (2.0, static_cast<double> (semitones_) / 12.0);
    }

    void process (const float* const* input, float* const* output, int numSamples)
    {
        if (numSamples <= 0)
            return;

        const double drift = 1.0 - ratio_;
        const bool moving = std::abs (drift) > 1.0e-12;
        const double absDrift = std::abs (drift);

        // The delay window is fixed, so the crossfade and the splice jump share
        // one budget: the fade consumes drift room, and whatever is left is the
        // jump room. Spend it deliberately. A low note hides mismatch better
        // behind a longer fade, but a whole-period jump matters more, so the
        // fade only grows while a jump of one full period still fits.
        // The delay window is fixed, so the crossfade and the splice jump share
        // one budget: the fade consumes drift room and whatever is left is jump
        // room. A whole-period jump matters more than a longer fade, so the fade
        // shrinks when the longest tracked period would not otherwise fit.
        // Extending the fade for low notes was measured and rejected: every
        // setting traded one fixture for another and broke the steady A5 chord.
        const double longestPeriod = longestTrackedPeriod();
        const int baseFade = fundamentalCount_ >= 2
            ? desiredFadeLength_ * 2
            : desiredFadeLength_;

        fadeLength_ = baseFade;

        if (moving)
        {
            fadeLength_ = std::min (fadeLength_, std::max (8, static_cast<int> (
                static_cast<double> (span_) / (2.0 * absDrift))));

            if (longestPeriod > 0.0)
            {
                const double fadeForWholePeriod =
                    (static_cast<double> (span_) - 2.0 - longestPeriod) / absDrift;
                fadeLength_ = std::min (fadeLength_,
                                        std::max (baseFade / 2, static_cast<int> (fadeForWholePeriod)));
            }
        }

        fadeLength_ = juce::jmax (8, juce::jmin (fadeLength_, span_ - 4));

        const int driftRoom = moving
            ? static_cast<int> (std::ceil (absDrift * static_cast<double> (fadeLength_)))
            : 0;
        const int jumpRoom = std::max (0, span_ - driftRoom - 2);
        const int minJump = moving ? std::min (jumpRoom, driftRoom + 2) : 0;
        const int triggerLow = minDelay_ + driftRoom + 2;
        const int triggerHigh = maxDelay_ - driftRoom - 2;

        for (int i = 0; i < numSamples; ++i)
        {
            float mono = 0.0f;

            for (int ch = 0; ch < numChannels_; ++ch)
                mono += input[static_cast<size_t> (ch)][i];

            mono /= static_cast<float> (numChannels_);
            const bool transient = detectTransient (mono);
            transientWeight_ = transient ? 1.0f : transientWeight_ * transientDecay_;

            monoRing_[static_cast<size_t> (writePos_)] = mono;
            transientMask_[static_cast<size_t> (writePos_)] = transientWeight_;
            writePos_ = (writePos_ + 1) & mask_;

            analysis_[static_cast<size_t> (analysisWrite_)] = mono;
            analysisWrite_ = (analysisWrite_ + 1) % pitchAnalysisSize_;

            if (analysisFilled_ < pitchAnalysisSize_)
                ++analysisFilled_;

            if (++pitchSamplesSince_ >= pitchHop_)
            {
                pitchSamplesSince_ = 0;
                runPitchDetection();
            }

            if (fading_)
            {
                if (moving)
                {
                    headDelay_[fadeFrom_] += drift;
                    headDelay_[fadeTo_] += drift;
                    clampDelay (fadeFrom_);
                    clampDelay (fadeTo_);
                }
            }
            else if (moving)
            {
                headDelay_[activeHead_] += drift;
                clampDelay (activeHead_);

                if (drift < 0.0
                    && headDelay_[activeHead_] <= static_cast<double> (triggerLow))
                {
                    startFade (true, jumpRoom, minJump);
                }
                else if (drift > 0.0
                         && headDelay_[activeHead_] >= static_cast<double> (triggerHigh))
                {
                    startFade (false, jumpRoom, minJump);
                }
            }

            const int from = fading_ ? fadeFrom_ : activeHead_;
            const int to = fading_ ? fadeTo_ : activeHead_;
            float gainFrom = 1.0f;
            float gainTo = 0.0f;

            if (fading_)
            {
                const int tableIndex = fadeLength_ > 0
                    ? (fadePos_ * desiredFadeLength_) / fadeLength_
                    : desiredFadeLength_;
                const float fade = fadeGains_[static_cast<size_t> (
                    juce::jlimit (0, desiredFadeLength_, tableIndex))];
                gainTo = fade;
                gainFrom = std::sqrt (juce::jmax (0.0f, 1.0f - fade * fade));
            }

            const float a = readMono (headDelay_[from]);
            float b = fading_ ? readMono (headDelay_[to]) : 0.0f;

            if (fading_ && fadeInvert_)
                b = -b;

            const float shifted = gainFrom * a + gainTo * b;

            for (int ch = 0; ch < numChannels_; ++ch)
                output[static_cast<size_t> (ch)][i] = shifted;

            if (fading_ && ++fadePos_ >= fadeLength_)
            {
                activeHead_ = fadeTo_;
                fading_ = false;
                fadePos_ = 0;
            }
        }
    }

    int getLatencySamples() const noexcept { return latencySamples_; }

private:
    bool detectTransient (float mono)
    {
        const float magnitude = std::abs (mono);
        fastEnvelope_ = std::max (magnitude, fastEnvelope_ * fastRelease_);
        slowEnvelope_ += slowFollow_ * (magnitude - slowEnvelope_);

        if (transientHoldoff_ > 0)
            --transientHoldoff_;

        const bool transient = transientHoldoff_ == 0
            && fastEnvelope_ > std::max (0.008f, slowEnvelope_ * 2.2f);

        if (transient)
            transientHoldoff_ = std::max (1, static_cast<int> (0.006 * sampleRate_));

        return transient;
    }

    void clampDelay (int head)
    {
        // The scheduling triggers before the hard bounds, so this is only a
        // safety net for extreme ratio changes. Delays must stay positive and
        // leave room for the Hermite read.
        headDelay_[head] = juce::jlimit (3.0,
                                         static_cast<double> (maxDelay_),
                                         headDelay_[head]);
    }

    float readHermiteFrom (const std::vector<float>& buffer, double position) const
    {
        const double base = std::floor (position);
        const int index = static_cast<int> (base);
        const float fraction = static_cast<float> (position - base);

        const int i0 = (index - 1 + capacity_) & mask_;
        const int i1 = (index + capacity_) & mask_;
        const int i2 = (index + 1 + capacity_) & mask_;
        const int i3 = (index + 2 + capacity_) & mask_;

        const float y0 = buffer[static_cast<size_t> (i0)];
        const float y1 = buffer[static_cast<size_t> (i1)];
        const float y2 = buffer[static_cast<size_t> (i2)];
        const float y3 = buffer[static_cast<size_t> (i3)];

        const float c0 = y1;
        const float c1 = 0.5f * (y2 - y0);
        const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);

        return ((c3 * fraction + c2) * fraction + c1) * fraction + c0;
    }

    float readMono (double delay) const
    {
        return readHermiteFrom (monoRing_, static_cast<double> (writePos_) - delay);
    }

    float readTransientWeight (double position) const
    {
        const int index = static_cast<int> (std::floor (position + 0.5));
        return transientMask_[static_cast<size_t> ((index + capacity_) & mask_)];
    }

    double longestTrackedPeriod() const
    {
        double longest = 0.0;

        for (int p = 0; p < periodCount_; ++p)
            longest = std::max (longest, periods_[static_cast<size_t> (p)]);

        return longest;
    }

    // One cached outgoing grain plus its transient weights. Caching the outgoing
    // side halves the per-candidate work, which is what makes the longer window
    // affordable on the audio thread.
    struct MatchWindow
    {
        std::vector<float> grain;
        std::vector<float> weight;
        int length = 0;
        int points = 0;
    };

    void prepareWindow (MatchWindow& window, double fromDelay, double wantedLength)
    {
        // Positions run backwards from the current read point at the playback
        // ratio, so keep the whole window inside the ring.
        const double maxBack = static_cast<double> (capacity_) - 16.0;
        const double room = (maxBack - fromDelay) / std::max (ratio_, 1.0e-6);
        const double length = juce::jlimit (static_cast<double> (fadeLength_),
                                            std::max (8.0, room), wantedLength);

        window.length = std::max (8, static_cast<int> (length));
        window.points = juce::jlimit (kCorrelationPoints, kMaxCorrelationPoints,
                                     std::max (kCorrelationPoints, window.length / 8));

        for (int point = 0; point < window.points; ++point)
        {
            const int offset = windowOffset (window, point);
            const double position = static_cast<double> (writePos_)
                                  - fromDelay - ratio_ * offset;

            window.grain[static_cast<size_t> (point)] = readHermiteFrom (monoRing_, position);
            window.weight[static_cast<size_t> (point)] = readTransientWeight (position);
        }
    }

    static int windowOffset (const MatchWindow& window, int point)
    {
        return window.points > 1
            ? point * (window.length - 1) / (window.points - 1)
            : 0;
    }

    // Compares what the outgoing and incoming heads can already see: a window
    // that ends at the current read position and extends backwards at the
    // playback ratio. The later part of the fade reads audio that has not been
    // written yet, so it cannot be scored when the splice is chosen. Transient
    // weights bias the match away from windows containing a recent pick attack.
    double correlate (const MatchWindow& window, double toDelay) const
    {
        double sumA = 0.0;
        double sumB = 0.0;
        double sumAA = 0.0;
        double sumBB = 0.0;
        double sumAB = 0.0;
        double weightSum = 0.0;

        for (int point = 0; point < window.points; ++point)
        {
            const int offset = windowOffset (window, point);
            const double positionB = static_cast<double> (writePos_)
                                   - toDelay - ratio_ * offset;
            const double weight = 1.0 + 3.0 * std::max (
                static_cast<double> (window.weight[static_cast<size_t> (point)]),
                static_cast<double> (readTransientWeight (positionB)));
            const double a = window.grain[static_cast<size_t> (point)];
            const double b = readHermiteFrom (monoRing_, positionB);

            sumA += weight * a;
            sumB += weight * b;
            sumAA += weight * a * a;
            sumBB += weight * b * b;
            sumAB += weight * a * b;
            weightSum += weight;
        }

        if (weightSum <= 0.0)
            return 0.0;

        const double covariance = sumAB - sumA * sumB / weightSum;
        const double varianceA = std::max (0.0, sumAA - sumA * sumA / weightSum);
        const double varianceB = std::max (0.0, sumBB - sumB * sumB / weightSum);
        const double norm = std::sqrt (varianceA * varianceB);

        return norm > 1.0e-12 ? juce::jlimit (-1.0, 1.0, covariance / norm) : 0.0;
    }

    // The primary score uses the crossfade window only. Blending a
    // period-length window into it was measured and rejected: it helped some
    // low notes but clearly hurt an 8-string low E at -12 semitones (residual at
    // the original pitch rose from 28x to 6x better-than-original). The long
    // window is kept for the shortlist re-rank in startFade(), where it only
    // decides between candidates the short window already likes.
    void prepareMatchingWindows (double fromDelay)
    {
        // The match window is deliberately independent of the crossfade length:
        // tying them together made a longer fade also mean a longer correlation
        // window, which measurably hurts low notes.
        const double matchLength = fundamentalCount_ >= 2
            ? static_cast<double> (desiredFadeLength_ * 2)
            : static_cast<double> (desiredFadeLength_);

        prepareWindow (shortWindow_, fromDelay, matchLength);

        // The window length is in output samples, and both heads advance by
        // ratio input samples per output sample, so covering one input period
        // takes period / ratio output samples.
        const double onePeriod = longestTrackedPeriod() / std::max (ratio_, 1.0e-6);
        prepareWindow (longWindow_, fromDelay,
                       std::max (static_cast<double> (fadeLength_), onePeriod));
    }

    double waveformError (double toDelay) const
    {
        return 0.5 * (1.0 - correlate (shortWindow_, toDelay));
    }

    // Error of a candidate measured over a whole period instead of the
    // crossfade. Used only to re-rank candidates that already score well.
    double longWindowError (double toDelay) const
    {
        return 0.5 * (1.0 - correlate (longWindow_, toDelay));
    }

    static double wrapToPi (double phase)
    {
        const double twoPi = 2.0 * juce::MathConstants<double>::pi;
        phase = std::fmod (phase + juce::MathConstants<double>::pi, twoPi);

        if (phase < 0.0)
            phase += twoPi;

        return phase - juce::MathConstants<double>::pi;
    }

    void startFade (bool hitLow, int jumpRoom, int minJump)
    {
        const int other = 1 - activeHead_;
        const int lowJump = juce::jlimit (0, jumpRoom, minJump);
        const double twoPi = 2.0 * juce::MathConstants<double>::pi;
        const double oldDelay = headDelay_[activeHead_];

        int bestJump = jumpRoom;
        bool bestInvert = false;
        double bestScore = 1.0e9;
        const double longestPeriod = longestTrackedPeriod();

        prepareMatchingWindows (oldDelay);
        // Measured across fixtures: a wide confidence range (0.10..0.35) broke the
        // steady A5 chord gate, while this narrow one keeps every existing gate
        // and still lifts the 8-string low E and the decaying power chord.
        phaseWeight_ = 0.25 + 0.10 * trackerConfidence_;

        // Inversion remains a last resort when the delay window cannot hold the
        // longest tracked period. It avoids inverting a waveform that can match
        // directly, which would otherwise create a cancellation dip mid-fade.
        const bool allowInversion = periodCount_ > 0
                                 && longestPeriod > static_cast<double> (jumpRoom);

        const auto phaseCost = [&] (int jump, bool invert)
        {
            double weightedError = 0.0;
            double weightSum = 0.0;

            for (int p = 0; p < periodCount_; ++p)
            {
                const double period = periods_[static_cast<size_t> (p)];

                if (period <= 4.0)
                    continue;

                const double phase = phaseErrors_[static_cast<size_t> (p)]
                    - twoPi * static_cast<double> (jump) / period
                    + (invert ? juce::MathConstants<double>::pi : 0.0);
                const double error = wrapToPi (phase);
                const double weight = periodWeights_[static_cast<size_t> (p)];
                weightedError += weight * error * error;
                weightSum += weight;
            }

            return weightSum > 0.0
                ? weightedError / (weightSum * juce::MathConstants<double>::pi
                                   * juce::MathConstants<double>::pi)
                : -1.0;
        };

        // Best few candidates seen so far. Stage two re-ranks them with a
        // whole-period window, so a jump the short window likes for the wrong
        // reason can still lose to one that also repeats over a full period.
        struct Candidate
        {
            int jump = 0;
            bool invert = false;
            double score = 1.0e9;
        };

        std::array<Candidate, kShortlist> shortlist {};
        int shortlistCount = 0;

        const auto record = [&] (int jump, bool invert, double score)
        {
            for (auto& entry : shortlist)
            {
                if (entry.jump == jump && entry.invert == invert)
                {
                    entry.score = std::min (entry.score, score);
                    return;
                }
            }

            if (shortlistCount < static_cast<int> (shortlist.size()))
            {
                shortlist[static_cast<size_t> (shortlistCount++)] = { jump, invert, score };
                return;
            }

            int worst = 0;

            for (int i = 1; i < shortlistCount; ++i)
                if (shortlist[static_cast<size_t> (i)].score
                    > shortlist[static_cast<size_t> (worst)].score)
                    worst = i;

            if (score < shortlist[static_cast<size_t> (worst)].score)
                shortlist[static_cast<size_t> (worst)] = { jump, invert, score };
        };

        const auto considerJump = [&] (int jump)
        {
            jump = juce::jlimit (lowJump, jumpRoom, jump);
            const double newDelay = juce::jlimit (
                static_cast<double> (minDelay_), static_cast<double> (maxDelay_),
                hitLow ? oldDelay + static_cast<double> (jump)
                       : oldDelay - static_cast<double> (jump));
            const double error = waveformError (newDelay);
            const double phase = phaseCost (jump, false);
            const double phaseWeight = phase >= 0.0 ? phaseWeight_ : 0.0;
            const double tieBreak = 1.0e-3
                * static_cast<double> (jumpRoom - jump)
                / static_cast<double> (jumpRoom + 1);
            const double direct = (1.0 - phaseWeight) * error
                                + phaseWeight * phase + tieBreak;

            record (jump, false, direct);

            if (direct < bestScore)
            {
                bestScore = direct;
                bestJump = jump;
                bestInvert = false;
            }

            if (allowInversion)
            {
                const double invertedPhase = phaseCost (jump, true);
                const double invertedError = 1.0 - error;
                const double inverted = (1.0 - phaseWeight) * invertedError
                                      + phaseWeight * invertedPhase
                                      + tieBreak + 1.0e-6;

                record (jump, true, inverted);

                if (inverted < bestScore)
                {
                    bestScore = inverted;
                    bestJump = jump;
                    bestInvert = true;
                }
            }
        };

        // Correlation is more expensive than the phase estimate. Coarsely scan
        // the legal range, then test every sample around the best candidate so
        // the audio-thread work is bounded even at 96 kHz and large ratios.
        const int candidateRange = jumpRoom - lowJump;
        const int stride = std::max (1, (candidateRange + 127) / 128);

        for (int jump = lowJump; jump <= jumpRoom; jump += stride)
            considerJump (jump);

        if ((jumpRoom - lowJump) % stride != 0)
            considerJump (jumpRoom);

        const int coarseBest = bestJump;
        const int refineLow = std::max (lowJump, coarseBest - stride);
        const int refineHigh = std::min (jumpRoom, coarseBest + stride);

        for (int jump = refineLow; jump <= refineHigh; ++jump)
            considerJump (jump);

        bestJump = juce::jlimit (lowJump, jumpRoom, bestJump);

        // Stage two: re-rank the shortlist with the whole-period window. This is
        // a tie-break between candidates the primary score already likes, not a
        // replacement for it - blending the long window into the primary score
        // was measured and made low notes worse.
        if (kLongRerankWeight > 0.0)
        {
            record (bestJump, bestInvert, bestScore);

            double rerankBest = 1.0e9;

            for (int i = 0; i < shortlistCount; ++i)
            {
                const auto& candidate = shortlist[static_cast<size_t> (i)];
                const double candidateDelay = juce::jlimit (
                    static_cast<double> (minDelay_), static_cast<double> (maxDelay_),
                    hitLow ? oldDelay + static_cast<double> (candidate.jump)
                           : oldDelay - static_cast<double> (candidate.jump));
                const double combined = candidate.score
                                      + kLongRerankWeight * longWindowError (candidateDelay);

                if (combined < rerankBest)
                {
                    rerankBest = combined;
                    bestJump = candidate.jump;
                    bestInvert = candidate.invert;
                }
            }
        }

        if (periodCount_ > 0)
        {
            for (int p = 0; p < periodCount_; ++p)
            {
                const double period = periods_[static_cast<size_t> (p)];

                if (period <= 4.0)
                    continue;

                phaseErrors_[static_cast<size_t> (p)] = wrapToPi (
                    phaseErrors_[static_cast<size_t> (p)]
                    - twoPi * static_cast<double> (bestJump) / period
                    + (bestInvert ? juce::MathConstants<double>::pi : 0.0));
            }
        }
        else
        {
            phaseErrors_.fill (0.0);
        }

        const double newDelay = juce::jlimit (
            static_cast<double> (minDelay_), static_cast<double> (maxDelay_),
            hitLow ? oldDelay + static_cast<double> (bestJump)
                   : oldDelay - static_cast<double> (bestJump));

        headDelay_[other] = newDelay;
        fadeFrom_ = activeHead_;
        fadeTo_ = other;
        fadePos_ = 0;
        fadeInvert_ = bestInvert;
        fading_ = true;
    }

    void runAutocorrelation()
    {
        const int decimation = pitchDecimation_;
        const int length = pitchAnalysisSize_ / decimation;

        if (length < 64 || pitchDifference_.size() < 4)
            return;

        int read = analysisWrite_;
        double mean = 0.0;

        for (int i = 0; i < length; ++i)
        {
            float sum = 0.0f;

            for (int j = 0; j < decimation; ++j)
            {
                sum += analysis_[static_cast<size_t> (read)];
                read = (read + 1) % pitchAnalysisSize_;
            }

            const float value = sum / static_cast<float> (decimation);
            pitchScratch_[static_cast<size_t> (i)] = value;
            mean += value;
        }

        mean /= static_cast<double> (length);

        for (int i = 0; i < length; ++i)
            pitchScratch_[static_cast<size_t> (i)] -= static_cast<float> (mean);

        const int minLag = std::max (2, pitchMinLag_);
        const int maxLag = std::min (std::min (length / 2, pitchMaxLag_),
                                     static_cast<int> (pitchDifference_.size()) - 2);

        if (maxLag <= minLag + 2)
            return;

        // Cumulative mean normalized difference (YIN-style) instead of a plain
        // normalized correlation: the running mean removes the trivial dip at
        // short lags, which is what makes plain autocorrelation jump to octave
        // errors on chords and inharmonic low strings.
        std::fill (pitchDifference_.begin(), pitchDifference_.end(), 1.0f);

        double runningSum = 0.0;

        for (int lag = 1; lag <= maxLag; ++lag)
        {
            double corr = 0.0;
            double norm1 = 0.0;
            double norm2 = 0.0;

            for (int i = 0; i + lag < length; ++i)
            {
                const double a = pitchScratch_[static_cast<size_t> (i)];
                const double b = pitchScratch_[static_cast<size_t> (i + lag)];

                corr += a * b;
                norm1 += a * a;
                norm2 += b * b;
            }

            const double difference = norm1 + norm2 - 2.0 * corr;
            runningSum += difference;
            const double mean = runningSum / static_cast<double> (lag);
            pitchDifference_[static_cast<size_t> (lag)] =
                mean > 0.0 ? static_cast<float> (difference / mean) : 1.0f;
        }

        // Smallest lag that dips clearly below the threshold, so a periodic
        // signal locks to its fundamental rather than a multiple of it.
        const float threshold = 0.15f;
        int bestLag = 0;
        float bestValue = 1.0f;

        for (int lag = minLag + 1; lag < maxLag; ++lag)
        {
            const float value = pitchDifference_[static_cast<size_t> (lag)];

            if (value < threshold
                && value <= pitchDifference_[static_cast<size_t> (lag - 1)]
                && value <= pitchDifference_[static_cast<size_t> (lag + 1)])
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
                if (pitchDifference_[static_cast<size_t> (lag)] < bestValue)
                {
                    bestValue = pitchDifference_[static_cast<size_t> (lag)];
                    bestLag = lag;
                }
            }
        }

        // A difference near 1 means no periodicity at all.
        if (bestLag <= 0 || bestValue > 0.6f)
            return;

        float delta = 0.0f;
        const float c0 = pitchDifference_[static_cast<size_t> (bestLag - 1)];
        const float c1 = pitchDifference_[static_cast<size_t> (bestLag)];
        const float c2 = pitchDifference_[static_cast<size_t> (bestLag + 1)];
        const float denominator = c0 - 2.0f * c1 + c2;

        if (std::abs (denominator) > 1.0e-6f)
            delta = juce::jlimit (-1.0f, 1.0f, 0.5f * (c0 - c2) / denominator);

        const float period = (static_cast<float> (bestLag) + delta)
                           * static_cast<float> (decimation);

        if (period <= 0.0f)
            return;

        periodHistory_[static_cast<size_t> (periodHistoryIndex_)] = period;
        periodHistoryIndex_ = (periodHistoryIndex_ + 1) % static_cast<int> (periodHistory_.size());
        periodHistoryCount_ = std::min (periodHistoryCount_ + 1,
                                        static_cast<int> (periodHistory_.size()));

        float sorted[5];

        for (int i = 0; i < periodHistoryCount_; ++i)
            sorted[i] = periodHistory_[static_cast<size_t> (i)];

        std::sort (sorted, sorted + periodHistoryCount_);
        const float median = sorted[periodHistoryCount_ / 2];

        if (median <= 0.0f)
            return;

        periodSamples_ = static_cast<double> (median);

        // How much the phase model can be trusted: a strong correlation peak and
        // a period that has not been moving both raise it. A steady single note
        // scores high; a decaying inharmonic chord scores low, and there the
        // waveform match should carry more of the splice decision.
        const double stability = 1.0 - std::min (1.0,
            std::abs (static_cast<double> (median) - static_cast<double> (period))
            / static_cast<double> (median) * 8.0);
        const double peak = juce::jlimit (0.0, 1.0, 1.0 - static_cast<double> (bestValue));
        trackerConfidence_ = juce::jlimit (0.0, 1.0, 0.5 * peak + 0.5 * stability);
    }

    void runPitchDetection()
    {
        runAutocorrelation();
        updatePeriodCandidates();
    }

    void updatePeriodCandidates()
    {
        std::array<double, kMaxPeriods> newPeriods {};
        std::array<float, kMaxPeriods> newWeights {};
        int newCount = 0;
        fundamentalCount_ = 0;

        if (fft_ != nullptr && analysisFilled_ >= fftSize_)
        {
            std::fill (fftData_.begin(), fftData_.end(), 0.0f);

            int read = (analysisWrite_ - fftSize_ + pitchAnalysisSize_)
                     % pitchAnalysisSize_;

            for (int i = 0; i < fftSize_; ++i)
            {
                fftData_[static_cast<size_t> (i)] =
                    analysis_[static_cast<size_t> (read)]
                    * fftWindow_[static_cast<size_t> (i)];
                read = (read + 1) % pitchAnalysisSize_;
            }

            fft_->performFrequencyOnlyForwardTransform (fftData_.data());

            const int bins = fftSize_ / 2;
            float maxMagnitude = 0.0f;

            for (int b = 1; b < bins; ++b)
                maxMagnitude = std::max (maxMagnitude, fftData_[static_cast<size_t> (b)]);


            if (maxMagnitude > 0.0f)
            {
                struct SpectralPeak
                {
                    double frequency;
                    float magnitude;
                };

                std::array<SpectralPeak, 12> peaks {};
                int peakCount = 0;
                const float threshold = maxMagnitude * 0.12f;
                const int minBin = std::max (
                    1, static_cast<int> (std::lround (45.0 * fftSize_ / sampleRate_)));

                for (int b = minBin + 1; b < bins - 1
                                           && peakCount < static_cast<int> (peaks.size()); ++b)
                {
                    const float m0 = fftData_[static_cast<size_t> (b - 1)];
                    const float m1 = fftData_[static_cast<size_t> (b)];
                    const float m2 = fftData_[static_cast<size_t> (b + 1)];

                    if (m1 < threshold || m1 < m0 || m1 < m2)
                        continue;

                    double delta = 0.0;
                    const double denominator = m0 - 2.0 * m1 + m2;

                    if (std::abs (denominator) > 1.0e-9)
                        delta = 0.5 * (m0 - m2) / denominator;

                    delta = juce::jlimit (-0.5, 0.5, delta);
                    const double frequency = (b + delta) * sampleRate_ / fftSize_;
                    peaks[static_cast<size_t> (peakCount++)] = { frequency, m1 };
                }

                std::sort (peaks.begin(), peaks.begin() + peakCount,
                           [] (const SpectralPeak& a, const SpectralPeak& b)
                           { return a.frequency < b.frequency; });

                int fundamentalCount = 0;

                for (int i = 0; i < peakCount && newCount < kMaxPeriods; ++i)
                {
                    const double frequency = peaks[static_cast<size_t> (i)].frequency;

                    if (frequency <= 0.0)
                        continue;

                    bool duplicate = false;
                    bool harmonic = false;

                    for (int j = 0; j < newCount; ++j)
                    {
                        const double acceptedFrequency = sampleRate_ / newPeriods[static_cast<size_t> (j)];
                        const double ratio = frequency / acceptedFrequency;

                        if (std::abs (ratio - 1.0) < 0.05)
                        {
                            duplicate = true;
                            break;
                        }

                        if (ratio >= 1.9
                            && std::abs (ratio - std::round (ratio)) < 0.08)
                        {
                            harmonic = true;
                        }
                    }

                    if (duplicate)
                        continue;

                    newPeriods[static_cast<size_t> (newCount)] = sampleRate_ / frequency;
                    newWeights[static_cast<size_t> (newCount)] = juce::jlimit (
                        0.2f, 1.0f,
                        peaks[static_cast<size_t> (i)].magnitude / maxMagnitude);

                    if (!harmonic)
                        ++fundamentalCount;

                    ++newCount;
                }

                fundamentalCount_ = fundamentalCount;
            }
        }

        // A single spectral peak is usually a monophonic note. Add the accurate
        // autocorrelation period when it is an octave-family relation, so a weak
        // fundamental still drives the splice.
        if (fundamentalCount_ == 1 && periodSamples_ > 4.0
            && newCount < kMaxPeriods)
        {
            bool present = false;
            bool multiple = false;

            for (int j = 0; j < newCount; ++j)
            {
                const double ratio = periodSamples_ / newPeriods[static_cast<size_t> (j)];

                if (std::abs (ratio - 1.0) < 0.05)
                    present = true;

                if (ratio >= 1.9
                    && std::abs (ratio - std::round (ratio)) < 0.12)
                {
                    multiple = true;
                }
            }

            if (!present && multiple)
            {
                newPeriods[static_cast<size_t> (newCount)] = periodSamples_;
                newWeights[static_cast<size_t> (newCount)] = 0.8f;
                ++newCount;
            }
        }

        if (newCount == 0 && periodSamples_ > 4.0)
        {
            newPeriods[0] = periodSamples_;
            newWeights[0] = 1.0f;
            newCount = 1;
            fundamentalCount_ = 1;
        }

        if (newCount == 0)
            return;

        // A single note should be driven by its median-smoothed
        // autocorrelation period. The spectral pass is only needed to find the
        // distinct partials of a chord; its instantaneous period estimates
        // would make the monophonic splice jitter.
        if (fundamentalCount_ < 2 && periodSamples_ > 4.0)
        {
            newPeriods[0] = periodSamples_;
            newWeights[0] = 1.0f;
            newCount = 1;
        }

        bool changed = newCount != periodCount_;

        for (int i = 0; i < std::min (newCount, periodCount_) && ! changed; ++i)
        {
            if (std::abs (newPeriods[static_cast<size_t> (i)]
                          - periods_[static_cast<size_t> (i)])
                > 0.05 * periods_[static_cast<size_t> (i)])
            {
                changed = true;
            }
        }

        if (changed)
            phaseErrors_.fill (0.0);

        periods_ = newPeriods;
        periodWeights_ = newWeights;
        periodCount_ = newCount;
    }

    double sampleRate_ = 48000.0;
    int numChannels_ = 2;
    int maxBlockSize_ = 512;
    int capacity_ = 2048;
    int mask_ = 2047;
    std::vector<float> monoRing_;
    std::vector<float> transientMask_;
    int writePos_ = 0;
    float fastEnvelope_ = 0.0f;
    float slowEnvelope_ = 0.0f;
    float transientWeight_ = 0.0f;
    float fastRelease_ = 0.0f;
    float slowFollow_ = 0.0f;
    float transientDecay_ = 0.0f;
    int transientHoldoff_ = 0;

    float semitones_ = 0.0f;
    double ratio_ = 1.0;

    int minDelay_ = 8;
    int maxDelay_ = 144;
    int span_ = 136;
    int latencySamples_ = 144;
    int desiredFadeLength_ = 48;
    int fadeLength_ = 48;

    double headDelay_[2] = { 144.0, 144.0 };
    int activeHead_ = 0;
    bool fading_ = false;
    int fadePos_ = 0;
    int fadeFrom_ = 0;
    int fadeTo_ = 0;
    bool fadeInvert_ = false;
    std::vector<float> fadeGains_;
    MatchWindow shortWindow_;
    MatchWindow longWindow_;

    std::vector<float> analysis_;
    int analysisWrite_ = 0;
    int analysisFilled_ = 0;
    std::unique_ptr<juce::dsp::FFT> fft_;
    int fftOrder_ = 12;
    int fftSize_ = 4096;
    std::vector<float> fftData_;
    std::vector<float> fftWindow_;
    int pitchAnalysisSize_ = 1440;
    int pitchDecimation_ = 6;
    int pitchHop_ = 960;
    int pitchSamplesSince_ = 0;
    std::vector<float> pitchScratch_;
    std::vector<float> pitchDifference_;
    int pitchMinLag_ = 2;
    int pitchMaxLag_ = 100;
    std::array<float, 5> periodHistory_ {};
    int periodHistoryCount_ = 0;
    int periodHistoryIndex_ = 0;
    double periodSamples_ = 0.0;
    double trackerConfidence_ = 0.5;
    double phaseWeight_ = 0.28;
    static constexpr int kMaxPeriods = 4;
    std::array<double, kMaxPeriods> periods_ {};
    std::array<float, kMaxPeriods> periodWeights_ {};
    std::array<double, kMaxPeriods> phaseErrors_ {};
    int periodCount_ = 0;
    int fundamentalCount_ = 0;
};


} // namespace

struct PitchShifter::Impl
{
    SpliceEngine engine;
    float semitones = 0.0f;
};

PitchShifter::PitchShifter() : impl_ (std::make_unique<Impl>()) {}
PitchShifter::~PitchShifter() = default;

void PitchShifter::prepare (const juce::dsp::ProcessSpec& spec)
{
    numChannels_ = std::max (1, static_cast<int> (spec.numChannels));
    maxBlockSize_ = std::max (1, static_cast<int> (spec.maximumBlockSize));

    impl_->engine.prepare (spec);
    impl_->engine.setTransposeSemitones (impl_->semitones);
    prepared_ = true;
}

void PitchShifter::reset()
{
    if (impl_ != nullptr)
        impl_->engine.reset();
}

void PitchShifter::setTransposeSemitones (float semitones)
{
    if (impl_ == nullptr)
        return;

    impl_->semitones = semitones;

    if (prepared_)
        impl_->engine.setTransposeSemitones (semitones);
}

int PitchShifter::getLatencySamples() const noexcept
{
    return impl_ != nullptr && prepared_ ? impl_->engine.getLatencySamples() : 0;
}

void PitchShifter::process (const juce::AudioBuffer<float>& input,
                            juce::AudioBuffer<float>& output,
                            int numSamples)
{
    if (! prepared_ || numSamples <= 0)
        return;

    const int channels = std::min ({ 8,
                                     numChannels_,
                                     input.getNumChannels(),
                                     output.getNumChannels() });

    if (channels <= 0)
        return;

    const int samples = std::min ({ numSamples,
                                    input.getNumSamples(),
                                    output.getNumSamples() });

    std::array<const float*, 8> inputPointers {};
    std::array<float*, 8> outputPointers {};

    for (int ch = 0; ch < channels; ++ch)
    {
        inputPointers[static_cast<size_t> (ch)] = input.getReadPointer (ch);
        outputPointers[static_cast<size_t> (ch)] = output.getWritePointer (ch);
    }

    process (inputPointers.data(), outputPointers.data(), samples);

    for (int ch = channels; ch < output.getNumChannels(); ++ch)
        output.clear (ch, 0, samples);
}

void PitchShifter::process (const float* const* input,
                            float* const* output,
                            int numSamples)
{
    if (! prepared_ || impl_ == nullptr || numSamples <= 0)
        return;

    std::array<const float*, 8> inputChunk {};
    std::array<float*, 8> outputChunk {};

    for (int offset = 0; offset < numSamples; offset += maxBlockSize_)
    {
        const int chunk = std::min (maxBlockSize_, numSamples - offset);

        for (int ch = 0; ch < numChannels_ && ch < 8; ++ch)
        {
            inputChunk[static_cast<size_t> (ch)] = input[static_cast<size_t> (ch)] + offset;
            outputChunk[static_cast<size_t> (ch)] = output[static_cast<size_t> (ch)] + offset;
        }

        impl_->engine.process (inputChunk.data(), outputChunk.data(), chunk);
    }
}

} // namespace namberry
