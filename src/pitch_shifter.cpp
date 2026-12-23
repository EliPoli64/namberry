#include "namberry/PitchShifter.h"

#include <juce_core/juce_core.h>

#include "signalsmith-stretch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string_view>
#include <vector>

namespace namberry {

namespace {

// Minimal declarations for the optional Rubber Band C API. The library is
// loaded at runtime so the plugin remains buildable without Rubber Band
// headers or binaries. When it is unavailable, the self-contained Stretch
// engine below is used instead.
using RubberBandState = void*;

constexpr unsigned kRubberBandProcessRealTime       = 0x00000001u;
constexpr unsigned kRubberBandPitchHighConsistency = 0x04000000u;
constexpr unsigned kRubberBandChannelsTogether     = 0x10000000u;
constexpr unsigned kRubberBandWindowMedium          = 0x00100000u;
constexpr unsigned kRubberBandFormantShifted       = 0x00000000u;
constexpr unsigned kRubberBandFormantPreserved     = 0x01000000u;

class RubberBandApi
{
public:
    bool load()
    {
        if (loaded_)
            return available_;

        loaded_ = true;

        const char* names[] = {
            "librubberband.so.3",
            "librubberband.so",
            "rubberband",
#if JUCE_WINDOWS
            "rubberband.dll",
            "librubberband.dll",
#elif JUCE_MAC
            "librubberband.3.dylib",
            "librubberband.dylib",
#endif
        };

        for (const char* name : names)
        {
            if (! library.open (name))
                continue;

            liveNew = reinterpret_cast<LiveNew> (library.getFunction ("rubberband_live_new"));
            liveDelete = reinterpret_cast<LiveDelete> (library.getFunction ("rubberband_live_delete"));
            liveReset = reinterpret_cast<LiveReset> (library.getFunction ("rubberband_live_reset"));
            liveSetPitch = reinterpret_cast<LiveSetPitch> (library.getFunction ("rubberband_live_set_pitch_scale"));
            liveGetBlockSize = reinterpret_cast<LiveGetBlockSize> (library.getFunction ("rubberband_live_get_block_size"));
            liveGetStartDelay = reinterpret_cast<LiveGetStartDelay> (library.getFunction ("rubberband_live_get_start_delay"));
            liveShift = reinterpret_cast<LiveShift> (library.getFunction ("rubberband_live_shift"));
            liveSetFormantOption = reinterpret_cast<LiveSetFormantOption> (library.getFunction ("rubberband_live_set_formant_option"));
            liveSetFormantScale = reinterpret_cast<LiveSetFormantScale> (library.getFunction ("rubberband_live_set_formant_scale"));

            if (liveNew != nullptr && liveDelete != nullptr && liveReset != nullptr
                && liveSetPitch != nullptr && liveGetBlockSize != nullptr
                && liveGetStartDelay != nullptr && liveShift != nullptr)
            {
                available_ = true;
                return true;
            }

            library.close();
        }

        return false;
    }

    bool isAvailable() const noexcept { return available_; }

    juce::DynamicLibrary library;

    using LiveNew = RubberBandState (*) (unsigned int, unsigned int, unsigned int);
    using LiveDelete = void (*) (RubberBandState);
    using LiveReset = void (*) (RubberBandState);
    using LiveSetPitch = void (*) (RubberBandState, double);
    using LiveGetBlockSize = unsigned int (*) (RubberBandState);
    using LiveGetStartDelay = unsigned int (*) (RubberBandState);
    using LiveShift = void (*) (RubberBandState, const float* const*, float* const*);
    using LiveSetFormantOption = void (*) (RubberBandState, unsigned int);
    using LiveSetFormantScale = void (*) (RubberBandState, double);

    LiveNew liveNew = nullptr;
    LiveDelete liveDelete = nullptr;
    LiveReset liveReset = nullptr;
    LiveSetPitch liveSetPitch = nullptr;
    LiveGetBlockSize liveGetBlockSize = nullptr;
    LiveGetStartDelay liveGetStartDelay = nullptr;
    LiveShift liveShift = nullptr;
    LiveSetFormantOption liveSetFormantOption = nullptr;
    LiveSetFormantScale liveSetFormantScale = nullptr;

private:
    bool loaded_ = false;
    bool available_ = false;
};

RubberBandApi& rubberBandApi()
{
    static RubberBandApi api;
    api.load();
    return api;
}

enum class EnginePreference
{
    automatic,
    stretch,
    rubberBand
};

// Test and diagnostic hook. NAMBERRY_PITCH_ENGINE=stretch forces the
// self-contained phase-vocoder fallback and NAMBERRY_PITCH_ENGINE=rubberband
// forces the optional runtime library for the Quality engine. Low Latency
// always uses the built-in splice engine. Unset keeps the automatic choice
// (Rubber Band when available, Stretch otherwise) for Quality.
EnginePreference readEnginePreference()
{
    static const EnginePreference preference = []
    {
        const auto value = juce::SystemStats::getEnvironmentVariable (
                               juce::String ("NAMBERRY_PITCH_ENGINE"), juce::String())
                               .trim().toLowerCase();

        if (value == "stretch" || value == "signalsmith")
            return EnginePreference::stretch;

        if (value == "rubberband" || value == "rubber-band" || value == "rubber_band")
            return EnginePreference::rubberBand;

        return EnginePreference::automatic;
    }();

    return preference;
}

class AudioRing
{
public:
    void prepare (int channels, size_t capacity)
    {
        channels_ = std::max (1, channels);
        capacity_ = std::max<size_t> (1, capacity);
        data_.assign (static_cast<size_t> (channels_),
                      std::vector<float> (capacity_, 0.0f));
        read_ = 0;
        write_ = 0;
        count_ = 0;
    }

    void clear()
    {
        for (auto& channel : data_)
            std::fill (channel.begin(), channel.end(), 0.0f);

        read_ = 0;
        write_ = 0;
        count_ = 0;
    }

    void pushSilence (size_t numSamples)
    {
        const size_t n = std::min<size_t> (numSamples, capacity_ - count_);

        for (int ch = 0; ch < channels_; ++ch)
        {
            auto& dst = data_[static_cast<size_t> (ch)];

            for (size_t i = 0; i < n; ++i)
                dst[(write_ + i) % capacity_] = 0.0f;
        }

        write_ = (write_ + n) % capacity_;
        count_ += n;
    }

    size_t size() const noexcept { return count_; }

    void push (const float* const* input, int numSamples)
    {
        if (numSamples <= 0)
            return;

        const int n = std::min<int> (numSamples, static_cast<int> (capacity_ - count_));

        for (int ch = 0; ch < channels_; ++ch)
        {
            auto& dst = data_[static_cast<size_t> (ch)];
            const float* src = input[static_cast<size_t> (ch)];

            for (int i = 0; i < n; ++i)
                dst[(write_ + static_cast<size_t> (i)) % capacity_] = src[i];
        }

        write_ = (write_ + static_cast<size_t> (n)) % capacity_;
        count_ += static_cast<size_t> (n);
    }

    int pop (float* const* output, int numSamples)
    {
        if (numSamples <= 0)
            return 0;

        const int n = std::min<int> (numSamples, static_cast<int> (count_));

        for (int ch = 0; ch < channels_; ++ch)
        {
            auto& src = data_[static_cast<size_t> (ch)];
            float* dst = output[static_cast<size_t> (ch)];

            for (int i = 0; i < n; ++i)
                dst[i] = src[(read_ + static_cast<size_t> (i)) % capacity_];
        }

        read_ = (read_ + static_cast<size_t> (n)) % capacity_;
        count_ -= static_cast<size_t> (n);
        return n;
    }

    void advance (size_t numSamples)
    {
        const size_t n = std::min<size_t> (numSamples, count_);
        read_ = (read_ + n) % capacity_;
        count_ -= n;
    }

private:
    int channels_ = 2;
    size_t capacity_ = 1;
    std::vector<std::vector<float>> data_;
    size_t read_ = 0;
    size_t write_ = 0;
    size_t count_ = 0;
};

class PitchEngine
{
public:
    virtual ~PitchEngine() = default;

    virtual bool prepare (const juce::dsp::ProcessSpec& spec,
                          PitchShifter::QualityMode quality) = 0;
    virtual void reset() = 0;
    virtual void setTransposeSemitones (float) = 0;
    virtual void setTone (float tone) = 0;
    virtual void process (const float* const*, float* const*, int) = 0;

    virtual int getLatencySamples() const noexcept = 0;
    virtual bool isReady() const noexcept = 0;
    virtual const char* getName() const noexcept = 0;
};

class StretchEngine final : public PitchEngine
{
public:
    bool prepare (const juce::dsp::ProcessSpec& spec,
                  PitchShifter::QualityMode quality) override
    {
        numChannels_ = std::min (8, std::max (1, static_cast<int> (spec.numChannels)));
        maxBlockSize_ = std::max (1, static_cast<int> (spec.maximumBlockSize));
        sampleRate_ = spec.sampleRate;

        const auto sr = static_cast<float> (sampleRate_);

        // The analysis block sets the reported latency (the engine's latency
        // equals the block size), so it stays as configured. The hop is the
        // frame advance of the phase vocoder: it decides how far the phase of
        // a partial advances per frame. A long hop makes the measured advance
        // coarse and the transposed partial lands sharp - up to ~20-40 cents
        // at guitar low E with a 5 ms hop. Shortening the hop keeps the
        // transposition accurate for a modest CPU cost; the latency is
        // unaffected because the block size does not change.
        const float blockSeconds = quality == PitchShifter::QualityMode::quality
            ? 0.100f
            : 0.050f;
        const float hopSeconds = quality == PitchShifter::QualityMode::quality
            ? 0.004f
            : 0.003f;

        const int blockSamples = std::max (256, static_cast<int> (sr * blockSeconds));
        const int intervalSamples = std::max (64, static_cast<int> (sr * hopSeconds));

        stretch_.configure (numChannels_, blockSamples, intervalSamples, false);
        latencySamples_ = stretch_.inputLatency() + stretch_.outputLatency();

        inputPointers_.fill (nullptr);
        outputPointers_.fill (nullptr);

        reset();
        return true;
    }

    void reset() override { stretch_.reset(); }

    void setTransposeSemitones (float semitones) override
    {
        transposeSemitones_ = semitones;
        stretch_.setTransposeSemitones (semitones);
        applyFormant();
    }

    void setTone (float tone) override
    {
        tone_ = juce::jlimit (0.0f, 1.0f, tone);
        applyFormant();
    }

    void process (const float* const* input, float* const* output, int numSamples) override
    {
        if (numSamples <= 0)
            return;

        for (int offset = 0; offset < numSamples; offset += maxBlockSize_)
        {
            const int chunk = std::min (maxBlockSize_, numSamples - offset);

            for (int ch = 0; ch < numChannels_; ++ch)
            {
                inputPointers_[static_cast<size_t> (ch)] =
                    const_cast<float*> (input[static_cast<size_t> (ch)]) + offset;
                outputPointers_[static_cast<size_t> (ch)] =
                    output[static_cast<size_t> (ch)] + offset;
            }

            stretch_.process (inputPointers_.data(), chunk,
                              outputPointers_.data(), chunk);
        }
    }

    int getLatencySamples() const noexcept override { return latencySamples_; }
    bool isReady() const noexcept override { return true; }
    const char* getName() const noexcept override { return "Stretch"; }

private:
    // Tone controls how strongly the original formant envelope is preserved.
    // tone=1 matches the source formants (retains brightness on down-tuning);
    // tone=0 lets the formants shift naturally with the transposition.
    void applyFormant()
    {
        const float formantScale = std::pow (2.0f, transposeSemitones_ * (1.0f - tone_) / 12.0f);
        stretch_.setFormantFactor (formantScale, false);
    }

    signalsmith::stretch::SignalsmithStretch<float> stretch_;
    double sampleRate_ = 48000.0;
    int numChannels_ = 2;
    int maxBlockSize_ = 512;
    int latencySamples_ = 0;
    float transposeSemitones_ = 0.0f;
    float tone_ = 1.0f;
    std::array<float*, 8> inputPointers_ {};
    std::array<float*, 8> outputPointers_ {};
};

//==============================================================================
// Time-domain splice shifter used by the Low Latency mode.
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
//==============================================================================
// Lowest input fundamental the splice window can cover with a whole-period
// jump, plus the guard band the crossfade needs for drift and search margin.
// This sets a fixed ~29 ms Low Latency budget at every sample rate.
constexpr double kLowestSpliceHz = 41.0;        // 8-string low E
constexpr double kSpliceGuardSeconds = 0.0045;  // crossfade drift + margin
constexpr int kCorrelationPoints = 32;

class SpliceEngine final : public PitchEngine
{
public:
    bool prepare (const juce::dsp::ProcessSpec& spec,
                  PitchShifter::QualityMode /*quality*/) override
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

        ring_.assign (static_cast<size_t> (numChannels_),
                      std::vector<float> (static_cast<size_t> (capacity_), 0.0f));
        monoRing_.assign (static_cast<size_t> (capacity_), 0.0f);
        transientMask_.assign (static_cast<size_t> (capacity_), 0.0f);

        analysis_.assign (static_cast<size_t> (pitchAnalysisSize_), 0.0f);
        pitchScratch_.assign (
            static_cast<size_t> (pitchAnalysisSize_ / pitchDecimation_ + 1), 0.0f);
        pitchCorrelation_.assign (static_cast<size_t> (pitchMaxLag_ + 2), 0.0f);

        fadeGains_.assign (static_cast<size_t> (desiredFadeLength_ + 1), 0.0f);

        for (int i = 0; i <= desiredFadeLength_; ++i)
        {
            const float t = static_cast<float> (i) / static_cast<float> (desiredFadeLength_);
            fadeGains_[static_cast<size_t> (i)] =
                std::sin (t * juce::MathConstants<float>::halfPi);
        }

        reset();
        return true;
    }

    void reset() override
    {
        for (auto& channel : ring_)
            std::fill (channel.begin(), channel.end(), 0.0f);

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

    void setTransposeSemitones (float semitones) override
    {
        semitones_ = juce::jlimit (-12.0f, 12.0f, semitones);
        ratio_ = std::pow (2.0, static_cast<double> (semitones_) / 12.0);
    }

    // The splice engine is a time-domain resampler; Tone Match (formant
    // correction) is meaningful only for the phase-vocoder engines.
    void setTone (float) override {}

    void process (const float* const* input, float* const* output, int numSamples) override
    {
        if (numSamples <= 0)
            return;

        const double drift = 1.0 - ratio_;
        const bool moving = std::abs (drift) > 1.0e-12;
        const double absDrift = std::abs (drift);

        // Choose a crossfade that still leaves room for a meaningful splice
        // jump: the incoming grain must be able to drift through the fade.
        // Chords have several unrelated periods, so a longer fade smooths the
        // mismatch that a single splice cannot resolve.
        const int wantedFade = fundamentalCount_ >= 2
            ? desiredFadeLength_ * 2
            : desiredFadeLength_;

        fadeLength_ = moving
            ? std::min (wantedFade, std::max (8, static_cast<int> (
                  static_cast<double> (span_) / (2.0 * absDrift))))
            : wantedFade;

        fadeLength_ = juce::jmin (fadeLength_, span_ - 4);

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

            for (int ch = 0; ch < numChannels_; ++ch)
                ring_[static_cast<size_t> (ch)][static_cast<size_t> (writePos_)] =
                    input[static_cast<size_t> (ch)][i];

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

            for (int ch = 0; ch < numChannels_; ++ch)
            {
                const float a = readHermite (ch, headDelay_[from]);
                float b = fading_ ? readHermite (ch, headDelay_[to]) : 0.0f;

                if (fading_ && fadeInvert_)
                    b = -b;

                output[static_cast<size_t> (ch)][i] = gainFrom * a + gainTo * b;
            }

            if (fading_ && ++fadePos_ >= fadeLength_)
            {
                activeHead_ = fadeTo_;
                fading_ = false;
                fadePos_ = 0;
            }
        }
    }

    int getLatencySamples() const noexcept override { return latencySamples_; }
    bool isReady() const noexcept override { return true; }
    const char* getName() const noexcept override { return "Splice"; }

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

    float readHermite (int channel, double delay) const
    {
        return readHermiteFrom (ring_[static_cast<size_t> (channel)],
                                static_cast<double> (writePos_) - delay);
    }

    float readTransientWeight (double position) const
    {
        const int index = static_cast<int> (std::floor (position + 0.5));
        return transientMask_[static_cast<size_t> ((index + capacity_) & mask_)];
    }

    // Compares what the outgoing and incoming heads can already see: a window
    // that ends at the current read position and extends backwards at the
    // playback ratio. The later part of the fade reads audio that has not been
    // written yet, so it cannot be scored when the splice is chosen. Transient
    // weights bias the match away from windows containing a recent pick attack.
    double waveformCorrelation (double fromDelay, double toDelay) const
    {
        const int points = std::min (kCorrelationPoints, std::max (4, fadeLength_));
        double sumA = 0.0;
        double sumB = 0.0;
        double sumAA = 0.0;
        double sumBB = 0.0;
        double sumAB = 0.0;
        double weightSum = 0.0;

        for (int point = 0; point < points; ++point)
        {
            const int offset = points > 1
                ? point * (fadeLength_ - 1) / (points - 1)
                : 0;
            const double positionA = static_cast<double> (writePos_)
                                   - fromDelay - ratio_ * offset;
            const double positionB = static_cast<double> (writePos_)
                                   - toDelay - ratio_ * offset;
            const double weight = 1.0 + 3.0 * std::max (
                readTransientWeight (positionA), readTransientWeight (positionB));
            const double a = readHermiteFrom (monoRing_, positionA);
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
        double longestPeriod = 0.0;

        for (int p = 0; p < periodCount_; ++p)
            longestPeriod = std::max (longestPeriod, periods_[static_cast<size_t> (p)]);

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

        const auto considerJump = [&] (int jump)
        {
            jump = juce::jlimit (lowJump, jumpRoom, jump);
            const double newDelay = juce::jlimit (
                static_cast<double> (minDelay_), static_cast<double> (maxDelay_),
                hitLow ? oldDelay + static_cast<double> (jump)
                       : oldDelay - static_cast<double> (jump));
            const double correlation = waveformCorrelation (oldDelay, newDelay);
            const double waveformError = 0.5 * (1.0 - correlation);
            const double phase = phaseCost (jump, false);
            const double phaseWeight = phase >= 0.0 ? 0.28 : 0.0;
            const double tieBreak = 1.0e-3
                * static_cast<double> (jumpRoom - jump)
                / static_cast<double> (jumpRoom + 1);
            const double direct = (1.0 - phaseWeight) * waveformError
                                + phaseWeight * phase + tieBreak;

            if (direct < bestScore)
            {
                bestScore = direct;
                bestJump = jump;
                bestInvert = false;
            }

            if (allowInversion)
            {
                const double invertedPhase = phaseCost (jump, true);
                const double invertedError = 0.5 * (1.0 + correlation);
                const double inverted = (1.0 - phaseWeight) * invertedError
                                      + phaseWeight * invertedPhase
                                      + tieBreak + 1.0e-6;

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

        if (length < 64 || pitchCorrelation_.size() < 4)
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
                                     static_cast<int> (pitchCorrelation_.size()) - 2);

        if (maxLag <= minLag + 2)
            return;

        std::fill (pitchCorrelation_.begin(), pitchCorrelation_.end(), 0.0f);
        float globalMax = -1.0f;

        for (int lag = minLag; lag <= maxLag; ++lag)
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

            const double norm = std::sqrt (norm1 * norm2);

            if (norm > 0.0)
            {
                const float value = static_cast<float> (corr / norm);
                pitchCorrelation_[static_cast<size_t> (lag)] = value;
                globalMax = std::max (globalMax, value);
            }
        }

        if (globalMax <= 0.0f)
            return;

        const float threshold = std::max (0.5f, globalMax * 0.6f);
        int bestLag = 0;
        float bestValue = 0.0f;

        for (int lag = minLag + 1; lag < maxLag; ++lag)
        {
            const float value = pitchCorrelation_[static_cast<size_t> (lag)];

            if (value >= threshold
                && value >= pitchCorrelation_[static_cast<size_t> (lag - 1)]
                && value >= pitchCorrelation_[static_cast<size_t> (lag + 1)])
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
                if (pitchCorrelation_[static_cast<size_t> (lag)] > bestValue)
                {
                    bestValue = pitchCorrelation_[static_cast<size_t> (lag)];
                    bestLag = lag;
                }
            }
        }

        if (bestLag <= 0 || bestValue < 0.55f)
            return;

        float delta = 0.0f;
        const float c0 = pitchCorrelation_[static_cast<size_t> (bestLag - 1)];
        const float c1 = pitchCorrelation_[static_cast<size_t> (bestLag)];
        const float c2 = pitchCorrelation_[static_cast<size_t> (bestLag + 1)];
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
    std::vector<std::vector<float>> ring_;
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
    std::vector<float> pitchCorrelation_;
    int pitchMinLag_ = 2;
    int pitchMaxLag_ = 100;
    std::array<float, 5> periodHistory_ {};
    int periodHistoryCount_ = 0;
    int periodHistoryIndex_ = 0;
    double periodSamples_ = 0.0;
    static constexpr int kMaxPeriods = 4;
    std::array<double, kMaxPeriods> periods_ {};
    std::array<float, kMaxPeriods> periodWeights_ {};
    std::array<double, kMaxPeriods> phaseErrors_ {};
    int periodCount_ = 0;
    int fundamentalCount_ = 0;
};

class RubberBandEngine final : public PitchEngine
{
public:
    bool prepare (const juce::dsp::ProcessSpec& spec,
                  PitchShifter::QualityMode quality) override
    {
        auto& api = rubberBandApi();

        if (! api.isAvailable())
            return false;

        numChannels_ = std::min (2, std::max (1, static_cast<int> (spec.numChannels)));
        maxBlockSize_ = std::max (1, static_cast<int> (spec.maximumBlockSize));
        sampleRate_ = spec.sampleRate;

        const unsigned options =
            kRubberBandProcessRealTime
            | kRubberBandPitchHighConsistency
            | kRubberBandChannelsTogether
            | (quality == PitchShifter::QualityMode::quality
                   ? kRubberBandWindowMedium
                   : 0u);

        state_ = api.liveNew (static_cast<unsigned> (sampleRate_),
                             static_cast<unsigned> (numChannels_),
                             options);

        if (state_ == nullptr)
            return false;

        blockSize_ = std::max (1, static_cast<int> (api.liveGetBlockSize (state_)));
        startDelay_ = std::max (0, static_cast<int> (api.liveGetStartDelay (state_)));

        // The fixed-block scheduler emits output one engine block at a time.
        // Count that scheduling quantisation as part of the reported latency
        // and pre-fill the output FIFO accordingly, so the wet/dry alignment
        // stays fixed for any host block size.
        latencySamples_ = startDelay_ + blockSize_;

        inputChunk_.assign (static_cast<size_t> (numChannels_),
                            std::vector<float> (static_cast<size_t> (blockSize_), 0.0f));
        outputChunk_.assign (static_cast<size_t> (numChannels_),
                             std::vector<float> (static_cast<size_t> (blockSize_), 0.0f));

        for (int ch = 0; ch < numChannels_; ++ch)
        {
            inputChunkPointers_[static_cast<size_t> (ch)] =
                inputChunk_[static_cast<size_t> (ch)].data();
            outputChunkPointers_[static_cast<size_t> (ch)] =
                outputChunk_[static_cast<size_t> (ch)].data();
        }

        const size_t ringCapacity = static_cast<size_t> (
            std::max (maxBlockSize_, blockSize_) * 4
            + std::max (0, latencySamples_) + 16);

        inputRing_.prepare (numChannels_, ringCapacity);
        outputRing_.prepare (numChannels_, ringCapacity);

        reset();
        return true;
    }

    ~RubberBandEngine() override
    {
        auto& api = rubberBandApi();

        if (state_ != nullptr && api.liveDelete != nullptr)
            api.liveDelete (state_);

        state_ = nullptr;
    }

    void reset() override
    {
        auto& api = rubberBandApi();

        if (state_ != nullptr && api.liveReset != nullptr)
            api.liveReset (state_);

        inputRing_.clear();
        outputRing_.clear();

        // Make the fixed-block scheduler a deterministic part of the reported
        // latency instead of letting host block sizes decide when output is
        // first available.
        outputRing_.pushSilence (static_cast<size_t> (blockSize_));
    }

    void setTransposeSemitones (float semitones) override
    {
        transposeSemitones_ = semitones;

        auto& api = rubberBandApi();

        if (state_ != nullptr && api.liveSetPitch != nullptr)
            api.liveSetPitch (state_, std::pow (2.0, semitones / 12.0));

        applyFormant();
    }

    void setTone (float tone) override
    {
        auto& api = rubberBandApi();

        if (state_ == nullptr)
            return;

        tone_ = juce::jlimit (0.0f, 1.0f, tone);
        applyFormant();
    }

    void process (const float* const* input, float* const* output, int numSamples) override
    {
        if (state_ == nullptr || numSamples <= 0)
        {
            for (int ch = 0; ch < numChannels_; ++ch)
                std::fill (output[ch], output[ch] + numSamples, 0.0f);

            return;
        }

        auto& api = rubberBandApi();

        inputRing_.push (input, numSamples);

        while (inputRing_.size() >= static_cast<size_t> (blockSize_))
        {
            inputRing_.pop (inputChunkPointers_.data(), blockSize_);
            api.liveShift (state_,
                           const_cast<const float* const*> (inputChunkPointers_.data()),
                           outputChunkPointers_.data());
            outputRing_.push (outputChunkPointers_.data(), blockSize_);
        }

        const int written = outputRing_.pop (output, numSamples);

        for (int ch = 0; ch < numChannels_; ++ch)
            std::fill (output[ch] + written, output[ch] + numSamples, 0.0f);
    }

    int getLatencySamples() const noexcept override { return latencySamples_; }
    bool isReady() const noexcept override { return state_ != nullptr; }
    const char* getName() const noexcept override { return "RubberBand"; }

private:
    // tone=1 preserves the original formant envelope (retains brightness on
    // down-tuning); tone=0 lets the formants shift naturally with the pitch.
    // Rubber Band expresses this as a formant pitch-scale, where the "matched"
    // scale is the reciprocal of the transposition ratio.
    void applyFormant()
    {
        auto& api = rubberBandApi();

        if (state_ == nullptr)
            return;

        const bool matched = tone_ > 0.001f;

        if (api.liveSetFormantOption != nullptr)
            api.liveSetFormantOption (state_, matched
                ? kRubberBandFormantPreserved
                : kRubberBandFormantShifted);

        if (matched && api.liveSetFormantScale != nullptr)
        {
            // Continuous blend: tone=1 -> full reciprocal scale (formants kept
            // in place), tone=0 -> 1.0 (formants follow the pitch).
            const double ratio = std::pow (2.0, transposeSemitones_ / 12.0);
            const double scale = std::pow (ratio, -static_cast<double> (tone_));
            api.liveSetFormantScale (state_, scale);
        }
    }

    RubberBandState state_ = nullptr;
    double sampleRate_ = 48000.0;
    int numChannels_ = 2;
    int maxBlockSize_ = 512;
    int blockSize_ = 512;
    int startDelay_ = 0;
    int latencySamples_ = 0;
    float transposeSemitones_ = 0.0f;
    float tone_ = 1.0f;

    AudioRing inputRing_;
    AudioRing outputRing_;
    std::vector<std::vector<float>> inputChunk_;
    std::vector<std::vector<float>> outputChunk_;
    std::array<float*, 8> inputChunkPointers_ {};
    std::array<float*, 8> outputChunkPointers_ {};
};

std::unique_ptr<PitchEngine> createEngine (bool preferRubberBand)
{
    if (preferRubberBand)
        return std::make_unique<RubberBandEngine>();

    return std::make_unique<StretchEngine>();
}

} // namespace

struct PitchShifter::Impl
{
    std::unique_ptr<PitchEngine> engines[2];
    int active = 0;
    float semitones = 0.0f;
    float tone = 1.0f;
};

PitchShifter::PitchShifter() : impl_ (std::make_unique<Impl>()) {}
PitchShifter::~PitchShifter() = default;

void PitchShifter::prepare (const juce::dsp::ProcessSpec& spec, QualityMode quality)
{
    numChannels_ = std::max (1, static_cast<int> (spec.numChannels));
    maxBlockSize_ = std::max (1, static_cast<int> (spec.maximumBlockSize));
    quality_ = quality;

    const auto preference = readEnginePreference();
    const bool preferRubberBand = preference == EnginePreference::rubberBand
                                || (preference == EnginePreference::automatic
                                    && rubberBandApi().isAvailable());

    for (int i = 0; i < 2; ++i)
    {
        const auto mode = i == 0 ? QualityMode::lowLatency : QualityMode::quality;
        std::unique_ptr<PitchEngine> engine;

        if (mode == QualityMode::lowLatency)
        {
            // Low Latency is always the deterministic splice engine. This
            // also keeps "quality off" genuinely low-latency when Rubber Band is
            // installed, instead of inheriting its much longer block size.
            engine = std::make_unique<SpliceEngine>();
            engine->prepare (spec, mode);
        }
        else
        {
            engine = createEngine (preferRubberBand);

            if (! engine->prepare (spec, mode))
            {
                engine = std::make_unique<StretchEngine>();
                engine->prepare (spec, mode);
            }
        }

        impl_->engines[static_cast<size_t> (i)] = std::move (engine);
    }

    impl_->active = quality == QualityMode::quality ? 1 : 0;
    impl_->engines[static_cast<size_t> (impl_->active)]->setTransposeSemitones (impl_->semitones);
    impl_->engines[static_cast<size_t> (impl_->active)]->setTone (impl_->tone);
    prepared_ = true;
}

void PitchShifter::reset()
{
    if (impl_ == nullptr)
        return;

    for (auto& engine : impl_->engines)
        if (engine != nullptr)
            engine->reset();
}

void PitchShifter::setQualityMode (QualityMode quality)
{
    quality_ = quality;

    if (impl_ == nullptr || ! prepared_)
        return;

    const int next = quality == QualityMode::quality ? 1 : 0;

    if (impl_->active != next)
    {
        impl_->active = next;
        impl_->engines[static_cast<size_t> (next)]->reset();
        impl_->engines[static_cast<size_t> (next)]->setTransposeSemitones (impl_->semitones);
        impl_->engines[static_cast<size_t> (next)]->setTone (impl_->tone);
    }
}

void PitchShifter::setTransposeSemitones (float semitones)
{
    if (impl_ == nullptr)
        return;

    impl_->semitones = semitones;

    if (prepared_)
        impl_->engines[static_cast<size_t> (impl_->active)]->setTransposeSemitones (semitones);
}

void PitchShifter::setTone (float tone)
{
    tone_ = juce::jlimit (0.0f, 1.0f, tone);

    if (impl_ == nullptr)
        return;

    impl_->tone = tone_;

    if (prepared_)
        impl_->engines[static_cast<size_t> (impl_->active)]->setTone (tone_);
}

int PitchShifter::getLatencySamples() const noexcept
{
    return impl_ != nullptr && prepared_
        ? impl_->engines[static_cast<size_t> (impl_->active)]->getLatencySamples()
        : 0;
}

int PitchShifter::getMaxLatencySamples() const noexcept
{
    if (impl_ == nullptr || ! prepared_)
        return 0;

    int maximum = 0;

    for (const auto& engine : impl_->engines)
        if (engine != nullptr)
            maximum = std::max (maximum, engine->getLatencySamples());

    return maximum;
}

bool PitchShifter::isRubberBandAvailable() const noexcept
{
    return impl_ != nullptr && prepared_
        && std::string_view (impl_->engines[static_cast<size_t> (impl_->active)]->getName())
               == "RubberBand";
}

const char* PitchShifter::getEngineName() const noexcept
{
    return impl_ != nullptr && prepared_
        ? impl_->engines[static_cast<size_t> (impl_->active)]->getName()
        : "None";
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
    if (! prepared_ || impl_ == nullptr
        || impl_->engines[static_cast<size_t> (impl_->active)] == nullptr
        || numSamples <= 0)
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

        impl_->engines[static_cast<size_t> (impl_->active)]->process (
            inputChunk.data(), outputChunk.data(), chunk);
    }
}

} // namespace namberry
