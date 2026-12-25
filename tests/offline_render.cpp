// Offline render smoke test for NAMBerry.
//
// Usage:
//   NAMBerryOfflineTest [path/to/model.nam]
//
// Renders a 220 Hz sine through the full processor and checks that the output
// is finite, non-silent, not clipping wildly, and identical on both channels
// (the NAM amp path is mono-summed and copied to both outputs).

#include "PluginProcessor.h"

#include "namberry/PostAmpEQ.h"
#include "namberry/RoomSim.h"
#include "namberry/SignalSpectrum.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <tuple>
#include <utility>

namespace {

juce::File writeTestReverbIr (double sampleRate,
                              int tapSample = 16,
                              const char* fileName = "namberry-reverb-ir-test.wav");

float estimateFrequency (const std::vector<float>& samples, double sampleRate)
{
    const int n = static_cast<int> (samples.size());

    if (n < 2048)
        return 0.0f;

    double mean = 0.0;
    for (float v : samples)
        mean += v;
    mean /= n;

    std::vector<double> x (static_cast<size_t> (n));
    for (int i = 0; i < n; ++i)
        x[(size_t) i] = samples[(size_t) i] - mean;

    const int minLag = juce::jmax (2, static_cast<int> (sampleRate / 1200.0));
    const int maxLag = juce::jmin (n / 2, static_cast<int> (sampleRate / 50.0));

    std::vector<double> correlation (static_cast<size_t> (maxLag + 1), 0.0);
    double maxCorr = -1.0;

    for (int lag = minLag; lag <= maxLag; ++lag)
    {
        double corr = 0.0;
        double norm1 = 0.0;
        double norm2 = 0.0;

        for (int i = 0; i + lag < n; ++i)
        {
            corr += x[(size_t) i] * x[(size_t) (i + lag)];
            norm1 += x[(size_t) i] * x[(size_t) i];
            norm2 += x[(size_t) (i + lag)] * x[(size_t) (i + lag)];
        }

        const double norm = std::sqrt (norm1 * norm2);

        if (norm > 0.0)
        {
            correlation[(size_t) lag] = corr / norm;
            maxCorr = juce::jmax (maxCorr, correlation[(size_t) lag]);
        }
    }

    if (maxCorr <= 0.0)
        return 0.0f;

    // Pick the first strong local maximum, not the highest one: a periodic
    // signal correlates almost equally well at every multiple of its period.
    int bestLag = 0;
    const double threshold = maxCorr * 0.8;

    for (int lag = minLag + 1; lag < maxLag; ++lag)
    {
        const double c = correlation[(size_t) lag];

        if (c >= threshold
            && c >= correlation[(size_t) (lag - 1)]
            && c >= correlation[(size_t) (lag + 1)])
        {
            bestLag = lag;
            break;
        }
    }

    if (bestLag <= 0)
        return 0.0f;

    return static_cast<float> (sampleRate / bestLag);
}

float goertzelMagnitude (const std::vector<float>& samples, double frequency, double sampleRate)
{
    const double w = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;
    const double c = 2.0 * std::cos (w);
    double s0 = 0.0, s1 = 0.0, s2 = 0.0;

    for (float v : samples)
    {
        s0 = v + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }

    const double power = s1 * s1 + s2 * s2 - c * s1 * s2;
    return (float) (std::sqrt (juce::jmax (0.0, power)) / juce::jmax (1, (int) samples.size()));
}

float estimateZeroCrossingFrequency (const std::vector<float>& samples, double sampleRate)
{
    const int n = static_cast<int> (samples.size());

    if (n < 4)
        return 0.0f;

    double mean = 0.0;
    for (float v : samples)
        mean += v;
    mean /= n;

    double firstCrossing = -1.0;
    double lastCrossing = -1.0;
    int crossings = 0;

    for (int i = 1; i < n; ++i)
    {
        const double a = samples[(size_t) (i - 1)] - mean;
        const double b = samples[(size_t) i] - mean;

        if (a <= 0.0 && b > 0.0)
        {
            const double fraction = -a / (b - a);
            const double position = (i - 1) + fraction;

            if (firstCrossing < 0.0)
                firstCrossing = position;

            lastCrossing = position;
            ++crossings;
        }
    }

    if (crossings < 3 || lastCrossing <= firstCrossing)
        return 0.0f;

    return static_cast<float> (sampleRate * (crossings - 1)
                               / (lastCrossing - firstCrossing));
}

int runPitchTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    constexpr double inputFrequency = 220.0;

    struct Case { int semitones; bool bypass; float mix; const char* name; };

    const Case cases[] = {
        { 12,  false, 1.0f, "+12 st" },
        { 7,   false, 1.0f, "+7 st" },
        { 5,   false, 1.0f, "+5 st" },
        { -5,  false, 1.0f, "-5 st" },
        { -12, false, 1.0f, "-12 st" },
        { 7,   false, 0.0f, "+7 st mix=0" },
        { 7,   true,  1.0f, "+7 st bypass" }
    };

    bool allPassed = true;

    // Latency should only be reported while pitch shifting is active.
    {
        namberry::DigitalCapo latencyCapo;
        juce::dsp::ProcessSpec latencySpec;
        latencySpec.sampleRate = sampleRate;
        latencySpec.maximumBlockSize = blockSize;
        latencySpec.numChannels = 2;
        latencyCapo.prepare (latencySpec);

        juce::AudioBuffer<float> latencyBuffer (2, blockSize);
        juce::MidiBuffer latencyMidi;

        const bool startsInactive = latencyCapo.getReportedLatencySamples() == 0;

        latencyBuffer.clear();
        latencyBuffer.setSample (0, 0, 1.0f);
        latencyBuffer.setSample (1, 0, 1.0f);
        latencyCapo.processBlock (latencyBuffer, latencyMidi);
        const bool immediateDry = std::abs (latencyBuffer.getSample (0, 0) - 1.0f) < 1.0e-6f;

        latencyCapo.setSemitones (7.0f);
        latencyCapo.setMix (1.0f);
        latencyCapo.setBypass (false);
        latencyBuffer.clear();
        latencyCapo.processBlock (latencyBuffer, latencyMidi);
        const bool activeReportsLatency = latencyCapo.getReportedLatencySamples()
                                       == latencyCapo.getLatencySamples()
                                       && latencyCapo.getReportedLatencySamples() > 0;

        latencyCapo.setSemitones (0.0f);
        for (int block = 0; block < 12; ++block)
        {
            latencyBuffer.clear();
            latencyCapo.processBlock (latencyBuffer, latencyMidi);
        }

        const bool inactiveAgain = latencyCapo.getReportedLatencySamples() == 0;
        // The splice window holds a whole input period down to 41 Hz plus its
        // crossfade guard, so the stage reports roughly 29 ms.
        const bool lowLatencyIsFast =
            latencyCapo.getLatencySamples() > 0
            && latencyCapo.getLatencySamples() <= static_cast<int> (0.032 * sampleRate);
        const bool latencyPassed = startsInactive && immediateDry
                                && activeReportsLatency && inactiveAgain
                                && lowLatencyIsFast;
        allPassed = allPassed && latencyPassed;

        std::cout << "Pitch latency switching: inactive=" << startsInactive
                  << " immediate-dry=" << immediateDry
                  << " active=" << activeReportsLatency
                  << " inactive-again=" << inactiveAgain
                  << " fast-latency=" << lowLatencyIsFast
                  << " " << (latencyPassed ? "PASS" : "FAIL") << "\n";
    }

    for (const auto& testCase : cases)
    {
        namberry::DigitalCapo capo;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;
        capo.prepare (spec);
        capo.setSemitones (static_cast<float> (testCase.semitones));
        capo.setMix (testCase.mix);
        capo.setBypass (testCase.bypass);

        if (&testCase == &cases[0])
            std::cout << "Pitch latency=" << capo.getLatencySamples()
                      << " samples ("
                      << 1000.0 * capo.getLatencySamples() / sampleRate
                      << " ms)\n";

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;

        const bool shifted = ! testCase.bypass && testCase.mix > 0.0f;
        const double expected = inputFrequency
            * std::pow (2.0, (shifted ? testCase.semitones : 0) / 12.0);

        std::vector<float> captured;
        captured.reserve (32768);

        double phase = 0.0;
        const int totalBlocks = 300;
        const int skipSamples = capo.getLatencySamples() + 48000 / 2;

        for (int block = 0; block < totalBlocks; ++block)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const float s = 0.2f * static_cast<float> (std::sin (phase));
                phase += 2.0 * juce::MathConstants<double>::pi * inputFrequency / sampleRate;
                buffer.setSample (0, i, s);
                buffer.setSample (1, i, s);
            }

            capo.processBlock (buffer, midi);

            if (block * blockSize >= skipSamples)
            {
                for (int i = 0; i < blockSize && captured.size() < 32768; ++i)
                    captured.push_back (buffer.getSample (0, i));
            }
        }

        const float measured = estimateFrequency (captured, sampleRate);
        const float zeroCrossing = estimateZeroCrossingFrequency (captured, sampleRate);

        constexpr int fftOrder = 13;
        constexpr int fftSize = 1 << fftOrder;
        std::vector<float> fftData (static_cast<size_t> (fftSize * 2), 0.0f);

        for (int i = 0; i < fftSize && i < (int) captured.size(); ++i)
        {
            const float window = 0.5f - 0.5f * std::cos (
                2.0f * juce::MathConstants<float>::pi * (float) i / (float) (fftSize - 1));
            fftData[(size_t) i] = captured[(size_t) i] * window;
        }

        juce::dsp::FFT fft (fftOrder);
        fft.performFrequencyOnlyForwardTransform (fftData.data());

        int peakBin = 1;
        for (int i = 2; i < fftSize / 2; ++i)
            if (fftData[(size_t) i] > fftData[(size_t) peakBin])
                peakBin = i;

        const float fftFrequency = (float) peakBin * (float) sampleRate / (float) fftSize;

        const float primary = zeroCrossing > 0.0f ? zeroCrossing : measured;
        const float cents = primary > 0.0f
            ? 1200.0f * std::log2 (primary / (float) expected)
            : 9999.0f;

        const float magExpected = goertzelMagnitude (captured, expected, sampleRate);
        const float magInput = goertzelMagnitude (captured, inputFrequency, sampleRate);

        const bool harmonicOk = shifted
            ? magExpected > magInput
            : magExpected >= magInput * 0.99f;

        const bool passed = std::abs (cents) < 30.0f && harmonicOk;
        allPassed = allPassed && passed;

        std::cout << "Pitch " << testCase.name
                  << ": expected " << expected
                  << " Hz, zero-cross " << zeroCrossing
                  << " Hz, autocorr " << measured
                  << " Hz (" << cents << " cents), FFT " << fftFrequency
                  << " Hz, magExp=" << magExpected
                  << " magIn=" << magInput
                  << " " << (passed ? "PASS" : "FAIL") << "\n";
    }

    std::cout << (allPassed ? "PASS" : "FAIL") << "\n";
    return allPassed ? 0 : 2;
}

int runPitchLowNoteTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    struct Case { double frequency; int semitones; };
    const Case cases[] = {
        { 82.41,   7 },
        { 82.41, -12 },
        { 110.0,  -5 },
        { 73.42, -12 },   // Drop D low string
        { 55.0,  -12 },   // Drop A / 7-string low B
        { 41.2,  -12 }    // 8-string low E: bottom of the splice window
    };

    bool allPassed = true;

    for (const auto& testCase : cases)
    {
        namberry::DigitalCapo capo;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;
        capo.prepare (spec);
        capo.setSemitones (static_cast<float> (testCase.semitones));
        capo.setMix (1.0f);
        capo.setBypass (false);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        double phase = 0.0;
        std::vector<float> captured;
        captured.reserve (32768);
        double inputEnergy = 0.0;
        double outputEnergy = 0.0;

        const int totalBlocks = 320;
        const int skipSamples = capo.getLatencySamples() + 24000;

        for (int block = 0; block < totalBlocks; ++block)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const float s = 0.2f * static_cast<float> (std::sin (phase));
                phase += 2.0 * juce::MathConstants<double>::pi * testCase.frequency / sampleRate;
                buffer.setSample (0, i, s);
                buffer.setSample (1, i, s);
                inputEnergy += static_cast<double> (s) * s;
            }

            capo.processBlock (buffer, midi);

            if (block * blockSize >= skipSamples)
            {
                for (int i = 0; i < blockSize; ++i)
                {
                    const float sample = buffer.getSample (0, i);
                    outputEnergy += static_cast<double> (sample) * sample;

                    if (captured.size() < 32768)
                        captured.push_back (sample);
                }
            }
        }

        const double expected = testCase.frequency
            * std::pow (2.0, testCase.semitones / 12.0);
        const float measured = estimateFrequency (captured, sampleRate);
        const float zeroCrossing = estimateZeroCrossingFrequency (captured, sampleRate);

        constexpr int fftOrder = 14;
        constexpr int fftSize = 1 << fftOrder;
        std::vector<float> fftData (static_cast<size_t> (fftSize * 2), 0.0f);

        for (int i = 0; i < fftSize && i < (int) captured.size(); ++i)
        {
            const float window = 0.5f - 0.5f * std::cos (
                2.0f * juce::MathConstants<float>::pi * (float) i / (float) (fftSize - 1));
            fftData[(size_t) i] = captured[(size_t) i] * window;
        }

        juce::dsp::FFT fft (fftOrder);
        fft.performFrequencyOnlyForwardTransform (fftData.data());

        int peakBin = 1;
        for (int i = 2; i < fftSize / 2; ++i)
            if (fftData[(size_t) i] > fftData[(size_t) peakBin])
                peakBin = i;

        const float fftFrequency = (float) peakBin * (float) sampleRate / (float) fftSize;
        // Zero-crossing is sub-cent for these clean tones and, unlike the FFT
        // peak, is not quantised by the bin width (which is useless below
        // ~40 Hz with a 16384-point transform). Fall back to the FFT if the
        // zero-crossing estimate is unavailable.
        const float primary = zeroCrossing > 0.0f ? zeroCrossing : fftFrequency;
        const float cents = primary > 0.0f
            ? 1200.0f * std::log2 (primary / static_cast<float> (expected))
            : 9999.0f;

        const double energyRatio = inputEnergy > 0.0
            ? std::sqrt (outputEnergy / inputEnergy)
            : 0.0;
        const bool passed = std::abs (cents) < 15.0f && energyRatio > 0.25;

        allPassed = allPassed && passed;
        std::cout << "low pitch " << testCase.frequency << " Hz "
                  << testCase.semitones << " st: expected " << expected
                  << " Hz, zero-cross " << zeroCrossing
                  << " Hz, autocorr " << measured
                  << " Hz, FFT " << fftFrequency
                  << " Hz (" << cents << " cents), energy=" << energyRatio
                  << " " << (passed ? "PASS" : "FAIL") << "\n";
    }

    std::cout << (allPassed ? "PASS" : "FAIL") << "\n";
    return allPassed ? 0 : 2;
}

int runPitchBlockSizeTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr double inputFrequency = 220.0;
    const int blockSizes[] = { 128, 192, 256, 512 };

    bool allPassed = true;

    for (int blockSize : blockSizes)
    {
        namberry::DigitalCapo capo;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = 128; // deliberately smaller than the first test block
        spec.numChannels = 2;
        capo.prepare (spec);
        capo.setSemitones (7.0f);
        capo.setMix (1.0f);
        capo.setBypass (false);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        double phase = 0.0;
        std::vector<float> captured;
        captured.reserve (32768);
        bool finite = true;

        for (int block = 0; block < 220; ++block)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const float s = 0.2f * static_cast<float> (std::sin (phase));
                phase += 2.0 * juce::MathConstants<double>::pi * inputFrequency / sampleRate;
                buffer.setSample (0, i, s);
                buffer.setSample (1, i, s);
            }

            capo.processBlock (buffer, midi);

            for (int i = 0; i < blockSize; ++i)
                finite = finite && std::isfinite (buffer.getSample (0, i));

            if (block * blockSize >= 24000)
                for (int i = 0; i < blockSize && captured.size() < 32768; ++i)
                    captured.push_back (buffer.getSample (0, i));
        }

        const float measured = estimateZeroCrossingFrequency (captured, sampleRate);
        const double expected = inputFrequency * std::pow (2.0, 7.0 / 12.0);
        const float cents = measured > 0.0f
            ? 1200.0f * std::log2 (measured / static_cast<float> (expected))
            : 9999.0f;

        const bool passed = finite && std::abs (cents) < 40.0f;
        allPassed = allPassed && passed;

        std::cout << "pitch block " << blockSize
                  << ": " << measured << " Hz (" << cents << " cents)"
                  << " " << (passed ? "PASS" : "FAIL") << "\n";
    }

    return allPassed ? 0 : 2;
}

int runPitchChordTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    struct Chord
    {
        const char* name;
        std::array<float, 3> notes;
        int semitones;
    };

    // Each shifted note must land on a frequency that is not shared with an
    // original note, otherwise the Goertzel probe at that frequency measures
    // leakage from the untouched chord tone instead of the shifted one. E5 down
    // a fifth (the old case) maps the octave onto the fifth's own frequency, so
    // it cannot be scored per-note; a whole-tone shift avoids the overlap and
    // still exercises the low strings.
    const Chord chords[] = {
        { "C major +5", { 130.81f, 164.81f, 196.00f }, 5 },
        { "E5 -2",      { 82.41f, 123.47f, 164.81f }, -2 },
        { "A5 -2",      { 55.00f, 82.41f, 110.00f }, -2 }
    };

    bool allPassed = true;

    for (const auto& chord : chords)
    {
        namberry::DigitalCapo capo;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;
        capo.prepare (spec);
        capo.setSemitones (static_cast<float> (chord.semitones));
        capo.setMix (1.0f);
        capo.setBypass (false);

        const double ratio = std::pow (2.0, chord.semitones / 12.0);
        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        std::vector<float> captured;
        captured.reserve (48000);
        std::array<double, 3> phases { 0.0, 0.0, 0.0 };

        long long produced = 0;
        const long long captureStart =
            static_cast<long long> (0.5 * sampleRate) + capo.getLatencySamples();
        const int totalBlocks = static_cast<int> (3.0 * sampleRate / blockSize);

        for (int block = 0; block < totalBlocks; ++block)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                double summed = 0.0;

                for (size_t n = 0; n < chord.notes.size(); ++n)
                {
                    const double p = phases[n];
                    summed += std::sin (p) + 0.5 * std::sin (2.0 * p)
                            + 0.25 * std::sin (3.0 * p);
                    phases[n] += 2.0 * juce::MathConstants<double>::pi
                               * chord.notes[n] / sampleRate;
                }

                const float value = 0.06f * static_cast<float> (summed);
                buffer.setSample (0, i, value);
                buffer.setSample (1, i, value);
                ++produced;
            }

            capo.processBlock (buffer, midi);

            if (produced >= captureStart && captured.size() < 48000)
            {
                for (int i = 0; i < blockSize && captured.size() < 48000; ++i)
                    captured.push_back (buffer.getSample (0, i));
            }
        }

        double totalShifted = 0.0;
        double totalOriginal = 0.0;
        int dominantNotes = 0;
        double weakestRatio = 1.0e9;

        for (size_t n = 0; n < chord.notes.size(); ++n)
        {
            const double originalHz = chord.notes[n];
            const double shiftedHz = originalHz * ratio;
            const float shifted = goertzelMagnitude (captured, shiftedHz, sampleRate);
            const float original = goertzelMagnitude (captured, originalHz, sampleRate);
            const double noteRatio = original > 0.0f ? shifted / original : 0.0;

            totalShifted += shifted;
            totalOriginal += original;
            weakestRatio = juce::jmin (weakestRatio, noteRatio);

            if (noteRatio > 1.2)
                ++dominantNotes;

            std::cout << "  chord note " << originalHz << " -> " << shiftedHz
                      << " shifted=" << shifted << " original=" << original
                      << " ratio=" << noteRatio << "\n";
        }

        // A single splice cannot align every note of a chord perfectly. Require
        // the shifted chord to dominate overall, at least two notes to dominate,
        // and every note's shifted energy to exceed its leftover original
        // energy (weakest > 0.8 keeps a real gain instead of a tie).
        const bool chordPassed = dominantNotes >= 2
                              && weakestRatio > 0.8
                              && totalShifted > totalOriginal * 1.1;
        allPassed = allPassed && chordPassed;

        std::cout << "chord " << chord.name
                  << " shifted/original=" << (totalOriginal > 0.0
                                                  ? totalShifted / totalOriginal
                                                  : 0.0)
                  << " dominant=" << dominantNotes << "/" << chord.notes.size()
                  << " weakest=" << weakestRatio
                  << " " << (chordPassed ? "PASS" : "FAIL") << "\n";
    }

    // Exercise repeated pluck-like attacks so the transient-weighted splice
    // search is tested independently of the steady-state chord measurements.
    {
        namberry::DigitalCapo capo;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;
        capo.prepare (spec);
        capo.setSemitones (5.0f);
        capo.setMix (1.0f);
        capo.setBypass (false);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        std::array<double, 3> phases { 0.0, 0.0, 0.0 };
        const std::array<float, 3> notes { 55.0f, 82.41f, 110.0f };
        double outputEnergy = 0.0;
        float peak = 0.0f;
        bool finite = true;
        long long produced = 0;
        const int attackPeriod = static_cast<int> (sampleRate * 0.30);

        for (int block = 0; block < static_cast<int> (2.0 * sampleRate / blockSize); ++block)
        {
            for (int i = 0; i < blockSize; ++i, ++produced)
            {
                double summed = 0.0;

                for (size_t n = 0; n < notes.size(); ++n)
                {
                    summed += std::sin (phases[n]) + 0.5 * std::sin (2.0 * phases[n]);
                    phases[n] += 2.0 * juce::MathConstants<double>::pi
                               * notes[n] / sampleRate;
                }

                const int sinceAttack = static_cast<int> (produced % attackPeriod);
                const double envelope = 0.18 + 0.82 * std::exp (
                    -static_cast<double> (sinceAttack) / (0.025 * sampleRate));
                const float value = 0.04f * static_cast<float> (summed * envelope);
                buffer.setSample (0, i, value);
                buffer.setSample (1, i, value);
            }

            capo.processBlock (buffer, midi);

            for (int i = 0; i < blockSize; ++i)
            {
                const float value = buffer.getSample (0, i);
                finite = finite && std::isfinite (value);
                peak = std::max (peak, std::abs (value));

                if (produced > capo.getLatencySamples() + sampleRate / 4)
                    outputEnergy += static_cast<double> (value) * value;
            }
        }

        const bool transientPassed = finite && peak > 0.005f && peak < 0.8f
                                  && outputEnergy > 1.0;
        allPassed = allPassed && transientPassed;
        std::cout << "pitch transient attacks: finite=" << finite
                  << " peak=" << peak << " energy=" << outputEnergy
                  << " " << (transientPassed ? "PASS" : "FAIL") << "\n";
    }

    std::cout << (allPassed ? "PASS" : "FAIL") << "\n";
    return allPassed ? 0 : 2;
}

int runPitchRobustnessTest()
{
    const double sampleRates[] = { 44100.0, 48000.0, 96000.0 };
    const int hostBlocks[] = { 32, 64, 96, 128, 256, 512, 1024, 2048 };

    bool allPassed = true;

    for (double sampleRate : sampleRates)
    {
        {
            namberry::DigitalCapo capo;
            juce::dsp::ProcessSpec spec;
            spec.sampleRate = sampleRate;
            spec.maximumBlockSize = 2048;
            spec.numChannels = 2;
            capo.prepare (spec);
            capo.setSemitones (7.0f);
            capo.setMix (1.0f);
            capo.setBypass (false);

            juce::AudioBuffer<float> buffer (2, 2048);
            juce::MidiBuffer midi;
            std::vector<float> captured;
            captured.reserve (static_cast<size_t> (sampleRate * 3.0));
            double phase = 0.0;
            int total = 0;
            int blockIndex = 0;

            while (total < static_cast<int> (sampleRate * 3.0))
            {
                const int numSamples = hostBlocks[blockIndex++ % 8];
                const int chunk = std::min (numSamples, buffer.getNumSamples());

                for (int i = 0; i < chunk; ++i)
                {
                    const float value = 0.2f * static_cast<float> (
                        std::sin (2.0 * juce::MathConstants<double>::pi * 82.41
                                  * (total + i) / sampleRate));
                    buffer.setSample (0, i, value);
                    buffer.setSample (1, i, value);
                    phase += 1.0;
                }

                if (chunk < buffer.getNumSamples())
                    buffer.clear (0, chunk, buffer.getNumSamples() - chunk);

                juce::AudioBuffer<float> slice (2, chunk);
                for (int ch = 0; ch < 2; ++ch)
                    slice.copyFrom (ch, 0, buffer, ch, 0, chunk);

                capo.processBlock (slice, midi);

                for (int i = 0; i < chunk; ++i)
                {
                    const float value = slice.getSample (0, i);
                    captured.push_back (value);
                    allPassed = allPassed && std::isfinite (value);
                }

                total += chunk;
            }

            const int skip = juce::jmax (capo.getLatencySamples(),
                                         static_cast<int> (sampleRate * 0.5));
            std::vector<float> analysis (captured.begin() + std::min<size_t> (
                static_cast<size_t> (skip), captured.size()), captured.end());

            const float measured = estimateZeroCrossingFrequency (analysis, sampleRate);
            const double expected = 82.41 * std::pow (2.0, 7.0 / 12.0);
            const float cents = measured > 0.0f
                ? 1200.0f * std::log2 (measured / static_cast<float> (expected))
                : 9999.0f;

            double outputEnergy = 0.0;
            for (float value : analysis)
                outputEnergy += static_cast<double> (value) * value;

            const double energyRatio = std::sqrt (outputEnergy / analysis.size()) / 0.1414;
            const bool passed = std::abs (cents) < 10.0f && energyRatio > 0.5;
            allPassed = allPassed && passed;

            std::cout << "pitch robust sr=" << sampleRate
                      << " latency=" << capo.getLatencySamples()
                      << " freq=" << measured
                      << " cents=" << cents
                      << " energy=" << energyRatio
                      << " " << (passed ? "PASS" : "FAIL") << "\n";
        }
    }

    std::cout << (allPassed ? "PASS" : "FAIL") << "\n";
    return allPassed ? 0 : 2;
}

int runPitchRealTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    struct Fixture
    {
        const char* name;
        std::array<double, 3> strings;
    };

    // Guitar-like material: stretched (inharmonic) partials, higher partials
    // decaying faster, and a repeated pick attack. Steady sines hide exactly the
    // splice artifacts these fixtures are meant to expose.
    const Fixture fixtures[] = {
        { "low E string",   { 82.41, 0.0, 0.0 } },
        { "8-string low E", { 41.20, 0.0, 0.0 } },
        { "drop A string",  { 55.00, 0.0, 0.0 } },
        { "low fifth dyad", { 55.00, 82.41, 0.0 } },
        { "low power chord", { 55.00, 82.41, 110.00 } }
    };

    // A single transposition is dominated by a handful of splice decisions, so
    // every fixture is scored across the whole range and averaged. That keeps a
    // lucky or unlucky splice from deciding a result.
    const int semitones[] = { -12, -7, -5, -2, 2, 5, 7, 12 };

    constexpr int kPartials = 6;
    constexpr double kInharmonicity = 0.0003;
    constexpr double kPluckSeconds = 0.35;

    bool allPassed = true;

    for (const auto& fixture : fixtures)
    {
        double logSum = 0.0;
        double worst = 1.0e9;
        int runs = 0;

        for (int semis : semitones)
        {
            namberry::DigitalCapo capo;
            juce::dsp::ProcessSpec spec;
            spec.sampleRate = sampleRate;
            spec.maximumBlockSize = blockSize;
            spec.numChannels = 2;
            capo.prepare (spec);
            capo.setSemitones (static_cast<float> (semis));
            capo.setMix (1.0f);
            capo.setBypass (false);

            const double ratio = std::pow (2.0, semis / 12.0);
            juce::AudioBuffer<float> buffer (2, blockSize);
            juce::MidiBuffer midi;
            std::vector<float> captured;
            captured.reserve (static_cast<size_t> (sampleRate * 1.5));

            const long long captureStart =
                static_cast<long long> (0.4 * sampleRate) + capo.getLatencySamples();
            const int totalBlocks = static_cast<int> (2.2 * sampleRate / blockSize);
            long long produced = 0;

            for (int block = 0; block < totalBlocks; ++block)
            {
                for (int i = 0; i < blockSize; ++i, ++produced)
                {
                    const double t = static_cast<double> (produced) / sampleRate;
                    const double sincePluck = std::fmod (t, kPluckSeconds);
                    double summed = 0.0;

                    for (size_t s = 0; s < fixture.strings.size(); ++s)
                    {
                        const double f0 = fixture.strings[s];

                        if (f0 <= 0.0)
                            continue;

                        for (int k = 1; k <= kPartials; ++k)
                        {
                            const double stretch = std::sqrt (1.0 + kInharmonicity * k * k);
                            const double fk = f0 * k * stretch;
                            const double amplitude = 1.0 / std::pow (static_cast<double> (k), 1.1);
                            const double decay = std::exp (-sincePluck * (2.0 + 0.9 * k));
                            summed += amplitude * decay
                                    * std::sin (2.0 * juce::MathConstants<double>::pi * fk * t
                                                + 0.7 * k + 1.3 * static_cast<double> (s));
                        }

                        // Short pick transient on top of the string partials.
                        summed += 0.35 * std::exp (-sincePluck / 0.004)
                                * std::sin (2.0 * juce::MathConstants<double>::pi * 1900.0 * t);
                    }

                    const float value = 0.03f * static_cast<float> (summed);
                    buffer.setSample (0, i, value);
                    buffer.setSample (1, i, value);
                }

                capo.processBlock (buffer, midi);

                if (produced >= captureStart && captured.size() < static_cast<size_t> (sampleRate * 1.5))
                    for (int i = 0; i < blockSize && captured.size() < static_cast<size_t> (sampleRate * 1.5); ++i)
                        captured.push_back (buffer.getSample (0, i));
            }

            // Collect every partial first: a shifted partial that lands on an
            // original one would make both probes measure the wrong thing, so
            // colliding partials are skipped rather than scored.
            std::vector<double> partials;

            for (size_t s = 0; s < fixture.strings.size(); ++s)
            {
                const double f0 = fixture.strings[s];

                if (f0 <= 0.0)
                    continue;

                for (int k = 1; k <= kPartials; ++k)
                    partials.push_back (f0 * k * std::sqrt (1.0 + kInharmonicity * k * k));
            }

            std::vector<double> shiftedPartials;

            for (double fk : partials)
                shiftedPartials.push_back (fk * ratio);

            auto nearOther = [] (double probe, const std::vector<double>& set, double self)
            {
                for (double other : set)
                {
                    if (std::abs (other - self) < 1.0e-6)
                        continue;

                    if (std::abs (probe / other - 1.0) < 0.03)
                        return true;
                }

                return false;
            };

            double totalShifted = 0.0;
            double totalOriginal = 0.0;
            int scored = 0;

            for (double fk : partials)
            {
                if (nearOther (fk * ratio, partials, fk) || nearOther (fk, shiftedPartials, fk * ratio))
                    continue;

                totalShifted += goertzelMagnitude (captured, fk * ratio, sampleRate);
                totalOriginal += goertzelMagnitude (captured, fk, sampleRate);
                ++scored;
            }

            if (scored == 0 || totalOriginal <= 0.0)
                continue;

            const double overall = totalShifted / totalOriginal;
            logSum += std::log (overall);
            worst = juce::jmin (worst, overall);
            ++runs;
        }

        if (runs == 0)
            continue;

        const double geometricMean = std::exp (logSum / runs);
        const bool passed = geometricMean > 3.0 && worst > 1.0;
        allPassed = allPassed && passed;

        std::cout << "pitch real " << fixture.name
                  << ": geometric mean=" << geometricMean
                  << " worst=" << worst
                  << " runs=" << runs
                  << " " << (passed ? "PASS" : "FAIL") << "\n";
    }

    std::cout << (allPassed ? "PASS" : "FAIL") << "\n";
    return allPassed ? 0 : 2;
}

int runPitchStateMigrationTest()
{
    // Build the state an old project would carry: fxVersion 23 plus the removed
    // Quality switch and Tone Match parameters.
    auto buildOldState = [] (float quality, float tone, float fret, float mix)
    {
        namberry::NAMBerryProcessor processor;
        auto state = processor.getValueTreeState().copyState();
        state.setProperty ("fxVersion", 23, nullptr);

        auto setParameter = [&state] (const juce::String& id, float value)
        {
            for (int i = 0; i < state.getNumChildren(); ++i)
            {
                if (state.getChild (i).getProperty ("id").toString() == id)
                {
                    state.getChild (i).setProperty ("value", value, nullptr);
                    return;
                }
            }

            juce::ValueTree parameter ("PARAM");
            parameter.setProperty ("id", id, nullptr);
            parameter.setProperty ("value", value, nullptr);
            state.appendChild (parameter, nullptr);
        };

        setParameter ("capoFret", fret);
        setParameter ("capoMix", mix);
        setParameter ("capoQuality", quality);
        setParameter ("capoTone", tone);
        return state;
    };

    auto apply = [] (namberry::NAMBerryProcessor& processor,
                     const juce::ValueTree& state)
    {
        std::unique_ptr<juce::XmlElement> xml (state.createXml());
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary (*xml, block);
        processor.setStateInformation (block.getData(), static_cast<int> (block.getSize()));
    };

    namberry::NAMBerryProcessor migrated;
    apply (migrated, buildOldState (1.0f, 35.0f, 7.0f, 80.0f));

    const auto state = migrated.getValueTreeState().copyState();

    auto hasParameter = [&state] (const juce::String& id)
    {
        for (int i = 0; i < state.getNumChildren(); ++i)
            if (state.getChild (i).getProperty ("id").toString() == id)
                return true;

        return false;
    };

    const bool removed = ! hasParameter ("capoQuality") && ! hasParameter ("capoTone");
    const bool layoutGone = migrated.getValueTreeState().getParameter ("capoQuality") == nullptr
                         && migrated.getValueTreeState().getParameter ("capoTone") == nullptr;

    const float fret = migrated.getValueTreeState().getRawParameterValue ("capoFret")->load();
    const float mix = migrated.getValueTreeState().getRawParameterValue ("capoMix")->load();
    const int version = static_cast<int> (state.getProperty ("fxVersion", 0));

    // A later save must not be able to resurrect the removed controls.
    juce::MemoryBlock saved;
    migrated.getStateInformation (saved);
    std::unique_ptr<juce::XmlElement> savedXml (juce::AudioProcessor::getXmlFromBinary (
        saved.getData(), static_cast<int> (saved.getSize())));
    const juce::String savedText = savedXml != nullptr ? savedXml->toString() : juce::String();
    const bool saveClean = ! savedText.contains ("capoQuality")
                        && ! savedText.contains ("capoTone");

    const bool passed = removed && layoutGone && saveClean
                     && std::abs (fret - 7.0f) < 1.0e-4f
                     && std::abs (mix - 80.0f) < 1.0e-4f
                     && version == 24;

    std::cout << "pitch migration removed=" << (removed ? "yes" : "no")
              << " layoutGone=" << (layoutGone ? "yes" : "no")
              << " saveClean=" << (saveClean ? "yes" : "no")
              << " fret=" << fret << " mix=" << mix
              << " v=" << version
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runDetectorTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    const double frequencies[] = { 82.41, 110.0, 146.83, 220.0, 329.63, 440.0 };

    bool allPassed = true;

    for (double expected : frequencies)
    {
        namberry::DropTuner tuner;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;
        tuner.prepare (spec);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        double phase = 0.0;

        for (int block = 0; block < 220; ++block)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const float s = 0.2f * (float) std::sin (phase);
                phase += 2.0 * juce::MathConstants<double>::pi * expected / sampleRate;
                buffer.setSample (0, i, s);
                buffer.setSample (1, i, s);
            }

            tuner.processBlock (buffer, midi);
        }

        const float detected = tuner.getDetectedFrequency();
        const float cents = detected > 0.0f
            ? 1200.0f * std::log2 (detected / (float) expected)
            : 9999.0f;

        const bool passed = std::abs (cents) < 25.0f;
        allPassed = allPassed && passed;

        std::cout << "detector " << expected << " Hz -> "
                  << detected << " Hz (" << cents << " cents), period "
                  << tuner.getDetectedPeriodSamples()
                  << ", confidence " << tuner.getDetectionConfidence()
                  << " " << (passed ? "PASS" : "FAIL") << "\n";
    }

    std::cout << (allPassed ? "PASS" : "FAIL") << "\n";
    return allPassed ? 0 : 2;
}

int runDetectedStageTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    const double frequencies[] = { 82.41, 110.0, 220.0 };
    const int semitones[] = { 7, -5, -12 };

    bool allPassed = true;

    for (int semis : semitones)
    {
        for (double inputFrequency : frequencies)
        {
            namberry::DropTuner tuner;
            namberry::DigitalCapo capo;
            juce::dsp::ProcessSpec spec;
            spec.sampleRate = sampleRate;
            spec.maximumBlockSize = blockSize;
            spec.numChannels = 2;
            tuner.prepare (spec);
            capo.prepare (spec);
            capo.setSemitones ((float) semis);
            capo.setMix (1.0f);
            capo.setBypass (false);

            juce::AudioBuffer<float> buffer (2, blockSize);
            juce::MidiBuffer midi;
            double phase = 0.0;
            std::vector<float> captured;
            captured.reserve (32768);

            const int skipSamples = capo.getLatencySamples() + 24000;

            for (int block = 0; block < 300; ++block)
            {
                for (int i = 0; i < blockSize; ++i)
                {
                    const float s = 0.2f * (float) std::sin (phase);
                    phase += 2.0 * juce::MathConstants<double>::pi
                           * inputFrequency / sampleRate;
                    buffer.setSample (0, i, s);
                    buffer.setSample (1, i, s);
                }

                tuner.processBlock (buffer, midi);
                capo.processBlock (buffer, midi);

                if (block * blockSize >= skipSamples)
                {
                    for (int i = 0; i < blockSize && captured.size() < 32768; ++i)
                        captured.push_back (buffer.getSample (0, i));
                }
            }

            const double expected = inputFrequency
                * std::pow (2.0, semis / 12.0);
            const float measured = estimateZeroCrossingFrequency (captured, sampleRate);
            const float cents = measured > 0.0f
                ? 1200.0f * std::log2 (measured / (float) expected)
                : 9999.0f;

            const float magExpected = goertzelMagnitude (captured, expected, sampleRate);
            const float magInput = goertzelMagnitude (captured, inputFrequency, sampleRate);

            const bool passed = std::abs (cents) < 50.0f
                             && magExpected > magInput;
            allPassed = allPassed && passed;

            std::cout << "Pitch " << semis << " st @ "
                      << inputFrequency << " Hz -> " << measured
                      << " Hz (" << cents << " cents)"
                      << ", magExp=" << magExpected
                      << " magIn=" << magInput << " "
                      << (passed ? "PASS" : "FAIL") << "\n";
        }
    }

    std::cout << (allPassed ? "PASS" : "FAIL") << "\n";
    return allPassed ? 0 : 2;
}

int runDryCenterTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    // Asymmetric stereo input: both the dry and shifted paths must end up dead
    // centre regardless of any L/R difference in the source.
    auto render = [] (float semitones, float mix)
    {
        namberry::DigitalCapo capo;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;
        capo.prepare (spec);
        capo.setSemitones (semitones);
        capo.setMix (mix);
        capo.setBypass (false);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        double phaseL = 0.0, phaseR = 0.0;
        float maxDiff = 0.0f;
        bool finite = true;

        for (int block = 0; block < 80; ++block)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                buffer.setSample (0, i, 0.2f * (float) std::sin (phaseL));
                buffer.setSample (1, i, 0.2f * (float) std::sin (phaseR));
                phaseL += 2.0 * juce::MathConstants<double>::pi * 220.0 / sampleRate;
                phaseR += 2.0 * juce::MathConstants<double>::pi * 330.0 / sampleRate;
            }

            capo.processBlock (buffer, midi);

            if (block > 10)
            {
                for (int i = 0; i < blockSize; ++i)
                {
                    const float left = buffer.getSample (0, i);
                    const float right = buffer.getSample (1, i);
                    finite = finite && std::isfinite (left) && std::isfinite (right);
                    maxDiff = juce::jmax (maxDiff, std::abs (left - right));
                }
            }
        }

        return std::pair<float, bool> { maxDiff, finite };
    };

    const auto dry = render (0.0f, 0.0f);
    const auto wet = render (7.0f, 1.0f);
    const auto blended = render (7.0f, 0.5f);
    const bool passed = dry.first < 1.0e-6f && dry.second
                     && wet.first < 1.0e-6f && wet.second
                     && blended.first < 1.0e-6f && blended.second;

    std::cout << "centre max L/R difference: dry=" << dry.first
              << " wet=" << wet.first << " blend=" << blended.first
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runReferenceTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    constexpr double inputFrequency = 432.0;

    auto detect = [] (float reference)
    {
        namberry::DropTuner tuner;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;
        tuner.prepare (spec);
        tuner.setReferenceFrequency (reference);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        double phase = 0.0;

        for (int block = 0; block < 220; ++block)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const float s = 0.2f * static_cast<float> (std::sin (phase));
                phase += 2.0 * juce::MathConstants<double>::pi * inputFrequency / sampleRate;
                buffer.setSample (0, i, s);
                buffer.setSample (1, i, s);
            }

            tuner.processBlock (buffer, midi);
        }

        return std::make_tuple (tuner.getDetectedNote(),
                                tuner.getCentsDeviation(),
                                tuner.getReferenceFrequency());
    };

    const auto at432 = detect (432.0f);
    const auto at440 = detect (440.0f);

    const bool pass432 = std::abs (std::get<1> (at432)) < 2.0f;
    const bool pass440 = std::abs (std::get<1> (at440) + 31.8f) < 2.0f;
    const bool noteOk = std::get<0> (at432) == "A4" && std::get<0> (at440) == "A4";
    const bool passed = pass432 && pass440 && noteOk;

    std::cout << "ref 432: note=" << std::get<0> (at432)
              << " cents=" << std::get<1> (at432)
              << " | ref 440: note=" << std::get<0> (at440)
              << " cents=" << std::get<1> (at440)
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runReverbDryTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 4096;

    namberry::PostEffects fx;
    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sampleRate;
    spec.maximumBlockSize = blockSize;
    spec.numChannels = 2;
    fx.prepare (spec);

    fx.setBypass (false);
    fx.setChorusBypass (true);
    fx.setFlangerBypass (true);

    fx.setDelayBypass (true);
    fx.setReverbBypass (false);

    auto directAtMix = [&] (float mix)
    {
        fx.setReverbMix (mix);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;

        for (int settle = 0; settle < 3; ++settle)
        {
            buffer.clear();
            fx.processBlock (buffer, midi);
        }

        buffer.clear();
        buffer.setSample (0, 0, 0.5f);
        buffer.setSample (1, 0, 0.5f);
        fx.processBlock (buffer, midi);
        return buffer.getSample (0, 0);
    };

    const float dryAtZero = directAtMix (0.0f);
    const float dryAtTwenty = directAtMix (0.2f);

    const bool dryUnity = std::abs (dryAtZero - 0.5f) < 1.0e-4f;
    const bool dryNotBoosted = dryAtTwenty <= 0.5f * 1.01f && dryAtTwenty > 0.25f;
    const bool passed = dryUnity && dryNotBoosted;

    std::cout << "reverb dry0=" << dryAtZero
              << " dry20=" << dryAtTwenty
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runReverbToneTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    auto render = [&] (float tone, float mix)
    {
        namberry::PostEffects fx;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;

        fx.prepare (spec);
        fx.setBypass (false);
        fx.setChorusBypass (true);
        fx.setFlangerBypass (true);
        fx.setDelayBypass (true);
        fx.setReverbBypass (false);
        fx.setReverbMix (mix);
        fx.setReverbDecay (0.7f);
        fx.setReverbWidth (0.7f);
        fx.setReverbTone (tone);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        double index = 0.0;
        double sumSquares = 0.0;
        int count = 0;

        for (int block = 0; block < 40; ++block)
        {
            for (int i = 0; i < blockSize; ++i, ++index)
            {
                const float input = 0.2f * static_cast<float> (
                    std::sin (2.0 * juce::MathConstants<double>::pi * 6000.0
                              * index / sampleRate));
                buffer.setSample (0, i, input);
                buffer.setSample (1, i, input);
            }

            fx.processBlock (buffer, midi);

            if (block >= 20)
            {
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < blockSize; ++i)
                    {
                        const float x = buffer.getSample (ch, i);
                        sumSquares += static_cast<double> (x) * x;
                        ++count;
                    }
            }
        }

        return static_cast<float> (std::sqrt (sumSquares / juce::jmax (1, count)));
    };

    const float dark = render (-100.0f, 1.0f);
    const float neutral = render (0.0f, 1.0f);
    const float bright = render (100.0f, 1.0f);

    // At 0 % Mix the dry 6 kHz tone must pass untouched, whatever the Tone.
    const float dry = render (-100.0f, 0.0f);
    const float expectedDryRms = 0.2f / std::sqrt (2.0f);

    const bool finite = std::isfinite (dark) && std::isfinite (neutral)
                     && std::isfinite (bright) && std::isfinite (dry);
    const bool darkOk = dark < neutral * 0.5f;
    const bool brightOk = bright > dark * 1.5f;
    const bool dryOk = std::abs (dry - expectedDryRms) < 0.01f;
    const bool passed = finite && darkOk && brightOk && dryOk;

    std::cout << "reverb tone dark=" << dark
              << " neutral=" << neutral
              << " bright=" << bright
              << " dry=" << dry
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runReverbShimmerTest()
{
    constexpr int blockSize = 257;
    constexpr int warmupBlocks = 40;
    constexpr int captureBlocks = 30;
    constexpr float inputFrequency = 125.0f;
    constexpr float octaveFrequency = inputFrequency * 2.0f;

    auto render = [&] (double sampleRate, bool shimmer, float mix)
    {
        namberry::PostEffects fx;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;
        fx.prepare (spec);
        fx.setBypass (false);
        fx.setReverbBypass (false);
        fx.setReverbMix (mix);
        fx.setReverbDecay (0.75f);
        fx.setReverbWidth (0.7f);
        fx.setReverbShimmer (shimmer);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        std::vector<float> captured;
        captured.reserve (captureBlocks * blockSize);
        int sampleIndex = 0;
        bool finite = true;
        float dryError = 0.0f;

        for (int block = 0; block < warmupBlocks + captureBlocks; ++block)
        {
            for (int i = 0; i < blockSize; ++i, ++sampleIndex)
            {
                const float input = 0.2f * static_cast<float> (
                    std::sin (2.0 * juce::MathConstants<double>::pi * inputFrequency
                              * sampleIndex / sampleRate));
                buffer.setSample (0, i, input);
                buffer.setSample (1, i, input);
            }

            fx.processBlock (buffer, midi);

            for (int i = 0; i < blockSize; ++i)
            {
                const float left = buffer.getSample (0, i);
                const float right = buffer.getSample (1, i);
                finite = finite && std::isfinite (left) && std::isfinite (right)
                       && std::abs (left) < 4.0f && std::abs (right) < 4.0f;

                if (mix < 0.0001f)
                {
                    const float expected = 0.2f * static_cast<float> (
                        std::sin (2.0 * juce::MathConstants<double>::pi * inputFrequency
                                  * (sampleIndex - blockSize + i) / sampleRate));
                    dryError = juce::jmax (dryError,
                                           juce::jmax (std::abs (left - expected),
                                                       std::abs (right - expected)));
                }

                if (block >= warmupBlocks)
                    captured.push_back (left);
            }
        }

        auto rmsAt = [&] (float frequency)
        {
            double real = 0.0;
            double imaginary = 0.0;
            const int count = static_cast<int> (captured.size());

            for (int i = 0; i < count; ++i)
            {
                const double window = 0.5 - 0.5 * std::cos (
                    2.0 * juce::MathConstants<double>::pi * i / (count - 1));
                const double phase = 2.0 * juce::MathConstants<double>::pi
                                   * frequency * i / sampleRate;
                const double sample = captured[static_cast<size_t> (i)] * window;
                real += sample * std::cos (phase);
                imaginary -= sample * std::sin (phase);
            }

            const double windowSum = count * 0.5;
            return static_cast<float> (std::sqrt (real * real + imaginary * imaginary)
                                       / windowSum / std::sqrt (2.0));
        };

        return std::array<float, 3> { rmsAt (octaveFrequency), dryError,
                                      finite ? 1.0f : 0.0f };
    };

    bool octavePresent = true;
    bool finite = true;

    for (const double sampleRate : { 44100.0, 48000.0, 96000.0 })
    {
        const auto normal = render (sampleRate, false, 1.0f);
        const auto shimmer = render (sampleRate, true, 1.0f);
        octavePresent = octavePresent
                     && shimmer[0] > normal[0] * 1.5f + 1.0e-4f;
        finite = finite && normal[2] > 0.5f && shimmer[2] > 0.5f;
        std::cout << "reverb shimmer " << sampleRate << " Hz 2x="
                  << normal[0] << " -> " << shimmer[0] << "\n";
    }

    const auto dryShimmer = render (48000.0, true, 0.0f);
    const bool dryUntouched = dryShimmer[1] < 1.0e-6f;
    finite = finite && dryShimmer[2] > 0.5f;
    const bool passed = octavePresent && dryUntouched && finite;

    std::cout << "reverb shimmer dryError=" << dryShimmer[1]
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runReverbIrTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    const auto leftFile = writeTestReverbIr (sampleRate, 16,
                                             "namberry-reverb-ir-test-l.wav");
    const auto rightFile = writeTestReverbIr (sampleRate, 32,
                                              "namberry-reverb-ir-test-r.wav");

    if (! leftFile.existsAsFile() || ! rightFile.existsAsFile())
    {
        std::cout << "reverb IR test FAIL: could not create test IRs\n";
        return 2;
    }

    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sampleRate;
    spec.maximumBlockSize = blockSize;
    spec.numChannels = 2;

    // Returns sample 0 (dry impulse) and the two known IR tap positions.
    auto render = [&] (bool loadLeft, bool loadRight, bool bypass,
                       float mixLeft, float mixRight, float levelDb = 0.0f)
    {
        namberry::ReverbIrLoader loader;
        loader.prepare (spec);

        if (loadLeft)
            loader.loadIr (0, leftFile);
        if (loadRight)
            loader.loadIr (1, rightFile);

        // Convolution IR swaps are queued; preparing again flushes them.
        if (loadLeft || loadRight)
            loader.prepare (spec);

        loader.setBypass (bypass);
        loader.setMix (0, mixLeft);
        loader.setMix (1, mixRight);
        loader.setLevelDb (levelDb);
        loader.reset();

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        buffer.clear();
        buffer.setSample (0, 0, 0.5f);
        buffer.setSample (1, 0, 0.5f);
        loader.processBlock (buffer, midi);

        return std::array<float, 3> { buffer.getSample (0, 0),
                                      buffer.getSample (0, 16),
                                      buffer.getSample (0, 32) };
    };

    const auto noIr = render (false, false, false, 1.0f, 1.0f);
    const auto bypassed = render (true, true, true, 1.0f, 1.0f);
    const auto dryOnly = render (true, true, false, 0.0f, 0.0f);
    const auto leftOnly = render (true, false, false, 1.0f, 1.0f);
    const auto rightOnly = render (false, true, false, 1.0f, 1.0f);
    const auto leftFullOnly = render (true, false, false, 1.0f, 0.0f);
    const auto both = render (true, true, false, 1.0f, 1.0f);
    const auto halfLeft = render (true, false, false, 0.5f, 0.0f);
    const auto boosted = render (true, false, false, 1.0f, 1.0f, 6.0f);
    const auto cut = render (true, false, false, 1.0f, 1.0f, -6.0f);

    auto isPassthrough = [] (const std::array<float, 3>& s)
    {
        return std::abs (s[0] - 0.5f) < 1.0e-6f
            && std::abs (s[1]) < 1.0e-6f
            && std::abs (s[2]) < 1.0e-6f;
    };

    const bool dryPassthrough = isPassthrough (noIr)
                             && isPassthrough (bypassed)
                             && isPassthrough (dryOnly);

    const bool fullWet = std::abs (leftOnly[0]) < 1.0e-4f
                      && std::abs (rightOnly[0]) < 1.0e-4f
                      && std::abs (leftFullOnly[0]) < 1.0e-4f
                      && std::abs (leftFullOnly[1]) > 0.01f
                      && std::abs (both[0]) < 1.0e-4f;

    const bool parallelMix = fullWet
                          && std::abs (leftOnly[1]) > 0.01f
                          && std::abs (rightOnly[2]) > 0.01f
                          && std::abs (leftOnly[2]) < 1.0e-4f
                          && std::abs (rightOnly[1]) < 1.0e-4f
                          && std::abs (both[1] - leftOnly[1]) < 1.0e-4f
                          && std::abs (both[2] - rightOnly[2]) < 1.0e-4f
                          && std::abs (halfLeft[1] - 0.5f * leftOnly[1]) < 1.0e-3f;

    // The pedal Master is a local wet boost/cut, not the global output level.
    const bool levelBoostCut = std::abs (boosted[0]) < 1.0e-4f
                            && std::abs (cut[0]) < 1.0e-4f
                            && std::abs (boosted[1] - 2.0f * leftOnly[1]) < 1.0e-3f
                            && std::abs (cut[1] - 0.5f * leftOnly[1]) < 1.0e-3f;

    // A block larger than the prepared maximum must be processed in chunks
    // without resizing scratch buffers on the audio thread.
    namberry::ReverbIrLoader chunkedLoader;
    chunkedLoader.prepare (spec);
    chunkedLoader.loadIr (0, leftFile);
    chunkedLoader.loadIr (1, rightFile);
    chunkedLoader.prepare (spec);
    chunkedLoader.setBypass (false);
    chunkedLoader.setMix (0, 1.0f);
    chunkedLoader.setMix (1, 1.0f);
    chunkedLoader.reset();

    juce::AudioBuffer<float> chunkedBuffer (2, blockSize * 2);
    juce::MidiBuffer chunkedMidi;
    chunkedBuffer.clear();
    chunkedBuffer.setSample (0, 0, 0.5f);
    chunkedBuffer.setSample (1, 0, 0.5f);
    chunkedLoader.processBlock (chunkedBuffer, chunkedMidi);

    bool chunkedFinite = true;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < chunkedBuffer.getNumSamples(); ++i)
            chunkedFinite = chunkedFinite
                         && std::isfinite (chunkedBuffer.getSample (ch, i));

    const bool chunkedOk = chunkedFinite
                        && std::abs (chunkedBuffer.getSample (0, 0)) < 1.0e-4f
                        && std::abs (chunkedBuffer.getSample (0, 16)
                                     - both[1]) < 1.0e-4f
                        && std::abs (chunkedBuffer.getSample (0, 32)
                                     - both[2]) < 1.0e-4f;

    namberry::ReverbIrLoader metadata;
    metadata.prepare (spec);
    const bool loaded = metadata.loadIr (0, leftFile)
                     && metadata.loadIr (1, rightFile)
                     && metadata.isLoaded (0)
                     && metadata.isLoaded (1)
                     && metadata.getLoadedFile (0) == leftFile
                     && metadata.getLoadedFile (1) == rightFile
                     && metadata.getLoadedFileName (0) == leftFile.getFileName()
                     && metadata.getLoadedFileName (1) == rightFile.getFileName();

    // Cutoff trims the IR waveform itself. A short cutoff must remove a tap
    // that a long cutoff preserves, with no clicks introduced into the dry path.
    const auto longFile = writeTestReverbIr (sampleRate, 4800,
                                             "namberry-reverb-ir-test-long.wav");
    auto renderCutoff = [&] (float seconds)
    {
        namberry::ReverbIrLoader loader;
        loader.prepare (spec);
        loader.loadIr (0, longFile);
        loader.prepare (spec);
        loader.setBypass (false);
        loader.setMix (0, 1.0f);
        loader.reset();
        loader.setCutoff (0, seconds);
        loader.applyPendingCutoffChanges();

        // Flush the queued IR swap after the reload.
        loader.prepare (spec);
        loader.reset();

        juce::AudioBuffer<float> buffer (2, 8192);
        juce::MidiBuffer midi;
        buffer.clear();
        buffer.setSample (0, 0, 0.5f);
        buffer.setSample (1, 0, 0.5f);
        loader.processBlock (buffer, midi);

        float peak = 0.0f;
        int peakIndex = 0;

        for (int i = 1; i < buffer.getNumSamples(); ++i)
        {
            const float magnitude = std::abs (buffer.getSample (0, i));

            if (magnitude > peak)
            {
                peak = magnitude;
                peakIndex = i;
            }
        }

        return std::array<float, 4> { buffer.getSample (0, 0),
                                      buffer.getSample (0, 4800),
                                      peak,
                                      static_cast<float> (peakIndex) };
    };

    const auto cutoffLong = renderCutoff (3.0f);
    const auto cutoffShort = renderCutoff (0.02f);
    const bool cutoffWorks = longFile.existsAsFile()
                          && std::abs (cutoffLong[0]) < 1.0e-4f
                          && std::abs (cutoffLong[1]) > 0.01f
                          && std::abs (cutoffShort[0]) < 1.0e-4f
                          && std::abs (cutoffShort[1]) < 1.0e-4f;

    const bool passed = dryPassthrough && parallelMix && levelBoostCut
                     && chunkedOk && loaded && cutoffWorks;

    std::cout << "reverb IR passthrough=" << dryPassthrough
              << " parallel=" << parallelMix
              << " L=" << leftOnly[1]
              << " R=" << rightOnly[2]
              << " both=" << both[1] << "/" << both[2]
              << " chunked=" << chunkedOk
              << " fullWet=" << fullWet
              << " level=" << levelBoostCut
              << " cutoff=" << cutoffWorks
              << " peak=" << cutoffLong[2] << "@" << static_cast<int> (cutoffLong[3])
              << " shortPeak=" << cutoffShort[2] << "@" << static_cast<int> (cutoffShort[3])
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runDelayFeedbackTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 4096;
    constexpr int delaySamples = 2400; // 50 ms

    auto echoEnergies = [&] (float feedback)
    {
        namberry::PostEffects fx;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;
        fx.prepare (spec);
        fx.setBypass (false);
        fx.setChorusBypass (true);
        fx.setFlangerBypass (true);

            fx.setReverbBypass (true);
        fx.setDelayBypass (false);
        fx.setDelayMix (1.0f);
        fx.setDelayTimeMs (50.0f);
        fx.setDelayFeedback (feedback);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);
        buffer.setSample (1, 0, 1.0f);
        fx.processBlock (buffer, midi);

        float first = 0.0f;
        for (int i = delaySamples - 3; i < delaySamples + 4; ++i)
            first += std::abs (buffer.getSample (0, i));

        buffer.clear();
        fx.processBlock (buffer, midi);

        float second = 0.0f;
        for (int i = 0; i < blockSize; ++i)
            second += std::abs (buffer.getSample (0, i));

        return std::pair<float, float> { first, second };
    };

    const auto zero = echoEnergies (0.0f);
    const auto max = echoEnergies (10.0f);

    const bool oneRepeat = zero.first > 0.5f && zero.second < 1.0e-5f;
    const bool longTail = max.first > 0.5f && max.second > 0.5f;
    const bool passed = oneRepeat && longTail;

    std::cout << "delay feedback 0: first=" << zero.first << " second=" << zero.second
              << " | 10: first=" << max.first << " second=" << max.second
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runDelayCharacterTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    constexpr int totalSamples = 24576;
    constexpr int delaySamples = 2400; // 50 ms

    auto render = [&] (float sineHz, float tone, float fuzz)
    {
        namberry::PostEffects fx;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;
        fx.prepare (spec);
        fx.setBypass (false);
        fx.setChorusBypass (true);
        fx.setFlangerBypass (true);

        fx.setReverbBypass (true);
        fx.setDelayBypass (false);
        fx.setDelayMix (1.0f);
        fx.setDelayTimeMs (50.0f);
        fx.setDelayFeedback (0.0f);
        fx.setDelayPingPong (false);
        fx.setDelayTone (tone);
        fx.setDelayFuzz (fuzz);

        std::vector<float> out ((size_t) totalSamples, 0.0f);
        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;

        for (int offset = 0; offset < totalSamples; offset += blockSize)
        {
            buffer.clear();

            for (int i = 0; i < blockSize; ++i)
            {
                const int n = offset + i;
                float sample = 0.0f;

                if (sineHz > 0.0f)
                    sample = 0.3f * (float) std::sin (
                        2.0 * juce::MathConstants<double>::pi * (double) sineHz
                        * (double) n / sampleRate);
                else if (n == 0)
                    sample = 1.0f;

                buffer.setSample (0, i, sample);
                buffer.setSample (1, i, sample);
            }

            fx.processBlock (buffer, midi);

            for (int i = 0; i < blockSize; ++i)
                out[(size_t) (offset + i)] = buffer.getSample (0, i);
        }

        return out;
    };

    // Tone: a 4 kHz repeat through the dark setting is heavily low-passed,
    // while the bright setting keeps it. Use a single echo.
    const auto dark = render (4000.0f, -100.0f, 0.0f);
    const auto bright = render (4000.0f, 100.0f, 0.0f);

    auto windowRms = [] (const std::vector<float>& samples)
    {
        double sum = 0.0;
        int count = 0;

        for (size_t i = delaySamples;
             i < delaySamples + (size_t) totalSamples / 2; ++i)
        {
            sum += (double) samples[i] * samples[i];
            ++count;
        }

        return std::sqrt (sum / juce::jmax (1, count));
    };

    const double darkRms = windowRms (dark);
    const double brightRms = windowRms (bright);
    const bool toneOk = darkRms < brightRms * 0.4 && brightRms > 1.0e-4;

    // Fuzz: saturation adds a 3rd harmonic to a 220 Hz repeat.
    const auto clean = render (220.0f, 0.0f, 0.0f);
    const auto fuzzy = render (220.0f, 0.0f, 100.0f);

    std::vector<float> cleanWindow (clean.begin() + delaySamples,
                                    clean.begin() + delaySamples + 12000);
    std::vector<float> fuzzyWindow (fuzzy.begin() + delaySamples,
                                    fuzzy.begin() + delaySamples + 12000);

    auto distortion = [] (const std::vector<float>& samples)
    {
        const auto fundamental = goertzelMagnitude (samples, 220.0, sampleRate);
        const auto third = goertzelMagnitude (samples, 660.0, sampleRate);
        return fundamental > 0.0f ? third / fundamental : 0.0f;
    };

    const double cleanDistortion = distortion (cleanWindow);
    const double fuzzyDistortion = distortion (fuzzyWindow);

    bool finite = true;
    float peak = 0.0f;

    for (float value : fuzzy)
    {
        finite = finite && std::isfinite (value);
        peak = juce::jmax (peak, std::abs (value));
    }

    const bool fuzzOk = finite && peak < 2.0f
                     && fuzzyDistortion > cleanDistortion * 4.0
                     && fuzzyDistortion > 0.01;

    const bool passed = toneOk && fuzzOk;

    std::cout << "delay character darkRms=" << darkRms
              << " brightRms=" << brightRms
              << " clean3rd=" << cleanDistortion
              << " fuzzy3rd=" << fuzzyDistortion
              << " peak=" << peak
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runDelayPingPongTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 16384;
    constexpr int delaySamples = 2400;

    struct EchoPair
    {
        float left = 0.0f;
        float right = 0.0f;
    };

    auto capture = [&] (bool pingPong)
    {
        namberry::PostEffects fx;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;
        fx.prepare (spec);
        fx.setBypass (false);
        fx.setChorusBypass (true);
        fx.setFlangerBypass (true);

        fx.setReverbBypass (true);
        fx.setDelayBypass (false);
        fx.setDelayMix (1.0f);
        fx.setDelayTimeMs (50.0f);
        fx.setDelayFeedback (5.0f);
        fx.setDelayPingPong (pingPong);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);
        buffer.setSample (1, 0, 1.0f);
        fx.processBlock (buffer, midi);

        auto echo = [&] (int multiple)
        {
            const int centre = multiple * delaySamples;
            EchoPair pair;

            for (int i = centre - 3; i <= centre + 3; ++i)
            {
                pair.left += std::abs (buffer.getSample (0, i));
                pair.right += std::abs (buffer.getSample (1, i));
            }

            return pair;
        };

        return std::array<EchoPair, 3> { echo (1), echo (2), echo (3) };
    };

    const auto pp = capture (true);
    const auto mono = capture (false);

    const bool ppAlternates = pp[0].left > 0.4f && pp[0].right < 0.01f * pp[0].left
                           && pp[1].right > 0.4f && pp[1].left < 0.01f * pp[1].right;
    const bool ppFeedback = pp[2].left > 0.1f && pp[2].left < 0.8f * pp[0].left;
    const bool monoCentred = mono[0].left > 0.4f && mono[0].right > 0.4f
                          && std::abs (mono[0].left - mono[0].right) < 0.02f * mono[0].left
                          && mono[1].left > 0.1f && mono[1].right > 0.1f
                          && std::abs (mono[1].left - mono[1].right) < 0.02f * mono[1].left;
    const bool passed = ppAlternates && ppFeedback && monoCentred;

    std::cout << "delay ping-pong first=" << pp[0].left << "/" << pp[0].right
              << " second=" << pp[1].right << "/" << pp[1].left
              << " third=" << pp[2].left
              << " mono=" << mono[0].left << "/" << mono[0].right
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runDelayResetTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 4096;

    namberry::PostEffects fx;
    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sampleRate;
    spec.maximumBlockSize = blockSize;
    spec.numChannels = 2;
    fx.prepare (spec);
    fx.setBypass (false);
    fx.setDelayBypass (false);
    fx.setDelayMix (1.0f);
    fx.setDelayTimeMs (50.0f);
    fx.setDelayFeedback (8.0f);

    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::MidiBuffer midi;
    buffer.clear();
    buffer.setSample (0, 0, 1.0f);
    buffer.setSample (1, 0, 1.0f);
    fx.processBlock (buffer, midi);

    float echoEnergy = 0.0f;
    for (int i = 2400; i < blockSize; ++i)
        echoEnergy += std::abs (buffer.getSample (0, i));

    // Switch the delay off: this must discard the existing feedback tail.
    fx.setDelayBypass (true);

    buffer.clear();
    fx.processBlock (buffer, midi);

    // Re-enable with silence: no old echo may reappear.
    fx.setDelayBypass (false);
    buffer.clear();
    fx.processBlock (buffer, midi);

    float remaining = 0.0f;
    for (int i = 0; i < blockSize; ++i)
        remaining += std::abs (buffer.getSample (0, i));

    const bool passed = echoEnergy > 1.0e-5f && remaining < 1.0e-7f;

    std::cout << "delay echo energy=" << echoEnergy
              << " after bypass=" << remaining
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

struct RoomRender
{
    std::vector<float> left;
    std::vector<float> right;
};

RoomRender renderRoom (namberry::RoomSim& room,
                       float amount,
                       const std::vector<float>& inputLeft,
                       const std::vector<float>& inputRight,
                       int blockSize = 0)
{
    const int numSamples = static_cast<int> (
        juce::jmin (inputLeft.size(), inputRight.size()));

    room.setAmount (amount);
    room.reset();

    RoomRender result;
    result.left.resize (static_cast<size_t> (numSamples));
    result.right.resize (static_cast<size_t> (numSamples));

    const int chunk = (blockSize > 0 && blockSize < numSamples)
        ? blockSize : juce::jmax (1, numSamples);

    for (int offset = 0; offset < numSamples; offset += chunk)
    {
        const int count = juce::jmin (chunk, numSamples - offset);
        juce::AudioBuffer<float> buffer (2, count);
        buffer.copyFrom (0, 0, inputLeft.data() + offset, count);
        buffer.copyFrom (1, 0, inputRight.data() + offset, count);

        room.processBlock (buffer);

        for (int i = 0; i < count; ++i)
        {
            result.left[static_cast<size_t> (offset + i)] = buffer.getSample (0, i);
            result.right[static_cast<size_t> (offset + i)] = buffer.getSample (1, i);
        }
    }

    return result;
}

double windowEnergy (const std::vector<float>& samples,
                     double sampleRate,
                     double startSeconds,
                     double endSeconds)
{
    const int start = juce::jlimit (0, static_cast<int> (samples.size()),
                                    static_cast<int> (std::round (startSeconds * sampleRate)));
    const int end = juce::jlimit (start, static_cast<int> (samples.size()),
                                  static_cast<int> (std::round (endSeconds * sampleRate)));

    double sum = 0.0;
    for (int i = start; i < end; ++i)
        sum += static_cast<double> (samples[static_cast<size_t> (i)])
             * static_cast<double> (samples[static_cast<size_t> (i)]);

    return sum;
}

float windowRms (const std::vector<float>& samples,
                 double sampleRate,
                 double startSeconds,
                 double endSeconds)
{
    const int start = juce::jlimit (0, static_cast<int> (samples.size()),
                                    static_cast<int> (std::round (startSeconds * sampleRate)));
    const int end = juce::jlimit (start, static_cast<int> (samples.size()),
                                  static_cast<int> (std::round (endSeconds * sampleRate)));

    const int count = juce::jmax (1, end - start);
    return static_cast<float> (std::sqrt (
        windowEnergy (samples, sampleRate, startSeconds, endSeconds) / count));
}

void makeRoomNoise (std::vector<float>& left,
                    std::vector<float>& right,
                    float amplitude)
{
    juce::Random random (0x51a7);
    float stateLeft = 0.0f;
    float stateRight = 0.0f;

    for (size_t i = 0; i < left.size(); ++i)
    {
        stateLeft += 0.25f * ((random.nextFloat() * 2.0f - 1.0f) - stateLeft);
        stateRight += 0.25f * ((random.nextFloat() * 2.0f - 1.0f) - stateRight);

        left[i] = stateLeft * amplitude;
        right[i] = stateRight * amplitude;
    }
}

juce::File writeTestReverbIr (double sampleRate, int tapSample, const char* fileName)
{
    const juce::File file (juce::String ("/tmp/opencode/") + fileName);
    file.deleteFile();
    file.getParentDirectory().createDirectory();

    // Long enough for the Cutoff test, where the tap is several thousand
    // samples in. The impulse itself stays sparse for dry-level measurements.
    constexpr int length = 16384;
    juce::AudioBuffer<float> ir (2, length);
    ir.clear();

    // A single stereo impulse at a known tap. Keeping the IR free of tails
    // makes it possible to tell the two parallel slots apart by tap position.
    for (int ch = 0; ch < 2; ++ch)
        ir.setSample (ch, tapSample, ch == 0 ? 1.0f : 0.8f);

    // AudioFormatWriter takes ownership of the stream, so hand it a heap
    // allocation rather than a stack FileOutputStream.
    std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
    juce::WavAudioFormat wav;

    if (stream != nullptr && stream->openedOk())
    {
        if (auto writer = std::unique_ptr<juce::AudioFormatWriter> (
                wav.createWriterFor (stream.release(), sampleRate, 2, 32,
                                     juce::StringPairArray(), 0)))
        {
            writer->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples());
        }
    }

    return file;
}

double stereoCorrelation (const RoomRender& render,
                          double sampleRate,
                          double startSeconds,
                          double endSeconds)
{
    const int start = juce::jlimit (0, static_cast<int> (render.left.size()),
                                    static_cast<int> (std::round (startSeconds * sampleRate)));
    const int end = juce::jlimit (start, static_cast<int> (render.left.size()),
                                  static_cast<int> (std::round (endSeconds * sampleRate)));

    double sumLR = 0.0;
    double sumLL = 0.0;
    double sumRR = 0.0;

    for (int i = start; i < end; ++i)
    {
        const double left = render.left[static_cast<size_t> (i)];
        const double right = render.right[static_cast<size_t> (i)];
        sumLR += left * right;
        sumLL += left * left;
        sumRR += right * right;
    }

    const double denominator = std::sqrt (sumLL * sumRR);
    return denominator > 1.0e-20 ? sumLR / denominator : 1.0;
}

int runRoomTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int totalSamples = static_cast<int> (sampleRate * 2.0);

    namberry::RoomSim room;
    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sampleRate;
    spec.maximumBlockSize = 512;
    spec.numChannels = 2;
    room.prepare (spec);

    std::vector<float> noiseLeft (static_cast<size_t> (totalSamples));
    std::vector<float> noiseRight (static_cast<size_t> (totalSamples));
    makeRoomNoise (noiseLeft, noiseRight, 0.25f);

    std::vector<float> impulseLeft (static_cast<size_t> (totalSamples), 0.0f);
    std::vector<float> impulseRight (static_cast<size_t> (totalSamples), 0.0f);
    impulseLeft[0] = 1.0f;
    impulseRight[0] = 1.0f;

    bool passed = true;
    const auto check = [&passed] (bool condition, const char* name)
    {
        if (! condition)
        {
            std::cout << "room " << name << " FAIL\n";
            passed = false;
        }
    };

    const auto maxDiff = [] (const std::vector<float>& a,
                             const std::vector<float>& b,
                             int start,
                             int end)
    {
        double maximum = 0.0;
        for (int i = juce::jmax (0, start);
             i < juce::jmin (static_cast<int> (a.size()), end); ++i)
        {
            maximum = juce::jmax (maximum, std::abs (
                static_cast<double> (a[static_cast<size_t> (i)])
              - static_cast<double> (b[static_cast<size_t> (i)])));
        }
        return maximum;
    };

    const auto wetOnly = [] (const RoomRender& render,
                             const std::vector<float>& inputLeft,
                             const std::vector<float>& inputRight)
    {
        RoomRender wet;
        wet.left.resize (render.left.size());
        wet.right.resize (render.right.size());

        for (size_t i = 0; i < wet.left.size(); ++i)
        {
            wet.left[i] = render.left[i] - inputLeft[i];
            wet.right[i] = render.right[i] - inputRight[i];
        }

        return wet;
    };

    const auto wetRms = [&wetOnly, sampleRate] (const RoomRender& render,
                                    const std::vector<float>& input)
    {
        const auto wet = wetOnly (render, input, input);
        const float left = windowRms (wet.left, sampleRate, 0.20, 1.50);
        const float right = windowRms (wet.right, sampleRate, 0.20, 1.50);
        return std::sqrt (0.5f * (left * left + right * right));
    };

    const auto stereoWetRms = [&wetOnly, sampleRate] (const RoomRender& render,
                                                      const std::vector<float>& inputLeft,
                                                      const std::vector<float>& inputRight)
    {
        const auto wet = wetOnly (render, inputLeft, inputRight);
        const float left = windowRms (wet.left, sampleRate, 0.20, 1.50);
        const float right = windowRms (wet.right, sampleRate, 0.20, 1.50);
        return std::sqrt (0.5f * (left * left + right * right));
    };

    // Zero must be an exact passthrough with no state changes.
    const auto dry = renderRoom (room, 0.0f, noiseLeft, noiseRight);
    check (maxDiff (dry.left, noiseLeft, 0, totalSamples) < 1.0e-6
        && maxDiff (dry.right, noiseRight, 0, totalSamples) < 1.0e-6, "dry-passthrough");

    // The first reflection arrives after a short delay, then repeats quietly.
    const auto impulse = renderRoom (room, 1.0f, impulseLeft, impulseRight);
    const auto impulseWet = wetOnly (impulse, impulseLeft, impulseRight);
    const double preDelayEnergy = windowEnergy (impulseWet.left, sampleRate, 0.0, 0.020)
                                + windowEnergy (impulseWet.right, sampleRate, 0.0, 0.020);
    const double earlyEnergy = windowEnergy (impulseWet.left, sampleRate, 0.03, 0.12)
                             + windowEnergy (impulseWet.right, sampleRate, 0.03, 0.12);
    const double lateEnergy = windowEnergy (impulseWet.left, sampleRate, 0.20, 0.30)
                            + windowEnergy (impulseWet.right, sampleRate, 0.20, 0.30);
    check (preDelayEnergy < 1.0e-12, "short-delay");
    check (earlyEnergy > 1.0e-4, "early-reflection");
    check (lateEnergy > 0.0 && lateEnergy < earlyEnergy * 0.01, "low-feedback");


    // A mono-derived signal should gain some stereo width in the wet tail.
    const auto monoRoom = renderRoom (room, 1.0f, noiseLeft, noiseLeft);
    const auto monoWet = wetOnly (monoRoom, noiseLeft, noiseLeft);
    const double correlation = stereoCorrelation (monoWet, sampleRate, 0.10, 0.40);
    check (correlation < 0.95, "stereo-decorrelation");

    // The wet path is dark: low frequencies survive better than 9 kHz.
    std::vector<float> lowSine (static_cast<size_t> (totalSamples));
    std::vector<float> highSine (static_cast<size_t> (totalSamples));

    for (int i = 0; i < totalSamples; ++i)
    {
        const double phase = 2.0 * juce::MathConstants<double>::pi
                           * static_cast<double> (i) / sampleRate;
        lowSine[static_cast<size_t> (i)] = 0.2f * static_cast<float> (std::sin (phase * 250.0));
        highSine[static_cast<size_t> (i)] = 0.2f * static_cast<float> (std::sin (phase * 9000.0));
    }

    const float lowWet = wetRms (renderRoom (room, 1.0f, lowSine, lowSine), lowSine);
    const float highWet = wetRms (renderRoom (room, 1.0f, highSine, highSine), highSine);
    check (lowWet > highWet * 1.5f, "dark-wet");

    // The ambience stays subtle relative to the dry guitar.
    const auto loudRoom = renderRoom (room, 1.0f, noiseLeft, noiseRight);
    const float dryRms = windowRms (noiseLeft, sampleRate, 0.20, 1.50);
    const float addedRms = stereoWetRms (loudRoom, noiseLeft, noiseRight);
    check (addedRms > dryRms * 0.25f && addedRms < dryRms * 1.5f, "wet-level");

    // Odd block sizes must produce the same sample-by-sample result.
    const auto blocked = renderRoom (room, 1.0f, noiseLeft, noiseLeft, 137);
    check (maxDiff (blocked.left, monoRoom.left, 0, totalSamples) < 1.0e-5
        && maxDiff (blocked.right, monoRoom.right, 0, totalSamples) < 1.0e-5,
        "block-size");

    // Endpoint rates stay finite and bounded.
    bool otherRatesOk = true;
    for (const double rate : { 44100.0, 96000.0 })
    {
        namberry::RoomSim rateRoom;
        juce::dsp::ProcessSpec rateSpec;
        rateSpec.sampleRate = rate;
        rateSpec.maximumBlockSize = 97;
        rateSpec.numChannels = 2;
        rateRoom.prepare (rateSpec);

        const int count = static_cast<int> (rate);
        std::vector<float> source (static_cast<size_t> (count));
        std::vector<float> unusedRight (static_cast<size_t> (count));
        makeRoomNoise (source, unusedRight, 0.25f);

        const auto rendered = renderRoom (rateRoom, 1.0f, source, source, 97);
        bool finite = true;
        bool bounded = true;

        for (const float value : rendered.left)
        {
            finite = finite && std::isfinite (value);
            bounded = bounded && std::abs (value) < 4.0f;
        }

        for (const float value : rendered.right)
        {
            finite = finite && std::isfinite (value);
            bounded = bounded && std::abs (value) < 4.0f;
        }

        otherRatesOk = otherRatesOk && finite && bounded;
    }
    check (otherRatesOk, "sample-rates");

    // Turning the room back on clears any tail left over from before.
    namberry::RoomSim toggled;
    toggled.prepare (spec);
    toggled.setAmount (1.0f);
    toggled.reset();

    juce::AudioBuffer<float> toggleBuffer (2, 256);

    for (int block = 0; block < 8; ++block)
    {
        toggleBuffer.clear();
        if (block == 0)
        {
            toggleBuffer.setSample (0, 0, 1.0f);
            toggleBuffer.setSample (1, 0, 1.0f);
        }
        toggled.processBlock (toggleBuffer);
    }

    toggled.setAmount (0.0f);

    for (int block = 0; block < 4; ++block)
    {
        toggleBuffer.clear();
        toggled.processBlock (toggleBuffer);
    }

    toggled.setAmount (1.0f);
    toggleBuffer.clear();
    toggled.processBlock (toggleBuffer);

    double reenabledEnergy = 0.0;
    for (int i = 0; i < toggleBuffer.getNumSamples(); ++i)
    {
        reenabledEnergy += std::abs (toggleBuffer.getSample (0, i))
                         + std::abs (toggleBuffer.getSample (1, i));
    }
    check (reenabledEnergy < 1.0e-6, "reenable-clears-tail");

    std::cout << "room correlation=" << correlation
              << " early=" << earlyEnergy << " late=" << lateEnergy
              << " lowWet=" << lowWet << " highWet=" << highWet
              << " dryRms=" << dryRms << " addedRms=" << addedRms
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runChorusEnsembleTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int totalSamples = 48000;
    constexpr int blockSize = 256;

    std::vector<float> input (static_cast<size_t> (totalSamples));
    juce::Random random (0x5eed);
    float lowpass = 0.0f;

    for (int i = 0; i < totalSamples; ++i)
    {
        lowpass += 0.35f * ((random.nextFloat() * 2.0f - 1.0f) - lowpass);
        input[static_cast<size_t> (i)] = 0.4f * lowpass;
    }

    auto render = [&] (float depth, float mix = 50.0f, bool stereo = true)
    {
        namberry::PostEffects fx;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;
        fx.setChorusMix (mix);
        fx.setChorusStereo (stereo);
        fx.prepare (spec);
        fx.setBypass (false);
        fx.setChorusBypass (false);
        fx.setFlangerBypass (true);

        fx.setDelayBypass (true);
        fx.setReverbBypass (true);
        fx.setChorusRate (0.8f);
        fx.setChorusDepth (depth);
        fx.setChorusFeedback (0.0f);
        fx.setChorusDelay (15.0f);

        RoomRender result;
        result.left.resize (static_cast<size_t> (totalSamples));
        result.right.resize (static_cast<size_t> (totalSamples));

        for (int offset = 0; offset < totalSamples; offset += blockSize)
        {
            const int count = juce::jmin (blockSize, totalSamples - offset);
            juce::AudioBuffer<float> buffer (2, count);

            for (int i = 0; i < count; ++i)
            {
                const float sample = input[static_cast<size_t> (offset + i)];
                buffer.setSample (0, i, sample);
                buffer.setSample (1, i, sample);
            }

            juce::MidiBuffer midi;
            fx.processBlock (buffer, midi);

            for (int i = 0; i < count; ++i)
            {
                result.left[static_cast<size_t> (offset + i)] = buffer.getSample (0, i);
                result.right[static_cast<size_t> (offset + i)] = buffer.getSample (1, i);
            }
        }

        return result;
    };

    auto wetOnly = [&] (const RoomRender& result)
    {
        RoomRender wet;
        wet.left.resize (result.left.size());
        wet.right.resize (result.right.size());

        for (size_t i = 0; i < result.left.size(); ++i)
        {
            // Mix is 50 % and the wet gain is 2x, so dry is exactly half.
            wet.left[i] = result.left[i] - 0.5f * input[i];
            wet.right[i] = result.right[i] - 0.5f * input[i];
        }

        return wet;
    };

    const auto flat = wetOnly (render (0.0f));
    const auto wide = wetOnly (render (100.0f));

    const double flatCorrelation = stereoCorrelation (flat, sampleRate, 0.1, 0.9);
    const double wideCorrelation = stereoCorrelation (wide, sampleRate, 0.1, 0.9);

    double wetRms = 0.0;
    int count = 0;
    bool finite = true;

    for (int i = static_cast<int> (sampleRate / 10); i < totalSamples - static_cast<int> (sampleRate / 10); ++i)
    {
        const float left = wide.left[static_cast<size_t> (i)];
        const float right = wide.right[static_cast<size_t> (i)];
        finite = finite && std::isfinite (left) && std::isfinite (right);
        wetRms += 0.5 * (static_cast<double> (left) * left
                         + static_cast<double> (right) * right);
        ++count;
    }

    wetRms = std::sqrt (wetRms / juce::jmax (1, count));

    // Mix 100 % must remove the dry signal: at full wet an impulse has no
    // immediate sample, only the delayed ensemble taps.
    auto impulse = [&] (float mix)
    {
        namberry::PostEffects fx;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = 256;
        spec.numChannels = 2;
        fx.setChorusMix (mix);
        fx.setChorusStereo (true);
        fx.prepare (spec);
        fx.setBypass (false);
        fx.setChorusBypass (false);
        fx.setFlangerBypass (true);

        fx.setDelayBypass (true);
        fx.setReverbBypass (true);
        fx.setChorusRate (0.8f);
        fx.setChorusDepth (100.0f);
        fx.setChorusFeedback (0.0f);
        fx.setChorusDelay (15.0f);

        juce::AudioBuffer<float> buffer (2, 4096);
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);
        buffer.setSample (1, 0, 1.0f);

        juce::MidiBuffer midi;
        fx.processBlock (buffer, midi);
        return buffer;
    };

    const auto halfMixImpulse = impulse (50.0f);
    const auto fullWetImpulse = impulse (100.0f);

    float wetTail = 0.0f;
    for (int i = 1; i < fullWetImpulse.getNumSamples(); ++i)
        wetTail = juce::jmax (wetTail, std::abs (fullWetImpulse.getSample (0, i)));

    const bool mixRangeOk =
        std::abs (halfMixImpulse.getSample (0, 0) - 0.5f) < 1.0e-3f
        && std::abs (fullWetImpulse.getSample (0, 0)) < 1.0e-6f
        && wetTail > 1.0e-5f;

    // At full wet the level must stay bounded.
    const auto fullWet = render (100.0f, 100.0f);
    double fullWetRms = 0.0;
    float fullWetPeak = 0.0f;
    int fullWetCount = 0;

    for (int i = static_cast<int> (sampleRate / 10);
         i < totalSamples - static_cast<int> (sampleRate / 10); ++i)
    {
        const float left = fullWet.left[static_cast<size_t> (i)];
        const float right = fullWet.right[static_cast<size_t> (i)];
        finite = finite && std::isfinite (left) && std::isfinite (right);
        fullWetPeak = juce::jmax (fullWetPeak, std::abs (left), std::abs (right));
        fullWetRms += 0.5 * (static_cast<double> (left) * left
                             + static_cast<double> (right) * right);
        ++fullWetCount;
    }

    fullWetRms = std::sqrt (fullWetRms / juce::jmax (1, fullWetCount));

    const bool fullWetOk = finite && fullWetPeak < 4.0f && fullWetRms > 1.0e-4;

    // Mono mode collapses the wet spread, so both channels are identical.
    const auto mono = render (100.0f, 100.0f, false);
    float monoMaxDiff = 0.0f;

    for (int i = static_cast<int> (sampleRate / 10);
         i < totalSamples - static_cast<int> (sampleRate / 10); ++i)
    {
        const float diff = mono.left[static_cast<size_t> (i)]
                         - mono.right[static_cast<size_t> (i)];
        monoMaxDiff = juce::jmax (monoMaxDiff, std::abs (diff));
    }

    const bool monoOk = monoMaxDiff < 1.0e-6f;

    const bool passed = finite
                     && flatCorrelation > 0.95
                     && wideCorrelation < 0.9
                     && wideCorrelation < flatCorrelation - 0.1
                     && wetRms > 1.0e-4
                     && mixRangeOk
                     && fullWetOk
                     && monoOk;

    std::cout << "chorus ensemble flat=" << flatCorrelation
              << " wide=" << wideCorrelation
              << " wetRms=" << wetRms
              << " fullWetRms=" << fullWetRms
              << " fullWetPeak=" << fullWetPeak
              << " monoMaxDiff=" << monoMaxDiff
              << " mixRange=" << (mixRangeOk ? "ok" : "bad")
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runModulationTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    namberry::PostEffects fx;
    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sampleRate;
    spec.maximumBlockSize = blockSize;
    spec.numChannels = 2;
    fx.prepare (spec);
    fx.setBypass (false);

    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::MidiBuffer midi;
    double sampleIndex = 0.0;

    auto render = [&] (int blocks)
    {
        float peak = 0.0f;
        bool finite = true;

        for (int block = 0; block < blocks; ++block)
        {
            for (int i = 0; i < blockSize; ++i, ++sampleIndex)
            {
                const float input = 0.25f * static_cast<float> (
                    std::sin (2.0 * juce::MathConstants<double>::pi * 220.0
                              * sampleIndex / sampleRate));

                buffer.setSample (0, i, input);
                buffer.setSample (1, i, input);
            }

            fx.processBlock (buffer, midi);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < blockSize; ++i)
                {
                    const float x = buffer.getSample (ch, i);
                    finite = finite && std::isfinite (x);
                    peak = juce::jmax (peak, std::abs (x));
                }
        }

        return std::pair<bool, float> { finite, peak };
    };

    auto bypassAll = [&]
    {
        fx.setChorusBypass (true);
        fx.setFlangerBypass (true);

            fx.setDelayBypass (true);
        fx.setReverbBypass (true);
    };

    bypassAll();

    fx.setChorusBypass (false);
    fx.setChorusRate (0.8f);
    fx.setChorusDepth (50.0f);
    fx.setChorusFeedback (15.0f);
    fx.setChorusDelay (15.0f);
    fx.setChorusMix (50.0f);
    const auto chorus = render (8);

    bypassAll();
    fx.setFlangerBypass (false);
    fx.setFlangerRate (0.4f);
    fx.setFlangerDepth (60.0f);
    fx.setFlangerManual (2.0f);
    fx.setFlangerFeedback (95.0f);
    fx.setFlangerMix (50.0f);
    const auto flanger = render (8);

    // A 0 % flanger mix must be a bit-transparent dry pass-through, and the
    // exponential sweep must stay bounded at the extreme of every control.
    auto renderFlanger = [&] (float depth, float manualMs, float feedback,
                              float mix, juce::AudioBuffer<float>& inputCopy)
    {
        namberry::Flanger unit;
        unit.prepare (spec);
        unit.setRate (10.0f);
        unit.setDepthPercent (depth);
        unit.setBaseDelayMs (manualMs);
        unit.setFeedbackPercent (feedback);
        unit.setMixPercent (mix);

        double index = 0.0;
        float peak = 0.0f;
        bool finite = true;

        for (int block = 0; block < 8; ++block)
        {
            for (int i = 0; i < blockSize; ++i, ++index)
            {
                const float input = 0.25f * static_cast<float> (
                    std::sin (2.0 * juce::MathConstants<double>::pi * 220.0
                              * index / sampleRate));
                inputCopy.setSample (0, i, input);
                inputCopy.setSample (1, i, input);
            }

            unit.processBlock (inputCopy);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < blockSize; ++i)
                {
                    const float x = inputCopy.getSample (ch, i);
                    finite = finite && std::isfinite (x);
                    peak = juce::jmax (peak, std::abs (x));
                }
        }

        return std::pair<bool, float> { finite, peak };
    };

    juce::AudioBuffer<float> flangerDryBuffer (2, blockSize);
    const auto flangerDry = renderFlanger (100.0f, 10.0f, 95.0f, 0.0f, flangerDryBuffer);

    juce::AudioBuffer<float> flangerExtremeBuffer (2, blockSize);
    const auto flangerExtreme =
        renderFlanger (100.0f, 10.0f, 95.0f, 50.0f, flangerExtremeBuffer);

    bool flangerMixZeroOk = true;
    const double lastBlockStart = 7.0 * blockSize;

    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < blockSize; ++i)
        {
            const float expected = 0.25f * static_cast<float> (
                std::sin (2.0 * juce::MathConstants<double>::pi * 220.0
                          * (lastBlockStart + static_cast<double> (i)) / sampleRate));
            flangerMixZeroOk = flangerMixZeroOk
                && std::abs (flangerDryBuffer.getSample (ch, i) - expected) < 1.0e-6f;
        }

    const bool flangerRangeOk = flangerDry.first
                             && flangerExtreme.first
                             && flangerExtreme.second < 4.0f;

    bypassAll();

    // Phaser was moved out of PostEffects into the pre-amp chain; test it as a
    // standalone unit so the modulation suite still covers it. It is now a
    // fixed four-stage Phase 90-style unit with no feedback.
    namberry::Phaser phaser;
    phaser.prepare (spec);
    phaser.setBypass (false);
    phaser.setRate (0.5f);
    phaser.setDepthPercent (100.0f);
    phaser.setMixPercent (50.0f);

    std::pair<bool, float> phaserResult { true, 0.0f };

    {
        phaser.reset();

        float peak = 0.0f;
        bool finite = true;

        for (int block = 0; block < 4; ++block)
        {
            for (int i = 0; i < blockSize; ++i, ++sampleIndex)
            {
                const float input = 0.25f * static_cast<float> (
                    std::sin (2.0 * juce::MathConstants<double>::pi * 220.0
                              * sampleIndex / sampleRate));

                buffer.setSample (0, i, input);
                buffer.setSample (1, i, input);
            }

            phaser.processBlock (buffer);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < blockSize; ++i)
                {
                    const float x = buffer.getSample (ch, i);
                    finite = finite && std::isfinite (x);
                    peak = juce::jmax (peak, std::abs (x));
                }
        }

        phaserResult.first = finite;
        phaserResult.second = peak;
    }

    bypassAll();
    buffer.clear();
    buffer.setSample (0, 0, 0.5f);
    buffer.setSample (1, 0, 0.5f);
    fx.processBlock (buffer, midi);
    const bool bypassOk = std::abs (buffer.getSample (0, 0) - 0.5f) < 1.0e-6f
                       && std::abs (buffer.getSample (1, 0) - 0.5f) < 1.0e-6f;

    // At 0 % Mix the Phaser must be a bit-transparent dry pass-through.
    phaser.setMixPercent (0.0f);
    phaser.reset();
    juce::AudioBuffer<float> mixZeroBuffer (2, blockSize);

    for (int i = 0; i < blockSize; ++i)
    {
        const float input = 0.2f * static_cast<float> (
            std::sin (2.0 * juce::MathConstants<double>::pi * 330.0
                      * static_cast<double> (i) / sampleRate));
        mixZeroBuffer.setSample (0, i, input);
        mixZeroBuffer.setSample (1, i, input);
    }

    const juce::AudioBuffer<float> mixZeroInput (mixZeroBuffer);
    phaser.processBlock (mixZeroBuffer);

    bool mixZeroOk = true;

    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < blockSize; ++i)
            mixZeroOk = mixZeroOk
                     && std::abs (mixZeroBuffer.getSample (ch, i)
                                  - mixZeroInput.getSample (ch, i)) < 1.0e-7f;

    // At 100 % Mix the clash law must still null the tone when dry and wet are
    // anti-phase, and the additive wet path must stay bounded. The old pure
    // crossfade passed the all-pass signal at roughly unity, so a deep block-RMS
    // dip is what distinguishes the new behaviour.
    phaser.setMixPercent (100.0f);
    phaser.setRate (2.0f);
    phaser.reset();

    const float clashInputRms = 0.25f / std::sqrt (2.0f);
    float clashMinRms = 1.0e9f;
    float clashMaxRms = 0.0f;
    bool clashFinite = true;
    double clashSampleIndex = 0.0;

    for (int block = 0; block < 300; ++block)
    {
        for (int i = 0; i < blockSize; ++i, ++clashSampleIndex)
        {
            const float input = 0.25f * static_cast<float> (
                std::sin (2.0 * juce::MathConstants<double>::pi * 220.0
                          * clashSampleIndex / sampleRate));
            buffer.setSample (0, i, input);
            buffer.setSample (1, i, input);
        }

        phaser.processBlock (buffer);

        double sumSquares = 0.0;

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < blockSize; ++i)
            {
                const float x = buffer.getSample (ch, i);
                clashFinite = clashFinite && std::isfinite (x);
                sumSquares += static_cast<double> (x) * x;
            }

        const auto rms = static_cast<float> (std::sqrt (sumSquares
                                                       / (2.0 * blockSize)));
        clashMinRms = juce::jmin (clashMinRms, rms);
        clashMaxRms = juce::jmax (clashMaxRms, rms);
    }

    const bool clashOk = clashFinite
                      && clashMinRms < 0.5f * clashInputRms
                      && clashMaxRms < 1.25f * clashInputRms;

    const bool passed = chorus.first && chorus.second > 1.0e-4f
                     && flanger.first && flanger.second > 1.0e-4f
                     && flangerMixZeroOk && flangerRangeOk
                     && phaserResult.first && phaserResult.second > 1.0e-4f
                     && bypassOk && mixZeroOk && clashOk;

    std::cout << "modulation chorus=" << chorus.second
              << " flanger=" << flanger.second
              << " flangerMixZero=" << (flangerMixZeroOk ? "yes" : "no")
              << " flangerExtremePeak=" << flangerExtreme.second
              << " phaser=" << phaserResult.second
              << " mixZero=" << (mixZeroOk ? "yes" : "no")
              << " clashMin=" << clashMinRms
              << " clashMax=" << clashMaxRms
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runFxStateMigrationTest()
{
    namberry::NAMBerryProcessor processor;

    auto removeFromState = [] (juce::ValueTree& tree, const juce::String& id)
    {
        for (int i = tree.getNumChildren(); --i >= 0;)
        {
            if (tree.getChild (i).getProperty ("id").toString() == id)
            {
                tree.removeChild (i, nullptr);
                return;
            }
        }
    };

    auto setLegacyValue = [] (juce::ValueTree& tree, const juce::String& id, float value)
    {
        auto child = tree.getChildWithProperty ("id", id);

        if (! child.isValid())
        {
            juce::ValueTree parameter ("PARAM");
            parameter.setProperty ("id", id, nullptr);
            tree.appendChild (parameter, nullptr);
            child = parameter;
        }

        child.setProperty ("value", value, nullptr);
    };

    auto setValue = [&setLegacyValue] (juce::ValueTree& tree,
                                       const juce::String& id,
                                       float value)
    {
        setLegacyValue (tree, id, value);
    };

    auto loadState = [&processor] (const juce::ValueTree& tree)
    {
        std::unique_ptr<juce::XmlElement> xml (tree.createXml());
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary (*xml, block);
        processor.setStateInformation (block.getData(), static_cast<int> (block.getSize()));
    };

    auto state = processor.getValueTreeState().copyState();
    state.removeProperty ("fxVersion", nullptr);
    removeFromState (state, "roomAmount");

    setValue (state, "chorusMix", 0.2f);
    setValue (state, "chorusDepth", 0.35f);
    setValue (state, "flangerFeedback", 0.4f);
    setValue (state, "phaserDepth", 0.5f);
    setValue (state, "chorusRate", 1.5f);
    setValue (state, "delayFeedback", 0.4f);
    setLegacyValue (state, "roomSize", 75.0f);
    setLegacyValue (state, "roomBlend", 50.0f);
    setLegacyValue (state, "roomBypass", 1.0f);

    for (const auto* id : { "chorusFeedback", "chorusDelay", "flangerManual",
                            "chorusStereo",
                            "delayTone", "delayFuzz",
                            "reverbTone", "reverbShimmer",
                            "wahBypass", "wahPosition", "wahQ", "wahMix",
                            "autoWahBypass", "autoWahRate", "autoWahDepth",
                            "autoWahFreq", "autoWahQ", "autoWahMix", "autoWahWave",
                            "envFilterBypass", "envFilterSensitivity",
                            "envFilterDepth", "envFilterFreq", "envFilterQ",
                            "envFilterAttack", "envFilterRelease", "envFilterMode",
                            "envFilterMix", "boostBypass", "boostLevel",
                            "feedbackerBypass", "feedbackerHoldNote",
                            "feedbackerSensitivity",
                            "feedbackerSustain", "feedbackerDuck",
                            "feedbackerHold", "feedbackerBloom",
                            "feedbackerResponse",
                            "feedbackerDrive", "feedbackerTone", "feedbackerMix",
                            "envelopePhaseBypass", "boostTabBypass",
                            "irInvert0", "irInvert1", "reverbIrLeftInvert",
                            "reverbIrRightInvert" })
        removeFromState (state, id);

    loadState (state);

    auto& params = processor.getValueTreeState();
    const float chorusMix = params.getRawParameterValue ("chorusMix")->load();
    const float chorusDepth = params.getRawParameterValue ("chorusDepth")->load();
    const float chorusStereo = params.getRawParameterValue ("chorusStereo")->load();
    const float flangerFeedback = params.getRawParameterValue ("flangerFeedback")->load();
    const float phaserDepth = params.getRawParameterValue ("phaserDepth")->load();
    const float chorusFeedback = params.getRawParameterValue ("chorusFeedback")->load();
    const float chorusDelay = params.getRawParameterValue ("chorusDelay")->load();
    const float flangerManual = params.getRawParameterValue ("flangerManual")->load();
    const float delayFeedback = params.getRawParameterValue ("delayFeedback")->load();
    const float delayPingPong = params.getRawParameterValue ("delayPingPong")->load();
    const float delayTone = params.getRawParameterValue ("delayTone")->load();
    const float delayFuzz = params.getRawParameterValue ("delayFuzz")->load();
    const float reverbTone = params.getRawParameterValue ("reverbTone")->load();
    const float reverbShimmer = params.getRawParameterValue ("reverbShimmer")->load();
    const float roomAmount = params.getRawParameterValue ("roomAmount")->load();
    const float wahBypass = params.getRawParameterValue ("wahBypass")->load();
    const float wahPosition = params.getRawParameterValue ("wahPosition")->load();
    const float autoWahBypass = params.getRawParameterValue ("autoWahBypass")->load();
    const float envFilterBypass = params.getRawParameterValue ("envFilterBypass")->load();
    const float feedbackerBypass = params.getRawParameterValue ("feedbackerBypass")->load();
    const float feedbackerHoldNote =
        params.getRawParameterValue ("feedbackerHoldNote")->load();
    const float feedbackerSensitivity =
        params.getRawParameterValue ("feedbackerSensitivity")->load();
    const float feedbackerSustain = params.getRawParameterValue ("feedbackerSustain")->load();
    const float feedbackerDuck = params.getRawParameterValue ("feedbackerDuck")->load();
    const float feedbackerHold = params.getRawParameterValue ("feedbackerHold")->load();
    const float feedbackerBloom = params.getRawParameterValue ("feedbackerBloom")->load();
    const float feedbackerResponse =
        params.getRawParameterValue ("feedbackerResponse")->load();
    const float feedbackerDrive = params.getRawParameterValue ("feedbackerDrive")->load();
    const float feedbackerTone = params.getRawParameterValue ("feedbackerTone")->load();
    const float feedbackerMix = params.getRawParameterValue ("feedbackerMix")->load();
    const float boostBypass = params.getRawParameterValue ("boostBypass")->load();
    const float boostLevel = params.getRawParameterValue ("boostLevel")->load();
    const float envelopePhaseBypass =
        params.getRawParameterValue ("envelopePhaseBypass")->load();
    const float boostTabBypass =
        params.getRawParameterValue ("boostTabBypass")->load();
    const float irInvert0 = params.getRawParameterValue ("irInvert0")->load();
    const float reverbIrLeftInvert =
        params.getRawParameterValue ("reverbIrLeftInvert")->load();
    const int fxVersion = static_cast<int> (
        params.copyState().getProperty ("fxVersion", 0));

    auto migratedState = params.copyState();
    const bool oldRoomsRemoved =
        ! migratedState.getChildWithProperty ("id", "roomSize").isValid()
     && ! migratedState.getChildWithProperty ("id", "roomBlend").isValid()
     && ! migratedState.getChildWithProperty ("id", "roomBypass").isValid()
     && ! migratedState.getChildWithProperty ("id", "imageWidth").isValid()
     && ! migratedState.getChildWithProperty ("id", "imageMix").isValid();
    const bool phase90LegacyRemoved =
        ! migratedState.getChildWithProperty ("id", "phaserFeedback").isValid()
     && ! migratedState.getChildWithProperty ("id", "phaserStages").isValid();

    bool passed = std::abs (chorusMix - 20.0f) < 0.01f
               && std::abs (chorusDepth - 35.0f) < 0.01f
               && chorusStereo > 0.5f
               && std::abs (flangerFeedback - 38.0f) < 0.01f
               && std::abs (phaserDepth - 50.0f) < 0.01f
               && std::abs (chorusFeedback - 15.0f) < 0.01f
               && std::abs (chorusDelay - 15.0f) < 0.01f
               && std::abs (flangerManual - 2.0f) < 0.01f
               && std::abs (delayFeedback - 4.0f) < 0.01f
               && delayPingPong > 0.5f
               && std::abs (delayTone) < 0.01f
               && std::abs (delayFuzz) < 0.01f
               && std::abs (reverbTone) < 0.01f
               && reverbShimmer < 0.5f
                && std::abs (roomAmount - 0.0f) < 0.01f
               && wahBypass > 0.5f
               && std::abs (wahPosition - 50.0f) < 0.01f
               && autoWahBypass > 0.5f
               && envFilterBypass > 0.5f
               && feedbackerBypass > 0.5f
               && feedbackerHoldNote < 0.5f
               && std::abs (feedbackerSensitivity - 50.0f) < 0.01f
               && std::abs (feedbackerSustain - 1.15f) < 0.01f
               && std::abs (feedbackerDuck - 0.35f) < 0.01f
               && std::abs (feedbackerHold - 120.0f) < 0.01f
               && std::abs (feedbackerBloom - 900.0f) < 0.01f
               && std::abs (feedbackerResponse - 50.0f) < 0.01f
               && std::abs (feedbackerDrive - 4.0f) < 0.01f
               && std::abs (feedbackerTone - 3000.0f) < 0.01f
               && std::abs (feedbackerMix - 60.0f) < 0.01f
               && boostBypass < 0.5f
               && std::abs (boostLevel) < 0.01f
               && envelopePhaseBypass < 0.5f
               && boostTabBypass < 0.5f
               && irInvert0 < 0.5f
               && reverbIrLeftInvert < 0.5f
               && fxVersion == 24
               && oldRoomsRemoved
               && phase90LegacyRemoved;

    auto shimmerState = params.copyState();
    setValue (shimmerState, "reverbShimmer", 1.0f);
    loadState (shimmerState);
    const float savedReverbShimmer =
        params.getRawParameterValue ("reverbShimmer")->load();
    passed = passed && savedReverbShimmer > 0.5f;

    // Without a legacy bypass, the old room mix maps straight to Room.
    auto plainState = params.copyState();
    plainState.removeProperty ("fxVersion", nullptr);
    removeFromState (plainState, "roomAmount");
    setLegacyValue (plainState, "roomSize", 25.0f);
    setLegacyValue (plainState, "roomBlend", 60.0f);
    loadState (plainState);

    const float plainRoomAmount =
        params.getRawParameterValue ("roomAmount")->load();

    passed = passed && std::abs (plainRoomAmount - 60.0f) < 0.01f;

    // A version 7 Image Mix position carries over to the new Room knob.
    auto v7State = params.copyState();
    v7State.setProperty ("fxVersion", 7, nullptr);
    removeFromState (v7State, "roomAmount");
    setLegacyValue (v7State, "imageWidth", 30.0f);
    setLegacyValue (v7State, "imageMix", 40.0f);
    loadState (v7State);

    const float v7RoomAmount = params.getRawParameterValue ("roomAmount")->load();
    auto v7Migrated = params.copyState();
    const bool v7ImagesRemoved =
        ! v7Migrated.getChildWithProperty ("id", "imageWidth").isValid()
     && ! v7Migrated.getChildWithProperty ("id", "imageMix").isValid();

    passed = passed && std::abs (v7RoomAmount - 40.0f) < 0.01f && v7ImagesRemoved;

    // The chorus mono/stereo switch is a version-13 parameter and persists.
    auto stereoOffState = params.copyState();
    stereoOffState.setProperty ("fxVersion", 13, nullptr);
    setValue (stereoOffState, "chorusStereo", 0.0f);
    loadState (stereoOffState);

    const float savedChorusStereo =
        params.getRawParameterValue ("chorusStereo")->load();

    passed = passed && savedChorusStereo < 0.5f;

    // The two grouped-tab bypasses are version-16 parameters and persist.
    auto tabBypassState = params.copyState();
    setValue (tabBypassState, "envelopePhaseBypass", 1.0f);
    setValue (tabBypassState, "boostTabBypass", 1.0f);
    loadState (tabBypassState);

    const float savedEnvelopePhaseBypass =
        params.getRawParameterValue ("envelopePhaseBypass")->load();
    const float savedBoostTabBypass =
        params.getRawParameterValue ("boostTabBypass")->load();

    passed = passed && savedEnvelopePhaseBypass > 0.5f
                    && savedBoostTabBypass > 0.5f;

    std::cout << "migration chorusMix=" << chorusMix
              << " chorusDepth=" << chorusDepth
              << " chorusStereo=" << chorusStereo
              << " savedStereo=" << savedChorusStereo
              << " flangerFeedback=" << flangerFeedback
              << " phaserDepth=" << phaserDepth
              << " new=" << chorusFeedback << "/" << chorusDelay << "/"
              << flangerManual
              << " delayFeedback=" << delayFeedback
              << " pingPong=" << (delayPingPong > 0.5f ? "yes" : "no")
              << " delayTone=" << delayTone << "/" << delayFuzz
              << " reverbTone=" << reverbTone
              << " shimmer=" << reverbShimmer << "/" << savedReverbShimmer
              << " roomAmount=" << roomAmount
              << " wah=" << wahBypass << "/" << wahPosition
              << " boost=" << boostBypass << "/" << boostLevel
              << " feedbacker=" << feedbackerBypass << "/"
              << feedbackerHoldNote << "/"
              << feedbackerSensitivity << "/" << feedbackerSustain << "/"
              << feedbackerDuck << "/" << feedbackerHold << "/"
              << feedbackerBloom << "/" << feedbackerResponse << "/"
              << feedbackerDrive << "/"
              << feedbackerTone << "/" << feedbackerMix
              << " tabBypass=" << envelopePhaseBypass << "/" << boostTabBypass
              << " savedTabBypass=" << savedEnvelopePhaseBypass << "/"
              << savedBoostTabBypass
              << " irInvert=" << irInvert0 << "/" << reverbIrLeftInvert
              << " v=" << fxVersion
              << " plain=" << plainRoomAmount
              << " v7=" << v7RoomAmount
              << " oldRoomsRemoved=" << (oldRoomsRemoved ? "yes" : "no")
              << " phase90Removed=" << (phase90LegacyRemoved ? "yes" : "no")
              << " v7ImagesRemoved=" << (v7ImagesRemoved ? "yes" : "no")
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runIrLevelTest()
{
    const juce::File irFile ("/home/elipoli/Downloads/amps/IRs/cab Marshall 1960 celestion G12T75 sm57.wav");

    if (! irFile.existsAsFile())
    {
        std::cout << "IR level test SKIP: test IR not found\n";
        return 0;
    }

    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    constexpr int blocks = 10;

    auto render = [&] (int loadedSlots, float blend) -> std::pair<float, float>
    {
        namberry::IrLoader loader;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;
        loader.prepare (spec);

        for (int slot = 0; slot < loadedSlots; ++slot)
            loader.loadIr (slot, irFile);

        loader.setBlend (blend);

        // Convolution IR loading is asynchronous by default; prepare again so
        // every slot is guaranteed to be active before measuring the level.
        loader.prepare (spec);
        loader.setBlend (blend);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::AudioBuffer<float> input (2, blockSize);
        juce::MidiBuffer midi;
        double phase = 0.0;
        float rms = 0.0f;
        float maxDiff = 0.0f;

        for (int block = 0; block < blocks; ++block)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const float s = 0.2f * static_cast<float> (std::sin (phase));
                phase += 2.0 * juce::MathConstants<double>::pi * 220.0 / sampleRate;
                buffer.setSample (0, i, s);
                buffer.setSample (1, i, s);
            }

            input.makeCopyOf (buffer);
            loader.processBlock (buffer, midi);

            if (block == blocks - 1)
            {
                float sum = 0.0f;

                for (int i = 0; i < blockSize; ++i)
                {
                    sum += buffer.getSample (0, i) * buffer.getSample (0, i);
                    maxDiff = juce::jmax (maxDiff,
                                          std::abs (buffer.getSample (0, i)
                                                    - input.getSample (0, i)));
                }

                rms = std::sqrt (sum / static_cast<float> (blockSize));
            }
        }

        return { rms, maxDiff };
    };

    // With nothing loaded the dry signal must pass through untouched.
    const auto dry = render (0, 0.0f);

    // One IR at unity. Because both slots hold the same IR, every blend
    // position must still sum to unity: (1 - blend) + blend = 1.
    const float one = render (1, 0.0f).first;
    const float atA = render (2, 0.0f).first;
    const float atB = render (2, 1.0f).first;
    const float middle = render (2, 0.5f).first;
    const float quarter = render (2, 0.25f).first;

    const float reference = juce::jmax (1.0e-6f, one);
    const bool unity = std::abs (one - atA) / reference < 0.05f
                    && std::abs (one - atB) / reference < 0.05f
                    && std::abs (one - middle) / reference < 0.05f
                    && std::abs (one - quarter) / reference < 0.05f;

    // Nothing loaded: the output must be sample-for-sample the input.
    const bool passesDry = dry.second < 1.0e-6f;

    const bool passed = unity && passesDry;

    std::cout << "IR level dryDiff=" << dry.second << " 1=" << one
              << " A=" << atA << " B=" << atB
              << " mid=" << middle << " quarter=" << quarter
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runIrStateMigrationTest()
{
    // Build the state an old project would carry: no fxVersion, no irBlend and
    // the legacy four-slot mixer parameters.
    auto buildOldState = [] (float mix0, float mix1)
    {
        namberry::NAMBerryProcessor processor;
        auto state = processor.getValueTreeState().copyState();
        state.removeProperty ("fxVersion", nullptr);

        auto addParameter = [&state] (const juce::String& id, float value)
        {
            juce::ValueTree parameter ("PARAM");
            parameter.setProperty ("id", id, nullptr);
            parameter.setProperty ("value", value, nullptr);
            state.appendChild (parameter, nullptr);
        };

        for (int i = 0; i < state.getNumChildren(); ++i)
        {
            if (state.getChild (i).getProperty ("id").toString() == "irBlend")
            {
                state.removeChild (i, nullptr);
                break;
            }
        }

        addParameter ("irMix0", mix0);
        addParameter ("irMix1", mix1);
        addParameter ("irMix2", 1.0f);
        addParameter ("irMix3", 1.0f);
        addParameter ("irPan0", 0.5f);
        addParameter ("irPan3", -0.5f);
        addParameter ("irPhase2", 1.0f);
        return state;
    };

    auto apply = [] (namberry::NAMBerryProcessor& processor,
                     const juce::ValueTree& state)
    {
        std::unique_ptr<juce::XmlElement> xml (state.createXml());
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary (*xml, block);
        processor.setStateInformation (block.getData(), static_cast<int> (block.getSize()));
    };

    // Old project with only the second cabinet up: the blend follows it.
    namberry::NAMBerryProcessor onlyB;
    apply (onlyB, buildOldState (0.0f, 1.0f));
    const float blendOnlyB = onlyB.getValueTreeState().getRawParameterValue ("irBlend")->load();

    // Old project with both cabinets up: the blend stays on the first one.
    namberry::NAMBerryProcessor both;
    apply (both, buildOldState (1.0f, 1.0f));
    const float blendBoth = both.getValueTreeState().getRawParameterValue ("irBlend")->load();

    // The legacy mixer parameters must be gone from the migrated state.
    auto hasLegacyParameter = [] (namberry::NAMBerryProcessor& processor)
    {
        const auto state = processor.getValueTreeState().copyState();

        for (int i = 0; i < state.getNumChildren(); ++i)
        {
            const auto id = state.getChild (i).getProperty ("id").toString();

            if (id.startsWith ("irMix") || id.startsWith ("irPan")
                || id.startsWith ("irPhase"))
                return true;
        }

        return false;
    };

    const bool migratedBoth = ! hasLegacyParameter (both)
                           && ! hasLegacyParameter (onlyB);

    // A state that already carries irBlend must keep it untouched.
    namberry::NAMBerryProcessor current;
    auto currentState = current.getValueTreeState().copyState();

    {
        for (int i = 0; i < currentState.getNumChildren(); ++i)
        {
            if (currentState.getChild (i).getProperty ("id").toString() == "irBlend")
            {
                currentState.getChild (i).setProperty ("value", 0.75f, nullptr);
                break;
            }
        }

        currentState.removeProperty ("fxVersion", nullptr);
    }

    apply (current, currentState);
    const float keptBlend = current.getValueTreeState().getRawParameterValue ("irBlend")->load();

    const bool passed = std::abs (blendOnlyB - 1.0f) < 1.0e-4f
                     && std::abs (blendBoth - 0.0f) < 1.0e-4f
                     && std::abs (keptBlend - 0.75f) < 1.0e-4f
                     && migratedBoth;

    std::cout << "ir migration onlyB=" << blendOnlyB
              << " both=" << blendBoth
              << " kept=" << keptBlend
              << " legacyRemoved=" << (migratedBoth ? "yes" : "no")
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runReverbIrStateTest()
{
    auto apply = [] (namberry::NAMBerryProcessor& processor,
                     const juce::ValueTree& state)
    {
        std::unique_ptr<juce::XmlElement> xml (state.createXml());
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary (*xml, block);
        processor.setStateInformation (block.getData(), static_cast<int> (block.getSize()));
    };

    auto removeParameter = [] (juce::ValueTree& state, const juce::String& id)
    {
        for (int i = state.getNumChildren() - 1; i >= 0; --i)
            if (state.getChild (i).getProperty ("id").toString() == id)
                state.removeChild (i, nullptr);
    };

    auto hasParameter = [] (const juce::ValueTree& state, const juce::String& id)
    {
        return state.getChildWithProperty ("id", id).isValid();
    };

    // A v9 project has the single Mix and bypass; the Mix must feed both new
    // parallel slots and the legacy parameter must be removed.
    namberry::NAMBerryProcessor old;
    auto oldState = old.getValueTreeState().copyState();
    oldState.setProperty ("fxVersion", 9, nullptr);
    removeParameter (oldState, "reverbIrLeftMix");
    removeParameter (oldState, "reverbIrRightMix");
    removeParameter (oldState, "reverbIrLeftCutoff");
    removeParameter (oldState, "reverbIrRightCutoff");
    removeParameter (oldState, "reverbIrLevel");

    if (auto* bypass = old.getValueTreeState().getParameter ("reverbIrBypass"))
        bypass->setValueNotifyingHost (0.0f);

    oldState = old.getValueTreeState().copyState();
    oldState.setProperty ("fxVersion", 9, nullptr);
    removeParameter (oldState, "reverbIrLeftMix");
    removeParameter (oldState, "reverbIrRightMix");
    removeParameter (oldState, "reverbIrLeftCutoff");
    removeParameter (oldState, "reverbIrRightCutoff");
    removeParameter (oldState, "reverbIrLevel");

    juce::ValueTree legacyMix ("PARAM");
    legacyMix.setProperty ("id", "reverbIrMix", nullptr);
    legacyMix.setProperty ("value", 0.6f, nullptr);
    oldState.appendChild (legacyMix, nullptr);

    namberry::NAMBerryProcessor migrated;
    apply (migrated, oldState);

    auto* migratedState = &migrated.getValueTreeState();
    const float migratedBypass =
        migratedState->getRawParameterValue ("reverbIrBypass")->load();
    const float migratedLeft =
        migratedState->getRawParameterValue ("reverbIrLeftMix")->load();
    const float migratedRight =
        migratedState->getRawParameterValue ("reverbIrRightMix")->load();
    const float migratedLeftCutoff =
        migratedState->getRawParameterValue ("reverbIrLeftCutoff")->load();
    const float migratedRightCutoff =
        migratedState->getRawParameterValue ("reverbIrRightCutoff")->load();
    const float migratedLevel =
        migratedState->getRawParameterValue ("reverbIrLevel")->load();
    const int version = static_cast<int> (
        migratedState->copyState().getProperty ("fxVersion", 0));
    const bool legacyRemoved =
        ! hasParameter (migratedState->copyState(), "reverbIrMix");

    // A state that already carries both Mix knobs keeps the stored values.
    namberry::NAMBerryProcessor current;
    auto& params = current.getValueTreeState();

    if (auto* parameter = params.getParameter ("reverbIrBypass"))
        parameter->setValueNotifyingHost (0.0f);
    if (auto* parameter = params.getParameter ("reverbIrLeftMix"))
        parameter->setValueNotifyingHost (0.3f);
    if (auto* parameter = params.getParameter ("reverbIrRightMix"))
        parameter->setValueNotifyingHost (0.8f);
    if (auto* parameter = params.getParameter ("reverbIrLeftCutoff"))
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (0.55f));
    if (auto* parameter = params.getParameter ("reverbIrRightCutoff"))
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (1.20f));
    if (auto* parameter = params.getParameter ("reverbIrLevel"))
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (-3.0f));

    namberry::NAMBerryProcessor restored;
    apply (restored, params.copyState());

    auto* restoredState = &restored.getValueTreeState();
    const float keptBypass =
        restoredState->getRawParameterValue ("reverbIrBypass")->load();
    const float keptLeft =
        restoredState->getRawParameterValue ("reverbIrLeftMix")->load();
    const float keptRight =
        restoredState->getRawParameterValue ("reverbIrRightMix")->load();
    const float keptLeftCutoff =
        restoredState->getRawParameterValue ("reverbIrLeftCutoff")->load();
    const float keptRightCutoff =
        restoredState->getRawParameterValue ("reverbIrRightCutoff")->load();
    const float keptLevel =
        restoredState->getRawParameterValue ("reverbIrLevel")->load();

    const bool passed = migratedBypass < 0.5f
                     && std::abs (migratedLeft - 0.6f) < 1.0e-4f
                     && std::abs (migratedRight - 0.6f) < 1.0e-4f
                     && std::abs (migratedLeftCutoff - 3.0f) < 1.0e-4f
                     && std::abs (migratedRightCutoff - 3.0f) < 1.0e-4f
                     && std::abs (migratedLevel) < 1.0e-4f
                     && legacyRemoved
                     && keptBypass < 0.5f
                     && std::abs (keptLeft - 0.3f) < 1.0e-4f
                     && std::abs (keptRight - 0.8f) < 1.0e-4f
                     && std::abs (keptLeftCutoff - 0.55f) < 0.01f
                     && std::abs (keptRightCutoff - 1.20f) < 0.01f
                     && std::abs (keptLevel + 3.0f) < 0.01f;

    std::cout << "reverb IR migration bypass=" << migratedBypass
              << " L=" << migratedLeft
              << " R=" << migratedRight
              << " version=" << version
              << " legacyRemoved=" << (legacyRemoved ? "yes" : "no")
              << " cutoffs=" << migratedLeftCutoff << "/" << migratedRightCutoff
              << " level=" << migratedLevel
              << " kept=" << keptLeft << "/" << keptRight
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runImpersonatorTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    constexpr int blocks = 10;
    constexpr float inputAmplitude = 0.2f;
    constexpr float inputRms = inputAmplitude / 1.41421356f;

    auto render = [&] (double frequency, namberry::Impersonator::Mode mode, bool bypassed,
                       float levelDb = 0.0f) -> float
    {
        namberry::Impersonator impersonator;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;
        impersonator.setMode (mode);
        impersonator.setOutputLevelDb (levelDb);
        impersonator.prepare (spec);
        impersonator.setBypass (bypassed);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        double phase = 0.0;
        float rms = 0.0f;

        for (int block = 0; block < blocks; ++block)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const float s = inputAmplitude * static_cast<float> (std::sin (phase));
                phase += 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;
                buffer.setSample (0, i, s);
                buffer.setSample (1, i, s);
            }

            impersonator.processBlock (buffer, midi);

            if (block == blocks - 1)
            {
                float sum = 0.0f;

                for (int i = 0; i < blockSize; ++i)
                    sum += buffer.getSample (0, i) * buffer.getSample (0, i);

                rms = std::sqrt (sum / static_cast<float> (blockSize));
            }
        }

        return rms;
    };

    const auto toNeck150 = render (150.0, namberry::Impersonator::Mode::bridgeToNeck, false);
    const auto toNeck3000 = render (3000.0, namberry::Impersonator::Mode::bridgeToNeck, false);
    const auto toNeck6000 = render (6000.0, namberry::Impersonator::Mode::bridgeToNeck, false);

    const auto toBridge400 = render (400.0, namberry::Impersonator::Mode::neckToBridge, false);
    const auto toBridge3000 = render (3000.0, namberry::Impersonator::Mode::neckToBridge, false);
    const auto toBridge6000 = render (6000.0, namberry::Impersonator::Mode::neckToBridge, false);

    const auto bypassed = render (1000.0, namberry::Impersonator::Mode::bridgeToNeck, true);
    const auto levelUnity = render (1000.0, namberry::Impersonator::Mode::bridgeToNeck, false, 0.0f);
    const auto levelCut = render (1000.0, namberry::Impersonator::Mode::bridgeToNeck, false, -6.0f);

    const bool toNeckOk = toNeck150 > inputRms * 1.02f
                       && toNeck3000 < inputRms * 0.95f
                       && toNeck6000 < inputRms * 0.85f;

    const bool toBridgeOk = toBridge400 < inputRms * 0.95f
                         && toBridge3000 > inputRms * 1.02f
                         && toBridge6000 > inputRms * 1.01f;

    const bool bypassOk = std::abs (bypassed - inputRms) < inputRms * 0.02f;
    const bool levelOk = std::abs (levelCut / juce::jmax (1.0e-6f, levelUnity) - 0.501f) < 0.03f;

    const bool passed = toNeckOk && toBridgeOk && bypassOk && levelOk;

    std::cout << "impersonator toNeck=" << toNeck150 << "/" << toNeck3000 << "/" << toNeck6000
              << " toBridge=" << toBridge400 << "/" << toBridge3000 << "/" << toBridge6000
              << " bypass=" << bypassed << " level0=" << levelUnity
              << " level-6=" << levelCut
              << " input=" << inputRms
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runAcousticSimTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    constexpr int blocks = 12;
    constexpr float inputAmplitude = 0.2f;
    constexpr float inputRms = inputAmplitude / 1.41421356f;

    using Mode = namberry::AcousticSim::Mode;

    // Renders a sine through the sim and returns the captured mono output.
    // onBlock runs before every processBlock for mid-render changes.
    auto renderCapture = [&] (double frequency, Mode mode,
                              float top, float body, float piezo,
                              bool bypassed, float levelDb = 0.0f,
                              std::function<void (namberry::AcousticSim&)> onBlock = nullptr)
        -> std::vector<float>
    {
        namberry::AcousticSim sim;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;
        sim.setMode (mode);
        sim.setTop (top);
        sim.setBody (body);
        sim.setPiezo (piezo);
        sim.setOutputLevelDb (levelDb);
        sim.prepare (spec);
        sim.setBypass (bypassed);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        double phase = 0.0;
        std::vector<float> captured;
        captured.reserve (static_cast<size_t> (blocks * blockSize));

        for (int block = 0; block < blocks; ++block)
        {
            if (onBlock != nullptr)
                onBlock (sim);

            for (int i = 0; i < blockSize; ++i)
            {
                const float s = inputAmplitude * static_cast<float> (std::sin (phase));
                phase += 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;
                buffer.setSample (0, i, s);
                buffer.setSample (1, i, s);
            }

            sim.processBlock (buffer, midi);

            for (int i = 0; i < blockSize; ++i)
                captured.push_back (buffer.getSample (0, i));
        }

        return captured;
    };

    auto rmsOf = [] (const std::vector<float>& x) -> float
    {
        const int n = static_cast<int> (x.size());

        if (n <= 0)
            return 0.0f;

        float sum = 0.0f;
        for (int i = juce::jmax (0, n - blockSize); i < n; ++i)
            sum += x[static_cast<size_t> (i)] * x[static_cast<size_t> (i)];

        return std::sqrt (sum / static_cast<float> (juce::jmax (1, n - juce::jmax (0, n - blockSize))));
    };

    auto maxDelta = [] (const std::vector<float>& x) -> float
    {
        float worst = 0.0f;

        for (size_t i = 1; i < x.size(); ++i)
            worst = juce::jmax (worst, std::abs (x[i] - x[i - 1]));

        return worst;
    };

    auto windowRms = [] (const std::vector<float>& x, size_t start, size_t count) -> float
    {
        const size_t end = juce::jmin (x.size(), start + count);
        float sum = 0.0f;

        for (size_t i = start; i < end; ++i)
            sum += x[i] * x[i];

        return end > start ? std::sqrt (sum / static_cast<float> (end - start)) : 0.0f;
    };

    // Renders a gated 220 Hz tone: silent for four blocks, then playing. The
    // short attack window must be louder than the late sustain window.
    auto renderBurst = [&] (float top, float body, float piezo) -> std::vector<float>
    {
        namberry::AcousticSim sim;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = blockSize;
        spec.numChannels = 2;
        sim.setMode (Mode::standard);
        sim.setTop (top);
        sim.setBody (body);
        sim.setPiezo (piezo);
        sim.setOutputLevelDb (0.0f);
        sim.prepare (spec);
        sim.setBypass (false);

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        double phase = 0.0;
        std::vector<float> captured;
        captured.reserve (static_cast<size_t> (16 * blockSize));

        for (int block = 0; block < 16; ++block)
        {
            const bool active = block >= 4;

            for (int i = 0; i < blockSize; ++i)
            {
                const float s = active
                    ? inputAmplitude * static_cast<float> (std::sin (phase))
                    : 0.0f;
                phase += 2.0 * juce::MathConstants<double>::pi * 220.0 / sampleRate;
                buffer.setSample (0, i, s);
                buffer.setSample (1, i, s);
            }

            sim.processBlock (buffer, midi);

            for (int i = 0; i < blockSize; ++i)
                captured.push_back (buffer.getSample (0, i));
        }

        return captured;
    };

    // Stress knobs and envelopes at uneven block sizes and two sample rates.
    auto finiteAtRate = [&] (double rate, int bs) -> bool
    {
        namberry::AcousticSim sim;
        juce::dsp::ProcessSpec spec;
        spec.sampleRate = rate;
        spec.maximumBlockSize = static_cast<juce::uint32> (bs);
        spec.numChannels = 2;
        sim.setMode (Mode::enhanced);
        sim.setTop (1.0f);
        sim.setBody (1.0f);
        sim.setPiezo (1.0f);
        sim.prepare (spec);
        sim.setBypass (false);

        juce::AudioBuffer<float> buffer (2, bs);
        juce::MidiBuffer midi;
        double phase = 0.0;

        for (int block = 0; block < 12; ++block)
        {
            for (int i = 0; i < bs; ++i)
            {
                const float s = 0.12f * static_cast<float> (std::sin (phase))
                              + 0.05f * static_cast<float> (std::sin (phase * 13.0));
                phase += 2.0 * juce::MathConstants<double>::pi * 110.0 / rate;
                buffer.setSample (0, i, s);
                buffer.setSample (1, i, s);
            }

            sim.processBlock (buffer, midi);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < bs; ++i)
                {
                    const float v = buffer.getSample (ch, i);

                    if (! std::isfinite (v) || std::abs (v) > 4.0f)
                        return false;
                }
        }

        return true;
    };

    // --- Bypass must be a bit-exact pass-through ---
    const auto bypassed = renderCapture (1000.0, Mode::standard, 0.5f, 0.5f, 0.3f, true);
    const bool bypassOk = std::abs (rmsOf (bypassed) - inputRms) < inputRms * 0.02f;

    // --- Each knob must add energy at its design frequency ---
    const auto bodyOff = renderCapture (200.0, Mode::standard, 0.0f, 0.0f, 0.0f, false);
    const auto bodyOn  = renderCapture (200.0, Mode::standard, 0.0f, 1.0f, 0.0f, false);
    const auto topOff  = renderCapture (5000.0, Mode::standard, 0.0f, 0.0f, 0.0f, false);
    const auto topOn   = renderCapture (5000.0, Mode::standard, 1.0f, 0.0f, 0.0f, false);
    const auto piezoOff = renderCapture (2800.0, Mode::standard, 0.0f, 0.0f, 0.0f, false);
    const auto piezoOn  = renderCapture (2800.0, Mode::standard, 0.0f, 0.0f, 1.0f, false);

    const bool bodyOk  = rmsOf (bodyOn)  > rmsOf (bodyOff)  * 1.2f;
    const bool topOk   = rmsOf (topOn)   > rmsOf (topOff)   * 1.2f;
    const bool piezoOk = rmsOf (piezoOn) > rmsOf (piezoOff) * 1.2f;

    // --- Level is a plain manual trim ---
    const auto levelUnity = renderCapture (1000.0, Mode::standard, 0.5f, 0.5f, 0.3f, false, 0.0f);
    const auto levelCut   = renderCapture (1000.0, Mode::standard, 0.5f, 0.5f, 0.3f, false, -6.0f);
    const bool levelOk = std::abs (rmsOf (levelCut) / juce::jmax (1.0e-6f, rmsOf (levelUnity)) - 0.501f)
                         < 0.03f;

    // --- Every mode and knob extreme stays finite, audible and bounded ---
    bool modesOk = true;
    for (Mode mode : { Mode::standard, Mode::jumbo, Mode::enhanced, Mode::piezo })
        for (float knob : { 0.0f, 1.0f })
        {
            const auto x = renderCapture (440.0, mode, knob, knob, knob, false);

            if (x.empty() || ! std::isfinite (rmsOf (x))
                || rmsOf (x) < 1.0e-5f
                || rmsOf (x) > inputRms * 8.0f)
                modesOk = false;
        }

    // --- Low strings: Body must lift E/A/D without building a midrange wall ---
    auto bodyGainAt = [&] (float frequency) -> float
    {
        const auto off = renderCapture (frequency, Mode::standard, 0.0f, 0.0f, 0.0f, false);
        const auto on  = renderCapture (frequency, Mode::standard, 0.0f, 1.0f, 0.0f, false);
        return rmsOf (on) / juce::jmax (1.0e-6f, rmsOf (off));
    };

    const float lowEGain = bodyGainAt (82.0f);
    const float lowAGain = bodyGainAt (110.0f);
    const float lowDGain = bodyGainAt (147.0f);
    const float mudGain  = bodyGainAt (300.0f);
    const float honkGain = bodyGainAt (700.0f);

    const bool lowStringsOk = lowEGain > 1.20f && lowAGain > 1.20f && lowDGain > 1.15f
                           && mudGain < 2.00f && honkGain < 0.90f;

    const auto airOff = renderCapture (9000.0, Mode::standard, 0.0f, 0.0f, 0.0f, false);
    const auto airOn  = renderCapture (9000.0, Mode::standard, 1.0f, 0.0f, 0.0f, false);
    const float airGain = rmsOf (airOn) / juce::jmax (1.0e-6f, rmsOf (airOff));
    const bool airOk = airGain > 1.30f;

    // --- Pick attack must bloom, then settle like a plucked string ---
    const auto burst = renderBurst (0.60f, 0.65f, 0.20f);
    // Skip the first ~5 ms so the resonant filters have settled; the attack
    // envelope is still near its peak over this window.
    const float attackRms = windowRms (burst, static_cast<size_t> (4 * blockSize + 256), 256);
    const float sustainRms = windowRms (burst, static_cast<size_t> (14 * blockSize), 256);
    const bool transientOk = std::isfinite (attackRms)
                          && attackRms > sustainRms * 1.10f;

    const bool ratesOk = finiteAtRate (44100.0, 128) && finiteAtRate (96000.0, 333);

    // --- Mode switches and knob automation must stay click-free ---
    int changeCount = 0;
    const auto modeSwitch = renderCapture (
        220.0, Mode::standard, 0.5f, 0.5f, 0.3f, false, 0.0f,
        [&changeCount] (namberry::AcousticSim& s)
        {
            if (++changeCount == 6)
                s.setMode (Mode::piezo);
        });

    changeCount = 0;
    const auto bodySweep = renderCapture (
        220.0, Mode::standard, 0.5f, 0.0f, 0.3f, false, 0.0f,
        [&changeCount] (namberry::AcousticSim& s)
        {
            if (++changeCount == 6)
                s.setBody (1.0f);
        });

    const float steadyDelta = maxDelta (renderCapture (220.0, Mode::standard,
                                                       0.5f, 0.5f, 0.3f, false));
    const float switchDelta = maxDelta (modeSwitch);
    const float sweepDelta  = maxDelta (bodySweep);

    // A hard switch would jump by the difference of two filter outputs
    // (order 0.1); a smoothed crossfade stays near the signal's own slew.
    const bool continuityOk = switchDelta < 0.04f
                           && sweepDelta < 0.04f
                           && steadyDelta < 0.04f;

    const bool passed = bypassOk && bodyOk && topOk && piezoOk
                     && levelOk && modesOk && continuityOk
                     && lowStringsOk && airOk && transientOk && ratesOk;

    std::cout << "acousticSim bypass=" << rmsOf (bypassed)
              << " body=" << rmsOf (bodyOff) << "->" << rmsOf (bodyOn)
              << " top=" << rmsOf (topOff) << "->" << rmsOf (topOn)
              << " piezo=" << rmsOf (piezoOff) << "->" << rmsOf (piezoOn)
              << " level=" << rmsOf (levelUnity) << "->" << rmsOf (levelCut)
              << " modes=" << (modesOk ? "ok" : "bad")
              << " low E/A/D=" << lowEGain << "/" << lowAGain << "/" << lowDGain
              << " mud=" << mudGain << " honk=" << honkGain << " air=" << airGain
              << " attack/sustain=" << attackRms << "/" << sustainRms
              << " rates=" << (ratesOk ? "ok" : "bad")
              << " delta steady/switch/sweep=" << steadyDelta << "/" << switchDelta
              << "/" << sweepDelta
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runAcousticAutoOffTest()
{
    // The message manager must exist before the first triggerAsyncUpdate():
    // JUCE silently drops async messages posted while it is still null (real
    // hosts always create it before audio starts).
    juce::MessageManager::getInstance();

    namberry::NAMBerryProcessor processor;
    processor.setPlayConfigDetails (2, 2, 48000.0, 512);
    processor.prepareToPlay (48000.0, 512);

    auto& params = processor.getValueTreeState();

    auto setParam = [&params] (const char* id, float normalised)
    {
        if (auto* p = params.getParameter (id))
            p->setValueNotifyingHost (normalised);
    };

    auto value = [&params] (const char* id) -> float
    {
        return params.getRawParameterValue (id)->load();
    };

    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;

    // Processes a block (arming the audio-thread edge detector) and pumps the
    // message loop so handleAsyncUpdate() can flip the parameters.
    auto flush = [&]
    {
        buffer.clear();
        processor.processBlock (buffer, midi);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
    };

    // Rig: pedal, IR and both EQs on, the amp already bypassed, sim off.
    setParam ("pedalBypass", 0.0f);
    setParam ("ampBypass", 1.0f);
    setParam ("preEqBypass", 0.0f);
    setParam ("postEqBypass", 0.0f);
    setParam ("irBypass", 0.0f);
    setParam ("acousticSimBypass", 1.0f);

    // Engaging force-bypasses every stage that was on...
    setParam ("acousticSimBypass", 0.0f);
    flush();

    const bool engagedForced = value ("pedalBypass") > 0.5f
                            && value ("ampBypass") > 0.5f   // already off: untouched
                            && value ("preEqBypass") > 0.5f
                            && value ("postEqBypass") > 0.5f
                            && value ("irBypass") > 0.5f;

    // ...the user re-enables the pre-EQ by hand while the sim is on...
    setParam ("preEqBypass", 0.0f);

    // ...then disengages: the sim restores what it switched off and leaves
    // the user's manual change (and the already-bypassed amp) alone.
    setParam ("acousticSimBypass", 1.0f);
    flush();

    const bool restored = value ("pedalBypass") < 0.5f
                       && value ("ampBypass") > 0.5f
                       && value ("preEqBypass") < 0.5f
                       && value ("postEqBypass") < 0.5f
                       && value ("irBypass") < 0.5f;

    // A loaded preset is ground truth: an engaged sim in the preset must not
    // re-run the auto-off against the saved bypass states.
    {
        auto state = params.copyState();

        auto setValueIn = [&state] (const char* id, float v)
        {
            auto child = state.getChildWithProperty ("id", id);
            if (child.isValid())
                child.setProperty ("value", v, nullptr);
        };

        setValueIn ("acousticSimBypass", 0.0f);   // sim engaged in the preset
        setValueIn ("ampBypass", 0.0f);           // amp on in the preset
        setValueIn ("pedalBypass", 0.0f);
        setValueIn ("irBypass", 0.0f);            // IR on in the preset

        std::unique_ptr<juce::XmlElement> xml (state.createXml());
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary (*xml, block);
        processor.setStateInformation (block.getData(), static_cast<int> (block.getSize()));
    }

    const bool presetKeptAmp = value ("ampBypass") < 0.5f
                            && value ("pedalBypass") < 0.5f
                            && value ("irBypass") < 0.5f;

    flush();

    const bool presetStillKeptAmp = value ("ampBypass") < 0.5f
                                 && value ("pedalBypass") < 0.5f
                                 && value ("irBypass") < 0.5f;

    const bool passed = engagedForced && restored && presetKeptAmp && presetStillKeptAmp;

    std::cout << "acousticAutoOff engagedForced=" << engagedForced
              << " restored=" << restored
              << " presetKeptAmp=" << presetKeptAmp
              << " presetStillKeptAmp=" << presetStillKeptAmp
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runFeedbackerTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    namberry::Feedbacker feedbacker;
    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sampleRate;
    spec.maximumBlockSize = blockSize;
    spec.numChannels = 2;
    feedbacker.prepare (spec);
    feedbacker.setBypass (false);
    feedbacker.setSensitivityPercent (50.0f);
    feedbacker.setSustain (1.25f);
    feedbacker.setDuck (0.05f);
    feedbacker.setHoldMs (60.0f);
    feedbacker.setBloomMs (250.0f);
    feedbacker.setDrive (4.0f);
    feedbacker.setToneHz (3000.0f);
    feedbacker.setMixPercent (100.0f);
    feedbacker.setHoldNote (false);

    juce::AudioBuffer<float> buffer (2, blockSize);
    double phase = 0.0;
    bool finite = true;
    float peak = 0.0f;
    double lateEnergy = 0.0;
    int lateSamples = 0;
    double earlyEnergy = 0.0;
    int earlySamples = 0;
    double releaseEnergy = 0.0;
    int releaseSamples = 0;

    auto renderBlock = [&] (bool tone, bool countLate, bool countEarly, bool countRelease)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const float value = tone
                ? 0.4f * static_cast<float> (std::sin (phase))
                : 0.0f;
            phase += 2.0 * juce::MathConstants<double>::pi * 330.0 / sampleRate;
            buffer.setSample (0, i, value);
            buffer.setSample (1, i, value);
        }

        feedbacker.processBlock (buffer);

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < blockSize; ++i)
            {
                const float out = buffer.getSample (ch, i);
                finite = finite && std::isfinite (out);
                peak = juce::jmax (peak, std::abs (out));

                if (countLate)
                {
                    lateEnergy += (double) out * out;
                    ++lateSamples;
                }

                if (countEarly)
                {
                    earlyEnergy += (double) out * out;
                    ++earlySamples;
                }

                if (countRelease)
                {
                    releaseEnergy += (double) out * out;
                    ++releaseSamples;
                }
            }
    };

    // Play long enough for the tracker to latch, then let the note decay.
    const int playBlocks = (int) (1.0 * sampleRate / blockSize);

    for (int block = 0; block < playBlocks / 2; ++block)
        renderBlock (true, false, false, false);

    // While playing, the wet loop must be muted so the normal guitar tone is
    // heard clean. Give the 5 ms gate time to close, then compare a block.
    juce::AudioBuffer<float> playingBuffer (2, blockSize);

    for (int i = 0; i < blockSize; ++i)
    {
        const float value = 0.4f * static_cast<float> (std::sin (phase));
        phase += 2.0 * juce::MathConstants<double>::pi * 330.0 / sampleRate;
        playingBuffer.setSample (0, i, value);
        playingBuffer.setSample (1, i, value);
    }

    const juce::AudioBuffer<float> playingInput (playingBuffer);
    feedbacker.processBlock (playingBuffer);

    bool dryWhilePlaying = true;

    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < blockSize; ++i)
            dryWhilePlaying = dryWhilePlaying
                           && std::abs (playingBuffer.getSample (ch, i)
                                        - playingInput.getSample (ch, i)) < 1.0e-3f;

    for (int block = playBlocks / 2; block < playBlocks; ++block)
        renderBlock (true, false, false, false);

    const float latchedHz = feedbacker.getTargetFrequencyHz();

    // Press the momentary Hold button, then let the note bloom.
    feedbacker.setHoldNote (true);

    const int silenceBlocks = (int) (2.0 * sampleRate / blockSize);
    const int earlySilenceBlocks = (int) (0.2 * sampleRate / blockSize);

    for (int block = 0; block < silenceBlocks; ++block)
        renderBlock (false,
                     block >= silenceBlocks - (int) (0.5 * sampleRate / blockSize),
                     block < earlySilenceBlocks,
                     false);

    const float lateRms = lateSamples > 0
        ? (float) std::sqrt (lateEnergy / (double) lateSamples)
        : 0.0f;
    const float earlyRms = earlySamples > 0
        ? (float) std::sqrt (earlyEnergy / (double) earlySamples)
        : 0.0f;
    const float frozenHz = feedbacker.getTargetFrequencyHz();

    // BYP disables automatic sustain but must not affect HOLD. Toggle bypass
    // on while the hold is blooming: the hold must stay audible.
    feedbacker.setBypass (true);

    double bypassedHoldEnergy = 0.0;
    int bypassedHoldSamples = 0;

    for (int block = 0; block < (int) (0.25 * sampleRate / blockSize); ++block)
    {
        buffer.clear();
        feedbacker.processBlock (buffer);

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < blockSize; ++i)
            {
                const float out = buffer.getSample (ch, i);
                bypassedHoldEnergy += (double) out * out;
                ++bypassedHoldSamples;
            }
    }

    const float bypassedHoldRms = bypassedHoldSamples > 0
        ? (float) std::sqrt (bypassedHoldEnergy / (double) bypassedHoldSamples)
        : 0.0f;

    feedbacker.setBypass (false);

    double resumedEnergy = 0.0;
    int resumedSamples = 0;

    for (int block = 0; block < (int) (0.5 * sampleRate / blockSize); ++block)
    {
        buffer.clear();
        feedbacker.processBlock (buffer);

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < blockSize; ++i)
            {
                const float out = buffer.getSample (ch, i);
                resumedEnergy += (double) out * out;
                ++resumedSamples;
            }
    }

    const float resumedRms = resumedSamples > 0
        ? (float) std::sqrt (resumedEnergy / (double) resumedSamples)
        : 0.0f;

    const bool holdAudibleWhileBypassed = bypassedHoldRms > 1.0e-3f;
    const bool holdSurvivedBypass = resumedRms > 1.0e-3f;

    // Release Hold: the wet path must turn off again.
    feedbacker.setHoldNote (false);
    const int releaseBlocks = (int) (0.5 * sampleRate / blockSize);

    for (int block = 0; block < releaseBlocks; ++block)
        renderBlock (false, false, false, true);

    const float releaseRms = releaseSamples > 0
        ? (float) std::sqrt (releaseEnergy / (double) releaseSamples)
        : 0.0f;

    // HOLD: sensitivity-gated at the start, then opens instantly. Pressing it
    // while a note is present must bloom even with the detector still saying
    // "playing", and even with BYP on (automatic sustain disabled).
    namberry::Feedbacker playingHold;
    playingHold.prepare (spec);
    playingHold.setBypass (true);
    playingHold.setSensitivityPercent (100.0f);
    playingHold.setSustain (1.25f);
    playingHold.setDuck (0.05f);
    playingHold.setHoldMs (120.0f);
    playingHold.setBloomMs (120.0f);
    playingHold.setDrive (4.0f);
    playingHold.setToneHz (3000.0f);
    playingHold.setMixPercent (100.0f);
    playingHold.setHoldNote (false);

    double holdPhase = 0.0;

    auto renderHoldTone = [&] (int blocks)
    {
        for (int block = 0; block < blocks; ++block)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const float value = 0.4f * static_cast<float> (std::sin (holdPhase));
                holdPhase += 2.0 * juce::MathConstants<double>::pi * 330.0 / sampleRate;
                buffer.setSample (0, i, value);
                buffer.setSample (1, i, value);
            }

            playingHold.processBlock (buffer);
        }

        return playingHold.getLoopGain();
    };

    renderHoldTone ((int) (0.8 * sampleRate / blockSize));
    playingHold.setHoldNote (true);
    const float playingHoldGain = renderHoldTone ((int) (0.6 * sampleRate / blockSize));
    const bool holdOpensWhilePlaying = playingHoldGain > 1.1f;

    // HOLD in silence: no note is present above the Sensitivity threshold, so
    // it must not start the loop from the noise seed.
    namberry::Feedbacker silentHold;
    silentHold.prepare (spec);
    silentHold.setBypass (false);
    silentHold.setSensitivityPercent (100.0f);
    silentHold.setSustain (1.25f);
    silentHold.setDuck (0.05f);
    silentHold.setHoldMs (60.0f);
    silentHold.setBloomMs (120.0f);
    silentHold.setMixPercent (100.0f);
    silentHold.setHoldNote (true);

    double silentHoldEnergy = 0.0;
    int silentHoldSamples = 0;

    for (int block = 0; block < (int) (0.6 * sampleRate / blockSize); ++block)
    {
        buffer.clear();
        silentHold.processBlock (buffer);

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < blockSize; ++i)
            {
                const float out = buffer.getSample (ch, i);
                silentHoldEnergy += (double) out * out;
                ++silentHoldSamples;
            }
    }

    const float silentHoldRms = silentHoldSamples > 0
        ? (float) std::sqrt (silentHoldEnergy / (double) silentHoldSamples)
        : 0.0f;
    const bool holdGatedBySensitivity = silentHold.getLoopGain() < 0.2f
                                     && silentHoldRms < 1.0e-4f;

    // Automatic mode: bypassed while playing, blooms as soon as the playing
    // detector releases, and re-ducks when a new note starts.
    namberry::Feedbacker autoSustain;
    autoSustain.prepare (spec);
    autoSustain.setBypass (false);
    autoSustain.setSensitivityPercent (50.0f);
    autoSustain.setSustain (1.25f);
    autoSustain.setDuck (0.05f);
    autoSustain.setHoldMs (60.0f);
    autoSustain.setBloomMs (120.0f);
    autoSustain.setDrive (4.0f);
    autoSustain.setToneHz (3000.0f);
    autoSustain.setMixPercent (100.0f);
    autoSustain.setHoldNote (false);

    double autoPhase = 0.0;

    auto renderAutoTone = [&] (int blocks, bool tone)
    {
        for (int block = 0; block < blocks; ++block)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const float value = tone
                    ? 0.4f * static_cast<float> (std::sin (autoPhase))
                    : 0.0f;
                autoPhase += 2.0 * juce::MathConstants<double>::pi * 330.0 / sampleRate;
                buffer.setSample (0, i, value);
                buffer.setSample (1, i, value);
            }

            autoSustain.processBlock (buffer);
        }

        return autoSustain.getLoopGain();
    };

    const float autoGainWhilePlaying = renderAutoTone ((int) (0.8 * sampleRate / blockSize), true);
    const float autoGainAfterStop = renderAutoTone ((int) (0.8 * sampleRate / blockSize), false);
    const float autoGainAfterRestart = renderAutoTone ((int) (0.5 * sampleRate / blockSize), true);

    const bool autoEngagesOnStop = autoGainWhilePlaying < 0.2f
                                && autoGainAfterStop > 1.1f
                                && autoGainAfterRestart < 0.2f;

    // BYP disables automatic sustain: play then stop must stay silent.
    namberry::Feedbacker autoOff;
    autoOff.prepare (spec);
    autoOff.setBypass (true);
    autoOff.setSensitivityPercent (100.0f);
    autoOff.setSustain (1.25f);
    autoOff.setDuck (0.05f);
    autoOff.setHoldMs (60.0f);
    autoOff.setBloomMs (120.0f);
    autoOff.setMixPercent (100.0f);
    autoOff.setHoldNote (false);

    double offPhase = 0.0;

    for (int block = 0; block < (int) (1.4 * sampleRate / blockSize); ++block)
    {
        const bool tone = block < (int) (0.8 * sampleRate / blockSize);

        for (int i = 0; i < blockSize; ++i)
        {
            const float value = tone
                ? 0.4f * static_cast<float> (std::sin (offPhase))
                : 0.0f;
            offPhase += 2.0 * juce::MathConstants<double>::pi * 330.0 / sampleRate;
            buffer.setSample (0, i, value);
            buffer.setSample (1, i, value);
        }

        autoOff.processBlock (buffer);
    }

    const bool bypassDisablesAuto = autoOff.getLoopGain() < 0.2f;

    // Response is a macro speed control. At 50 % it reproduces the historical
    // timing, so a fast setting must reach the sustain in much less time than a
    // slow one. Measure the loop gain itself so the result does not depend on
    // the output gate or the shared 60 ms envelope release.
    auto measureReachMs = [&] (float responsePercent, float bloomMs)
    {
        namberry::Feedbacker fx;
        fx.prepare (spec);
        fx.setBypass (false);
        fx.setSensitivityPercent (50.0f);
        fx.setSustain (1.25f);
        fx.setDuck (0.05f);
        fx.setHoldMs (60.0f);
        fx.setBloomMs (bloomMs);
        fx.setResponsePercent (responsePercent);
        fx.setDrive (4.0f);
        fx.setToneHz (3000.0f);
        fx.setMixPercent (100.0f);
        fx.setHoldNote (false);

        juce::AudioBuffer<float> scratch (2, blockSize);
        double reachPhase = 0.0;

        auto render = [&] (bool tone)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const float value = tone
                    ? 0.4f * static_cast<float> (std::sin (reachPhase))
                    : 0.0f;
                reachPhase += 2.0 * juce::MathConstants<double>::pi * 330.0 / sampleRate;
                scratch.setSample (0, i, value);
                scratch.setSample (1, i, value);
            }

            fx.processBlock (scratch);
        };

        // Latch the tracker and arm the automatic path.
        for (int block = 0; block < (int) (0.8 * sampleRate / blockSize); ++block)
            render (true);

        const int maxBlocks = (int) (2.0 * sampleRate / blockSize);
        double elapsedMs = 0.0;

        for (int block = 0; block < maxBlocks; ++block)
        {
            render (false);
            elapsedMs += 1000.0 * blockSize / sampleRate;

            if (fx.getLoopGain() > 1.1f)
                return elapsedMs;
        }

        return elapsedMs;
    };

    const float fastReach = measureReachMs (100.0f, 120.0f);
    const float slowReach = measureReachMs (0.0f, 120.0f);
    const bool responseSpeedsUp = fastReach < 400.0f
                               && fastReach < slowReach * 0.5f;

    // Zero Bloom is an instant jump: it must engage far sooner than a long
    // Bloom ramp at the same (neutral) Response setting.
    const float instantBloom = measureReachMs (50.0f, 0.0f);
    const float softBloom = measureReachMs (50.0f, 500.0f);
    const bool bloomInstant = instantBloom < 400.0f
                           && instantBloom < softBloom * 0.5f;

    const bool latched = latchedHz > 300.0f && latchedHz < 360.0f;
    const bool frozen = std::abs (frozenHz - latchedHz) < 1.0f;
    const bool bloomed = lateRms > 1.0e-3f;
    const bool bounded = peak < 2.0f;
    const bool easedIn = earlyRms < lateRms * 0.5f;
    const bool released = releaseRms < lateRms * 0.1f;

    // Bypass must be an exact passthrough.
    feedbacker.setBypass (true);
    juce::AudioBuffer<float> bypassBuffer (2, blockSize);
    double bypassPhase = 0.0;

    for (int i = 0; i < blockSize; ++i)
    {
        const float value = 0.3f * static_cast<float> (std::sin (bypassPhase));
        bypassPhase += 2.0 * juce::MathConstants<double>::pi * 220.0 / sampleRate;
        bypassBuffer.setSample (0, i, value);
        bypassBuffer.setSample (1, i, value);
    }

    const juce::AudioBuffer<float> bypassInput (bypassBuffer);
    feedbacker.processBlock (bypassBuffer);

    bool bypassOk = true;

    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < blockSize; ++i)
            bypassOk = bypassOk
                    && std::abs (bypassBuffer.getSample (ch, i)
                                 - bypassInput.getSample (ch, i)) < 1.0e-7f;

    const bool passed = finite && latched && frozen && bloomed && bounded
                     && easedIn && released && dryWhilePlaying && bypassOk
                     && holdAudibleWhileBypassed && holdSurvivedBypass
                     && holdOpensWhilePlaying && holdGatedBySensitivity
                     && autoEngagesOnStop && bypassDisablesAuto
                     && responseSpeedsUp && bloomInstant;

    std::cout << "feedbacker latched=" << latchedHz
              << " frozen=" << frozenHz
              << " earlyRms=" << earlyRms
              << " lateRms=" << lateRms
              << " releaseRms=" << releaseRms
              << " peak=" << peak
              << " easeIn=" << (easedIn ? "yes" : "no")
              << " released=" << (released ? "yes" : "no")
              << " cleanWhilePlaying=" << (dryWhilePlaying ? "yes" : "no")
              << " bypass=" << (bypassOk ? "yes" : "no")
              << " holdWhileBypassed=" << (holdAudibleWhileBypassed ? "audible" : "MUTED")
              << " resumedRms=" << resumedRms
              << " holdGainWhilePlaying=" << playingHoldGain
              << " silentHoldGain=" << silentHold.getLoopGain()
              << " autoGainPlay/Stop/Restart=" << autoGainWhilePlaying << "/"
              << autoGainAfterStop << "/" << autoGainAfterRestart
              << " autoOffGain=" << autoOff.getLoopGain()
              << " reachFast/SlowMs=" << fastReach << "/" << slowReach
              << " bloomZero/SoftMs=" << instantBloom << "/" << softBloom
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runCompressorTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 4096;

    namberry::Compressor compressor;
    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sampleRate;
    spec.maximumBlockSize = blockSize;
    spec.numChannels = 2;
    compressor.prepare (spec);
    compressor.setBypass (false);
    compressor.setAttackMs (5.0f);
    compressor.setReleaseMs (120.0f);
    compressor.setThresholdDb (-24.0f);
    compressor.setRatio (8.0f);
    compressor.setMakeupGainDb (0.0f);

    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::MidiBuffer midi;

    auto fillSine = [&] (double startSample)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const float value = 0.8f * static_cast<float> (
                std::sin (2.0 * juce::MathConstants<double>::pi * 220.0
                          * (startSample + i) / sampleRate));
            buffer.setSample (0, i, value);
            buffer.setSample (1, i, value);
        }
    };

    double position = 0.0;

    for (int i = 0; i < 4; ++i, position += blockSize)
    {
        fillSine (position);
        compressor.processBlock (buffer, midi);
    }

    fillSine (position);
    juce::AudioBuffer<float> inputCopy (buffer);
    compressor.processBlock (buffer, midi);

    float inputEnergy = 0.0f;
    float outputEnergy = 0.0f;
    bool finite = true;

    for (int ch = 0; ch < 2; ++ch)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const float in = inputCopy.getSample (ch, i);
            const float out = buffer.getSample (ch, i);
            inputEnergy += in * in;
            outputEnergy += out * out;
            finite = finite && std::isfinite (out);
        }
    }

    const float inputRms = std::sqrt (inputEnergy / (2.0f * blockSize));
    const float outputRms = std::sqrt (outputEnergy / (2.0f * blockSize));
    const bool compressed = outputRms < inputRms * 0.8f && outputRms > 1.0e-4f;

    compressor.setBypass (true);
    fillSine (position + blockSize);
    juce::AudioBuffer<float> bypassInput (buffer);
    compressor.processBlock (buffer, midi);
    const bool bypassOk =
        std::abs (buffer.getSample (0, 0) - bypassInput.getSample (0, 0)) < 1.0e-7f
        && std::abs (buffer.getSample (0, blockSize - 1)
                     - bypassInput.getSample (0, blockSize - 1)) < 1.0e-7f;

    const bool passed = finite && compressed && bypassOk;

    std::cout << "compressor inputRms=" << inputRms
              << " outputRms=" << outputRms
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runPresetTest()
{
    const juce::File presetFile ("/tmp/opencode/namberry-preset-test.namberrypreset");
    presetFile.deleteFile();

    namberry::NAMBerryProcessor source;
    source.setPlayConfigDetails (2, 2, 48000, 512);
    source.prepareToPlay (48000, 512);

    auto& sourceParams = source.getValueTreeState();

    auto setParameter = [&] (const juce::String& id, float normalised)
    {
        if (auto* parameter = sourceParams.getParameter (id))
            parameter->setValueNotifyingHost (normalised);
    };

    auto setCutoff = [&] (const juce::String& id, float seconds)
    {
        if (auto* parameter = sourceParams.getParameter (id))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (seconds));
    };

    auto setLevel = [&] (const juce::String& id, float db)
    {
        if (auto* parameter = sourceParams.getParameter (id))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (db));
    };

    setParameter ("chorusMix", 1.0f);
    setParameter ("chorusStereo", 0.0f);
    setParameter ("delayTone", 0.75f);
    setParameter ("delayFuzz", 0.4f);
    setParameter ("phaserDepth", 0.6f);
    setParameter ("reverbDecay", 0.8f);
    setParameter ("reverbIrBypass", 0.0f);
    setParameter ("reverbIrLeftMix", 0.7f);
    setParameter ("reverbIrRightMix", 0.3f);
    setCutoff ("reverbIrLeftCutoff", 0.8f);
    setCutoff ("reverbIrRightCutoff", 1.5f);
    setLevel ("reverbIrLevel", -3.0f);

    const juce::File ampFile ("/home/elipoli/Downloads/amps/NAMs/1. BASS/DG ADAM/ADAM Clean.nam");
    const juce::File irFile ("/home/elipoli/Downloads/amps/IRs/cab Marshall 1960 celestion G12T75 sm57.wav");
    const bool haveAmp = ampFile.existsAsFile();
    const bool haveIr = irFile.existsAsFile();

    if (haveAmp)
        source.loadNamModel (ampFile);

    if (haveIr)
        source.loadIr (0, irFile);

    const juce::File reverbIrLeftFile = writeTestReverbIr (48000.0, 16,
                                                           "namberry-reverb-ir-test-l.wav");
    const juce::File reverbIrRightFile = writeTestReverbIr (48000.0, 32,
                                                            "namberry-reverb-ir-test-r.wav");
    const bool haveReverbIr = reverbIrLeftFile.existsAsFile()
                           && reverbIrRightFile.existsAsFile()
                           && source.loadReverbIr (0, reverbIrLeftFile)
                           && source.loadReverbIr (1, reverbIrRightFile);

    const bool saved = source.savePreset (presetFile);

    namberry::NAMBerryProcessor restored;
    restored.setPlayConfigDetails (2, 2, 48000, 512);
    restored.prepareToPlay (48000, 512);

    const bool loaded = saved && restored.loadPreset (presetFile);
    auto& restoredParams = restored.getValueTreeState();

    const float chorusMix = restoredParams.getRawParameterValue ("chorusMix")->load();
    const float chorusStereo =
        restoredParams.getRawParameterValue ("chorusStereo")->load();
    const float delayTone =
        restoredParams.getRawParameterValue ("delayTone")->load();
    const float delayFuzz =
        restoredParams.getRawParameterValue ("delayFuzz")->load();
    const float phaserDepth = restoredParams.getRawParameterValue ("phaserDepth")->load();
    const float reverbDecay = restoredParams.getRawParameterValue ("reverbDecay")->load();
    const float reverbIrBypass =
        restoredParams.getRawParameterValue ("reverbIrBypass")->load();
    const float reverbIrLeftMix =
        restoredParams.getRawParameterValue ("reverbIrLeftMix")->load();
    const float reverbIrRightMix =
        restoredParams.getRawParameterValue ("reverbIrRightMix")->load();
    const float reverbIrLeftCutoff =
        restoredParams.getRawParameterValue ("reverbIrLeftCutoff")->load();
    const float reverbIrRightCutoff =
        restoredParams.getRawParameterValue ("reverbIrRightCutoff")->load();
    const float reverbIrLevel =
        restoredParams.getRawParameterValue ("reverbIrLevel")->load();

    auto* reverbIrLoader = restored.getReverbIrLoader();
    const bool reverbIrRestored = ! haveReverbIr
        || (reverbIrLoader != nullptr
            && reverbIrLoader->getLoadedFile (0) == reverbIrLeftFile
            && reverbIrLoader->getLoadedFile (1) == reverbIrRightFile);

    const bool filesOk = (! haveAmp || restored.getNamModel()->hasModel())
                      && (! haveIr || restored.getIrLoader()->isSlotLoaded (0))
                      && reverbIrRestored;

    const bool passed = loaded && filesOk
                     && std::abs (chorusMix - 100.0f) < 0.01f
                     && chorusStereo < 0.5f
                     && std::abs (delayTone - 50.0f) < 0.01f
                     && std::abs (delayFuzz - 40.0f) < 0.01f
                     && std::abs (phaserDepth - 60.0f) < 0.01f
                     && std::abs (reverbDecay - 0.8f) < 0.01f
                     && reverbIrBypass < 0.5f
                     && std::abs (reverbIrLeftMix - 0.7f) < 0.01f
                     && std::abs (reverbIrRightMix - 0.3f) < 0.01f
                     && std::abs (reverbIrLeftCutoff - 0.8f) < 0.01f
                     && std::abs (reverbIrRightCutoff - 1.5f) < 0.01f
                     && std::abs (reverbIrLevel + 3.0f) < 0.01f;

    presetFile.deleteFile();

    std::cout << "preset saved=" << saved
              << " loaded=" << loaded
              << " files=" << filesOk
              << " chorusMix=" << chorusMix
              << " chorusStereo=" << chorusStereo
              << " delayTone=" << delayTone << "/" << delayFuzz
              << " phaserDepth=" << phaserDepth
              << " reverbDecay=" << reverbDecay
              << " reverbIrBypass=" << reverbIrBypass
              << " reverbIrL=" << reverbIrLeftMix
              << " reverbIrR=" << reverbIrRightMix
              << " cutoff=" << reverbIrLeftCutoff << "/" << reverbIrRightCutoff
              << " level=" << reverbIrLevel
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runSpectrumTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr float amplitude = 0.5f;
    constexpr double toneHz = 1000.0;

    namberry::SignalSpectrum spectrum;
    spectrum.prepare (sampleRate);

    juce::AudioBuffer<float> buffer (2, 512);
    double phase = 0.0;

    for (int block = 0; block < 200; ++block)
    {
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto sample = amplitude * (float) std::sin (phase);
            phase += 2.0 * juce::MathConstants<double>::pi * toneHz / sampleRate;
            buffer.setSample (0, i, sample);
            buffer.setSample (1, i, sample);
        }

        spectrum.pushBlock (buffer);
        spectrum.update();
    }

    int peakBin = 1;
    float peakDb = -200.0f;

    for (int bin = 1; bin < spectrum.getNumBins(); ++bin)
    {
        const auto db = spectrum.getBinDecibels (bin);

        if (db > peakDb)
        {
            peakDb = db;
            peakBin = bin;
        }
    }

    const auto peakHz = spectrum.getBinFrequency (peakBin);
    const bool toneOk = std::abs (peakHz - (float) toneHz) <= 30.0f
                        && peakDb > -9.0f && peakDb < -3.0f
                        && spectrum.hasSignal();

    // Feed silence; the meter release must bring the trace down.
    buffer.clear();

    for (int block = 0; block < 400; ++block)
    {
        spectrum.pushBlock (buffer);
        spectrum.update();
    }

    float silentDb = -200.0f;
    for (int bin = 1; bin < spectrum.getNumBins(); ++bin)
        silentDb = juce::jmax (silentDb, spectrum.getBinDecibels (bin));

    const bool silenceOk = silentDb < -70.0f && ! spectrum.hasSignal();

    // The processor tap must see the post-EQ signal at its real level.
    namberry::NAMBerryProcessor processor;
    processor.setPlayConfigDetails (2, 2, 48000, 512);
    processor.prepareToPlay (48000.0, 512);

    auto& processorParams = processor.getValueTreeState();
    auto setProcessorParam = [&processorParams] (const char* id, float value)
    {
        if (auto* parameter = processorParams.getParameter (id))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    };
    setProcessorParam ("postEqBypass", 0.0f);
    setProcessorParam ("postEqBand4On", 1.0f);
    setProcessorParam ("postEqBand4Freq", 1000.0f);
    setProcessorParam ("postEqBand4Gain", 9.0f);

    juce::MidiBuffer midi;
    double tonePhase = 0.0;

    for (int block = 0; block < 200; ++block)
    {
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto sample = 0.2f * (float) std::sin (tonePhase);
            tonePhase += 2.0 * juce::MathConstants<double>::pi * toneHz / sampleRate;
            buffer.setSample (0, i, sample);
            buffer.setSample (1, i, sample);
        }

        processor.processBlock (buffer, midi);
        processor.getPreEqSpectrum().update();
        processor.getPostEqSpectrum().update();
    }

    auto getPeak = [] (const namberry::SignalSpectrum& tap)
    {
        int tapPeakBin = 1;
        float tapPeakDb = -200.0f;

        for (int bin = 1; bin < tap.getNumBins(); ++bin)
            if (const auto db = tap.getBinDecibels (bin); db > tapPeakDb)
            {
                tapPeakDb = db;
                tapPeakBin = bin;
            }

        return std::pair<float, float> { tap.getBinFrequency (tapPeakBin), tapPeakDb };
    };

    auto& preTap = processor.getPreEqSpectrum();
    auto& postTap = processor.getPostEqSpectrum();
    preTap.update();
    postTap.update();
    const auto [preTapHz, preTapDb] = getPeak (preTap);
    const auto [postTapHz, postTapDb] = getPeak (postTap);
    const bool preTapOk = std::abs (preTapHz - (float) toneHz) <= 30.0f
                          && preTapDb > -35.0f && preTapDb < -6.0f;
    const bool postTapOk = std::abs (postTapHz - (float) toneHz) <= 30.0f
                           && postTapDb > preTapDb + 2.0f;

    std::cout << "peakHz=" << peakHz << " peakDb=" << peakDb
              << " silentDb=" << silentDb
              << " bins=" << spectrum.getNumBins()
              << " preEQ=" << preTapHz << "Hz/" << preTapDb << "dB"
              << " postEQ=" << postTapHz << "Hz/" << postTapDb << "dB"
              << " " << ((toneOk && silenceOk && preTapOk && postTapOk) ? "PASS" : "FAIL")
              << "\n";

    return (toneOk && silenceOk && preTapOk && postTapOk) ? 0 : 2;
}

int runPostEqTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr float inputRms = 0.2f / 1.41421356f;

    auto render = [] (double frequency, const namberry::PostAmpEQ::Settings& settings,
                      bool bypassed = false) -> float
    {
        constexpr double sr = 48000.0;
        constexpr int bs = 512;
        constexpr int numBlocks = 16;
        constexpr float amplitude = 0.2f;

        namberry::PostAmpEQ eq (settings);

        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sr;
        spec.maximumBlockSize = (juce::uint32) bs;
        spec.numChannels = 2;
        eq.prepare (spec);
        eq.setBypass (bypassed);

        juce::AudioBuffer<float> buffer (2, bs);
        juce::MidiBuffer midi;
        double phase = 0.0;
        float sum = 0.0f;
        int counted = 0;

        for (int block = 0; block < numBlocks; ++block)
        {
            for (int i = 0; i < bs; ++i)
            {
                const auto sample = amplitude * (float) std::sin (phase);
                phase += 2.0 * juce::MathConstants<double>::pi * frequency / sr;
                buffer.setSample (0, i, sample);
                buffer.setSample (1, i, sample);
            }

            eq.processBlock (buffer, midi);

            if (block >= numBlocks - 4)
            {
                for (int i = 0; i < bs; ++i)
                {
                    sum += buffer.getSample (0, i) * buffer.getSample (0, i);
                    ++counted;
                }
            }
        }

        return std::sqrt (sum / (float) juce::jmax (1, counted));
    };

    auto gainDb = [] (float value, float reference)
    {
        return 20.0f * std::log10 (juce::jmax (1.0e-9f, value)
                                   / juce::jmax (1.0e-9f, reference));
    };

    const namberry::PostAmpEQ::Settings flat;
    auto boosted = flat;
    boosted.bands[4].gainDb = 12.0f;
    boosted.bands[4].q = 3.0f;

    auto cut = flat;
    cut.bands[4].gainDb = -12.0f;
    cut.bands[4].q = 3.0f;

    const auto flat1k = render (1000.0, flat);
    const auto boosted1k = render (1000.0, boosted);
    const auto cut1k = render (1000.0, cut);
    const auto flat100 = render (100.0, flat);
    const auto boosted100 = render (100.0, boosted);

    const auto boostGain = gainDb (boosted1k, flat1k);
    const auto cutGain = gainDb (cut1k, flat1k);
    const auto distantGain = gainDb (boosted100, flat100);

    // Disabling a band must leave its gain setting intact while removing it
    // from both the audio path and the response curve.
    auto disabledBand = boosted;
    disabledBand.bands[4].enabled = false;
    const auto disabled1k = render (1000.0, disabledBand);
    const auto disabledResponse = namberry::PostAmpEQ::getResponseDb (
        disabledBand, sampleRate, 1000.0);
    const bool disabledOk = std::abs (gainDb (disabled1k, flat1k)) < 0.5f
                         && std::abs (disabledResponse) < 0.5f
                         && std::abs (disabledBand.bands[4].gainDb - 12.0f) < 0.01f;

    // A disabled pass filter is flat even when its cutoff is set, and the
    // slope choice must get progressively steeper.
    auto disabledHighPass = flat;
    disabledHighPass.highPassFrequency = 500.0f;
    disabledHighPass.highPassEnabled = false;
    const auto disabledHighPassResponse = namberry::PostAmpEQ::getResponseDb (
        disabledHighPass, sampleRate, 100.0);
    const bool disabledPassOk = std::abs (disabledHighPassResponse) < 0.1f;

    auto highPass12 = flat;
    highPass12.highPassFrequency = 500.0f;
    highPass12.highPassEnabled = true;
    highPass12.highPassSlopeDbPerOct = 12;

    auto highPass24 = highPass12;
    highPass24.highPassSlopeDbPerOct = 24;

    auto highPass48 = highPass12;
    highPass48.highPassSlopeDbPerOct = 48;

    const auto slope12 = namberry::PostAmpEQ::getResponseDb (
        highPass12, sampleRate, 250.0);
    const auto slope24 = namberry::PostAmpEQ::getResponseDb (
        highPass24, sampleRate, 250.0);
    const auto slope48 = namberry::PostAmpEQ::getResponseDb (
        highPass48, sampleRate, 250.0);

    const bool slopeOk = slope12 < -6.0f
                      && slope24 < slope12 - 6.0f
                      && slope48 < slope24 - 6.0f;

    auto highPassed = flat;
    highPassed.highPassFrequency = 500.0f;
    highPassed.highPassQ = 0.707f;
    highPassed.highPassEnabled = true;
    highPassed.highPassSlopeDbPerOct = 12;

    auto lowPassed = flat;
    lowPassed.lowPassFrequency = 2000.0f;
    lowPassed.lowPassQ = 0.707f;
    lowPassed.lowPassEnabled = true;
    lowPassed.lowPassSlopeDbPerOct = 12;

    const auto highPassRatio = render (100.0, highPassed) / juce::jmax (1.0e-9f, render (100.0, flat));
    const auto lowPassRatio = render (10000.0, lowPassed) / juce::jmax (1.0e-9f, render (10000.0, flat));
    const auto bypassed1k = render (1000.0, boosted, true);

    const auto responseAt1k = namberry::PostAmpEQ::getResponseDb (boosted, sampleRate, 1000.0);
    const auto responseAt100 = namberry::PostAmpEQ::getResponseDb (boosted, sampleRate, 100.0);

    // The curve type belongs to each band, not its position in the array.
    auto lowPassBand = flat;
    lowPassBand.bands[0].frequency = 200.0f;
    lowPassBand.bands[0].gainDb = 12.0f;

    auto sameBandAsHighPass = lowPassBand;
    sameBandAsHighPass.bands[0].type = namberry::PostAmpEQ::BandType::HighPass;

    const auto lowPassAt50 = namberry::PostAmpEQ::getResponseDb (lowPassBand, sampleRate, 50.0);
    const auto lowPassAt5k = namberry::PostAmpEQ::getResponseDb (lowPassBand, sampleRate, 5000.0);
    const auto highPassAt50 = namberry::PostAmpEQ::getResponseDb (
        sameBandAsHighPass, sampleRate, 50.0);
    const auto highPassAt5k = namberry::PostAmpEQ::getResponseDb (
        sameBandAsHighPass, sampleRate, 5000.0);

    const auto renderedLowPass = gainDb (render (50.0, lowPassBand),
                                         render (50.0, flat));
    const auto renderedHighPass = gainDb (render (50.0, sameBandAsHighPass),
                                          render (50.0, flat));

    const bool boostOk = std::abs (boostGain - 12.0f) < 1.2f;
    const bool cutOk = std::abs (cutGain + 12.0f) < 1.2f;
    const bool isolationOk = std::abs (distantGain) < 1.0f;
    const bool hpfOk = highPassRatio < 0.20f;
    const bool lpfOk = lowPassRatio < 0.20f;
    const bool bypassOk = std::abs (bypassed1k - inputRms) < inputRms * 0.002f;
    const bool responseOk = std::abs (responseAt1k - 12.0f) < 1.0f
                         && std::abs (responseAt100) < 1.0f;
    const bool typeResponseOk = lowPassAt50 > 8.0f
                             && std::abs (lowPassAt5k) < 1.5f
                             && std::abs (highPassAt50) < 2.0f
                             && highPassAt5k > 8.0f;
    const bool typeAudioOk = std::abs (renderedLowPass - lowPassAt50) < 2.0f
                          && std::abs (renderedHighPass - highPassAt50) < 2.0f;

    const bool passed = boostOk && cutOk && isolationOk && hpfOk && lpfOk
                     && bypassOk && responseOk && typeResponseOk && typeAudioOk
                     && disabledOk && disabledPassOk && slopeOk;

    std::cout << "postEq boost=" << boostGain << " dB"
              << " cut=" << cutGain << " dB"
              << " distant=" << distantGain << " dB"
              << " hpfRatio=" << highPassRatio
              << " lpfRatio=" << lowPassRatio
              << " bypass=" << bypassed1k
              << " response1k=" << responseAt1k
              << " response100=" << responseAt100
              << " disabled=" << disabledResponse
              << " disabledHp=" << disabledHighPassResponse
              << " slope=" << slope12 << "/" << slope24 << "/" << slope48
              << " lowPass50=" << lowPassAt50
              << " highPass50=" << highPassAt50
              << " renderedLowPass=" << renderedLowPass
              << " renderedHighPass=" << renderedHighPass
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runPostEqStateMigrationTest()
{
    namberry::NAMBerryProcessor processor;
    auto state = processor.getValueTreeState().copyState();
    state.setProperty ("fxVersion", 4, nullptr);

    auto isNewPostEqId = [] (const juce::String& id)
    {
        return id.startsWith ("postEqBand")
            || id == "postEqHpfQ"
            || id == "postEqLpfQ"
            || id == "postEqHpfOn"
            || id == "postEqLpfOn"
            || id == "postEqHpfSlope"
            || id == "postEqLpfSlope";
    };

    for (int i = state.getNumChildren(); --i >= 0;)
        if (isNewPostEqId (state.getChild (i).getProperty ("id").toString()))
            state.removeChild (i, nullptr);

    auto addParameter = [&state] (const juce::String& id, float value)
    {
        juce::ValueTree parameter ("PARAM");
        parameter.setProperty ("id", id, nullptr);
        parameter.setProperty ("value", value, nullptr);
        state.appendChild (parameter, nullptr);
    };

    addParameter ("postEqFreq0", 120.0f);
    addParameter ("postEqGain0", 3.0f);
    addParameter ("postEqQ0", 0.8f);
    addParameter ("postEqFreq1", 900.0f);
    addParameter ("postEqGain1", -2.0f);
    addParameter ("postEqQ1", 1.4f);
    addParameter ("postEqFreq2", 6500.0f);
    addParameter ("postEqGain2", 5.0f);
    addParameter ("postEqQ2", 0.9f);
    addParameter ("postEqHpfFreq", 80.0f);
    addParameter ("postEqLpfFreq", 12000.0f);

    std::unique_ptr<juce::XmlElement> xml (state.createXml());
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary (*xml, block);
    processor.setStateInformation (block.getData(), static_cast<int> (block.getSize()));

    auto& parameters = processor.getValueTreeState();
    auto value = [&parameters] (const juce::String& id)
    {
        auto* parameter = parameters.getRawParameterValue (id);
        return parameter != nullptr ? parameter->load() : -9999.0f;
    };

    const bool lowShelfOk = std::abs (value ("postEqBand0Freq") - 120.0f) < 0.01f
                         && std::abs (value ("postEqBand0Gain") - 3.0f) < 0.01f
                         && std::abs (value ("postEqBand0Q") - 0.8f) < 0.01f;
    const bool midOk = std::abs (value ("postEqBand1Freq") - 900.0f) < 0.01f
                    && std::abs (value ("postEqBand1Gain") + 2.0f) < 0.01f
                    && std::abs (value ("postEqBand1Q") - 1.4f) < 0.01f;
    const bool highShelfOk = std::abs (value ("postEqBand7Freq") - 6500.0f) < 0.01f
                          && std::abs (value ("postEqBand7Gain") - 5.0f) < 0.01f
                          && std::abs (value ("postEqBand7Q") - 0.9f) < 0.01f;
    const bool passFiltersOk = std::abs (value ("postEqHpfFreq") - 80.0f) < 0.01f
                            && std::abs (value ("postEqLpfFreq") - 12000.0f) < 0.01f
                            && std::abs (value ("postEqHpfQ") - 0.707f) < 0.01f
                            && std::abs (value ("postEqLpfQ") - 0.707f) < 0.01f;
    const bool passSwitchesOk = value ("postEqHpfOn") < 0.5f
                             && value ("postEqLpfOn") < 0.5f
                             && std::abs (value ("postEqHpfSlope") - 1.0f) < 0.01f
                             && std::abs (value ("postEqLpfSlope") - 1.0f) < 0.01f;
    const bool defaultsOk = std::abs (value ("postEqBand3Freq") - 500.0f) < 0.01f
                         && std::abs (value ("postEqBand3Gain")) < 0.01f;
    const bool typesOk =
        std::abs (value ("postEqBand0Type")
                  - static_cast<float> (namberry::PostAmpEQ::bandTypeToInt (
                      namberry::PostAmpEQ::BandType::LowPass))) < 0.01f
        && std::abs (value ("postEqBand1Type")
                     - static_cast<float> (namberry::PostAmpEQ::bandTypeToInt (
                         namberry::PostAmpEQ::BandType::Band))) < 0.01f
        && std::abs (value ("postEqBand7Type")
                     - static_cast<float> (namberry::PostAmpEQ::bandTypeToInt (
                         namberry::PostAmpEQ::BandType::HighPass))) < 0.01f;

    auto legacyRemoved = [&processor]()
    {
        const auto current = processor.getValueTreeState().copyState();

        for (int i = 0; i < current.getNumChildren(); ++i)
        {
            const auto id = current.getChild (i).getProperty ("id").toString();

            if (id.startsWith ("postEqFreq")
                || id.startsWith ("postEqGain")
                || id == "postEqQ0" || id == "postEqQ1" || id == "postEqQ2")
                return false;
        }

        return true;
    };

    // A version-5 project has the eight bands but no per-band type yet.
    auto v5State = parameters.copyState();
    v5State.setProperty ("fxVersion", 5, nullptr);

    for (int i = v5State.getNumChildren(); --i >= 0;)
    {
        const auto id = v5State.getChild (i).getProperty ("id").toString();

        if (id.startsWith ("postEqBand") && id.endsWith ("Type"))
            v5State.removeChild (i, nullptr);
    }

    xml = v5State.createXml();
    juce::MemoryBlock v5Block;
    juce::AudioProcessor::copyXmlToBinary (*xml, v5Block);
    processor.setStateInformation (v5Block.getData(), static_cast<int> (v5Block.getSize()));

    bool v5TypesOk = true;

    for (int band = 0; band < namberry::PostAmpEQ::kNumBands; ++band)
    {
        const auto expectedType = band == 0
            ? namberry::PostAmpEQ::BandType::LowPass
            : (band == namberry::PostAmpEQ::kNumBands - 1
                   ? namberry::PostAmpEQ::BandType::HighPass
                   : namberry::PostAmpEQ::BandType::Band);
        const auto id = "postEqBand" + juce::String (band) + "Type";

        if (std::abs (value (id) - static_cast<float> (
                namberry::PostAmpEQ::bandTypeToInt (expectedType))) > 0.01f)
            v5TypesOk = false;
    }

    const bool v5GainOk = std::abs (value ("postEqBand1Gain") + 2.0f) < 0.01f;

    bool enabledOk = true;

    for (int band = 0; band < namberry::PostAmpEQ::kNumBands; ++band)
    {
        if (value ("postEqBand" + juce::String (band) + "On") < 0.5f)
            enabledOk = false;
    }

    const bool passed = lowShelfOk && midOk && highShelfOk && passFiltersOk
                     && passSwitchesOk && defaultsOk && typesOk && legacyRemoved()
                     && v5TypesOk && v5GainOk && enabledOk;

    std::cout << "postEq migration lowShelf=" << (lowShelfOk ? "ok" : "bad")
              << " mid=" << (midOk ? "ok" : "bad")
              << " highShelf=" << (highShelfOk ? "ok" : "bad")
              << " passFilters=" << (passFiltersOk ? "ok" : "bad")
              << " passSwitches=" << (passSwitchesOk ? "ok" : "bad")
              << " defaults=" << (defaultsOk ? "ok" : "bad")
              << " types=" << (typesOk ? "ok" : "bad")
              << " enabled=" << (enabledOk ? "ok" : "bad")
              << " v5Types=" << (v5TypesOk ? "ok" : "bad")
              << " v5Gain=" << (v5GainOk ? "ok" : "bad")
              << " legacyRemoved=" << (legacyRemoved() ? "yes" : "no")
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runPersistenceTest()
{
    const juce::File namRoot ("/home/elipoli/Downloads/amps/NAMs");
    const juce::File model ("/home/elipoli/Downloads/amps/NAMs/1. BASS/DG ADAM/ADAM Clean.nam");
    const juce::File pedal ("/home/elipoli/Downloads/amps/NAMs/PEDALS/Dirty-Tree.nam");
    const juce::File ir ("/home/elipoli/Downloads/amps/IRs/cab Marshall 1960 celestion G12T75 sm57.wav");
    const juce::File ir2 ("/home/elipoli/Downloads/amps/IRs/Matchless 2x12 G12H30 sm57.wav");

    if (! namRoot.isDirectory() || ! model.existsAsFile() || ! pedal.existsAsFile()
        || ! ir.existsAsFile() || ! ir2.existsAsFile())
    {
        std::cout << "persistence test SKIP: test files not found\n";
        return 0;
    }

    {
        namberry::NAMBerryProcessor processor;
        processor.setPlayConfigDetails (2, 2, 48000, 512);
        processor.prepareToPlay (48000, 512);
        processor.setNamDirectory (namRoot);
        processor.setPedalDirectory (pedal.getParentDirectory());
        processor.setIrDirectory (ir.getParentDirectory());
        processor.loadNamModel (model);
        processor.loadNamPedalModel (pedal);
        processor.loadIr (0, ir);
        processor.loadIr (1, ir2);
    }

    namberry::NAMBerryProcessor restored;
    restored.setPlayConfigDetails (2, 2, 48000, 512);
    restored.prepareToPlay (48000, 512);

    const bool ampLoaded = restored.getNamModel()->hasModel();
    const bool pedalLoaded = restored.getNamPedal()->hasModel();
    const bool irLoaded = restored.getIrLoader()->isSlotLoaded (0);
    const bool ir2Loaded = restored.getIrLoader()->isSlotLoaded (1);
    const bool namRootOk = restored.getNamDirectory() == namRoot;
    const bool pedalRootOk = restored.getPedalDirectory() == pedal.getParentDirectory();
    const bool irRootOk = restored.getIrDirectory() == ir.getParentDirectory();

    std::cout << "restored amp=" << ampLoaded
              << " (" << restored.getNamModel()->getLoadedFileName() << ")"
              << " pedal=" << pedalLoaded
              << " (" << restored.getNamPedal()->getLoadedFileName() << ")"
              << " ir0=" << irLoaded
              << " (" << restored.getIrLoader()->getLoadedFileName (0) << ")"
              << " ir1=" << ir2Loaded
              << " (" << restored.getIrLoader()->getLoadedFileName (1) << ")"
              << " ampRoot=" << namRootOk
              << " pedalRoot=" << pedalRootOk
              << " irRoot=" << irRootOk << "\n";

    const bool passed = ampLoaded && pedalLoaded && irLoaded && ir2Loaded
                     && namRootOk && pedalRootOk && irRootOk;
    std::cout << (passed ? "PASS" : "FAIL") << "\n";
    return passed ? 0 : 2;
}

// MIDI CC parameter control: learn, apply, remap, unmap and persistence.
int runMidiTest()
{
    // The message manager must exist before the first triggerAsyncUpdate()
    // (see runAcousticAutoOffTest).
    juce::MessageManager::getInstance();

    // Scratch settings: the learn path persists mappings, and this test must
    // never touch the user's real NAMBerry.settings (AGENTS.md §11).
    const juce::File scratchSettings ("/tmp/opencode/namberry-midi-test.settings");
    scratchSettings.getParentDirectory().createDirectory();
    scratchSettings.deleteFile();
#if JUCE_WINDOWS
    _putenv_s ("NAMBERRY_SETTINGS_FILE", scratchSettings.getFullPathName().toRawUTF8());
#else
    setenv ("NAMBERRY_SETTINGS_FILE", scratchSettings.getFullPathName().toRawUTF8(), 1);
#endif

    namberry::NAMBerryProcessor processor;
    processor.setPlayConfigDetails (2, 2, 48000.0, 512);
    processor.prepareToPlay (48000.0, 512);

    auto& map = processor.getMidiControlMap();
    auto& params = processor.getValueTreeState();

    auto normalised = [&params] (const char* id) -> float
    {
        return params.getParameter (id)->getValue();
    };

    // One CC through the full processor, then a short message pump so a
    // parked learn binding reaches handleAsyncUpdate().
    auto sendCc = [&processor] (int cc, int value)
    {
        juce::AudioBuffer<float> buffer (2, 256);
        buffer.clear();
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::controllerEvent (1, cc, value), 0);
        processor.processBlock (buffer, midi);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
    };

    bool accepts = processor.acceptsMidi();

    // An unmapped CC must not move anything.
    const float rateBefore = normalised ("chorusRate");
    sendCc (7, 100);
    const bool unmappedIdle = juce::approximatelyEqual (normalised ("chorusRate"), rateBefore);

    // Learn: the first CC after armLearn binds and applies immediately. The
    // expected value goes through the parameter's own conversion because
    // convertFrom0to1() snaps to the parameter's interval.
    auto* rateParam = params.getParameter ("chorusRate");
    const float expectedRate = rateParam->convertTo0to1 (
        rateParam->convertFrom0to1 (100.0f / 127.0f));

    map.armLearn ("chorusRate");
    const bool armed = map.isLearning();
    sendCc (7, 100);
    const bool learned = map.getMappedCc ("chorusRate") == 7
                      && ! map.isLearning()
                      && juce::approximatelyEqual (normalised ("chorusRate"), expectedRate);

    // A mapped CC drives the parameter 0-127 onto its normalised range.
    sendCc (7, 127);
    const bool high = std::abs (normalised ("chorusRate") - 1.0f) < 1.0e-5f;
    sendCc (7, 0);
    const bool low = normalised ("chorusRate") < 1.0e-5f;

    // Bool parameters respond too (>= 64 is on).
    map.armLearn ("delayPingPong");
    sendCc (9, 127);
    const bool boolOn = normalised ("delayPingPong") > 0.99f;
    sendCc (9, 0);
    const bool boolOff = normalised ("delayPingPong") < 0.01f;
    map.unmapParameter ("delayPingPong");

    // Re-learning another parameter to the same CC moves the binding.
    map.armLearn ("delayMix");
    sendCc (7, 64);
    const float rateFrozen = normalised ("chorusRate");
    sendCc (7, 0);
    const bool rebound = map.getMappedCc ("delayMix") == 7
                      && map.getMappedCc ("chorusRate") == -1
                      && juce::approximatelyEqual (normalised ("chorusRate"), rateFrozen);

    // Unmapping silences the CC again.
    map.unmapParameter ("delayMix");
    const float mixFrozen = normalised ("delayMix");
    sendCc (7, 32);
    const bool unmapped = map.getMappedCc ("delayMix") == -1
                       && juce::approximatelyEqual (normalised ("delayMix"), mixFrozen);

    // Cancel Learn discards the armed target; a bogus target is a no-op.
    map.armLearn ("delayTimeMs");
    map.cancelLearn();
    sendCc (11, 64);
    map.armLearn ("noSuchParameter");
    sendCc (11, 65);
    const bool cancelled = map.getMappedCc ("delayTimeMs") == -1
                        && ! map.isLearning();

    // Two live mappings for the serialization and persistence checks.
    map.armLearn ("masterOutput");
    sendCc (11, 90);
    map.armLearn ("roomAmount");
    sendCc (12, 30);
    const auto serialized = map.toString();

    const bool persisted = scratchSettings.loadFileAsString().contains ("masterOutput");

    // Round-trip through a fresh map.
    namberry::MidiControlMap restored;
    restored.setParameterLookup ([&params] (const juce::String& id)
                                 { return params.getParameter (id); });
    restored.fromString (serialized);
    const bool roundTrip = restored.getMappedCc ("masterOutput") == 11
                        && restored.getMappedCc ("roomAmount") == 12
                        && restored.toString() == serialized;

    // Clear All empties the table and the persisted settings.
    map.clearAll();
    const bool cleared = map.getNumMappings() == 0
                      && map.toString().isEmpty()
                      && ! scratchSettings.loadFileAsString().contains ("masterOutput");

    const bool passed = accepts && unmappedIdle && armed && learned && high && low
                     && boolOn && boolOff && rebound && unmapped && cancelled
                     && persisted && roundTrip && cleared;

    std::cout << "midi accepts=" << accepts
              << " unmappedIdle=" << unmappedIdle
              << " armed=" << armed
              << " learned=" << learned
              << " high=" << high
              << " low=" << low
              << " boolOn=" << boolOn
              << " boolOff=" << boolOff
              << " rebound=" << rebound
              << " unmapped=" << unmapped
              << " cancelled=" << cancelled
              << " persisted=" << persisted
              << " roundTrip=" << roundTrip
              << " cleared=" << cleared
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runWahBoostTest()
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    constexpr int blocks = 12;

    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sampleRate;
    spec.maximumBlockSize = blockSize;
    spec.numChannels = 2;

    auto render = [&] (auto& module, float frequency, float amplitude = 0.25f)
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        double phase = 0.0;
        double sum = 0.0;
        int count = 0;
        bool finite = true;

        for (int block = 0; block < blocks; ++block)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const float s = amplitude * static_cast<float> (std::sin (phase));
                phase += 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;
                buffer.setSample (0, i, s);
                buffer.setSample (1, i, s);
            }

            module.processBlock (buffer);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < blockSize; ++i)
                {
                    const float x = buffer.getSample (ch, i);
                    finite = finite && std::isfinite (x);
                    sum += static_cast<double> (x) * x;
                    ++count;
                }
        }

        return std::pair<bool, float> {
            finite, count > 0 ? static_cast<float> (std::sqrt (sum / count)) : 0.0f };
    };

    // Manual wah: a low rocker position should cut a 400 Hz tone much more than
    // a high position.
    namberry::ManualWah wah;
    wah.prepare (spec);
    wah.setBypass (false);
    wah.setQ (6.0f);
    wah.setMix (100.0f);

    wah.setPosition (0.0f);
    wah.reset();
    const auto wahLow = render (wah, 400.0f);

    wah.setPosition (100.0f);
    wah.reset();
    const auto wahHigh = render (wah, 400.0f);

    const bool wahOk = wahLow.first && wahHigh.first
                    && wahHigh.second > wahLow.second * 1.5f;

    // Auto-wah: the LFO sweep must keep the output finite and audible.
    namberry::AutoWah autoWah;
    autoWah.prepare (spec);
    autoWah.setBypass (false);
    autoWah.setRate (5.0f);
    autoWah.setDepth (100.0f);
    autoWah.setFreq (700.0f);
    autoWah.setQ (6.0f);
    autoWah.setMix (100.0f);
    autoWah.setWaveformSine (false);
    const auto autoWahResult = render (autoWah, 700.0f);
    const bool autoWahOk = autoWahResult.first && autoWahResult.second > 1.0e-4f;

    // Envelope filter: a louder input should push the cutoff further.
    namberry::EnvelopeFilter envFilter;
    envFilter.prepare (spec);
    envFilter.setBypass (false);
    envFilter.setSensitivity (100.0f);
    envFilter.setDepth (100.0f);
    envFilter.setFreq (200.0f);
    envFilter.setQ (6.0f);
    envFilter.setAttackMs (5.0f);
    envFilter.setReleaseMs (100.0f);
    envFilter.setUpMode (true);
    envFilter.setMix (100.0f);
    const auto envResult = render (envFilter, 300.0f);
    const bool envOk = envResult.first && envResult.second > 1.0e-4f;

    // Clean boost: +6 dB should roughly double the level, and bypass restores
    // the input exactly.
    namberry::CleanBoost boost;
    boost.prepare (spec);
    boost.setLevelDb (6.0f);
    boost.setBypass (false);
    const auto boosted = render (boost, 220.0f);

    boost.setBypass (true);
    const auto bypassed = render (boost, 220.0f);

    const bool boostOk = boosted.first && bypassed.first
                      && boosted.second > bypassed.second * 1.8f;

    // IR polarity: flipping the slot must invert the convolution output.
    const auto irFile = writeTestReverbIr (sampleRate, 0, "namberry-polarity-ir.wav");

    auto renderIr = [&] (bool invert)
    {
        namberry::IrLoader loader;
        loader.prepare (spec);
        loader.loadIr (0, irFile);
        loader.prepare (spec);
        loader.setBlend (0.0f);
        loader.setSlotInvert (0, invert);
        loader.reset();

        juce::AudioBuffer<float> buffer (2, 256);
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);
        buffer.setSample (1, 0, 1.0f);

        juce::MidiBuffer midi;
        loader.processBlock (buffer, midi);
        return buffer;
    };

    const auto normal = renderIr (false);
    const auto inverted = renderIr (true);

    double dot = 0.0;
    for (int i = 0; i < normal.getNumSamples(); ++i)
        dot += static_cast<double> (normal.getSample (0, i))
             * inverted.getSample (0, i);

    const bool invertOk = dot < 0.0;

    const bool passed = wahOk && autoWahOk && envOk && boostOk && invertOk;

    std::cout << "wah low=" << wahLow.second << " high=" << wahHigh.second
              << " autoWah=" << autoWahResult.second
              << " env=" << envResult.second
              << " boost=" << boosted.second << "/" << bypassed.second
              << " irDot=" << dot
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

int runTabBypassTest()
{
    // Scratch settings: constructing the processor must not touch the user's
    // real NAMBerry.settings (AGENTS.md §11).
    const juce::File scratchSettings ("/tmp/opencode/namberry-tab-bypass.settings");
    scratchSettings.getParentDirectory().createDirectory();
    scratchSettings.deleteFile();
#if JUCE_WINDOWS
    _putenv_s ("NAMBERRY_SETTINGS_FILE", scratchSettings.getFullPathName().toRawUTF8());
#else
    setenv ("NAMBERRY_SETTINGS_FILE", scratchSettings.getFullPathName().toRawUTF8(), 1);
#endif

    namberry::NAMBerryProcessor processor;
    processor.setPlayConfigDetails (2, 2, 48000.0, 512);
    processor.prepareToPlay (48000.0, 512);

    auto& params = processor.getValueTreeState();

    auto setParam = [&params] (const char* id, float normalised)
    {
        if (auto* parameter = params.getParameter (id))
            parameter->setValueNotifyingHost (normalised);
    };

    auto setFloat = [&params] (const char* id, float value)
    {
        if (auto* parameter = params.getParameter (id))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    };

    auto value = [&params] (const char* id)
    {
        auto* parameter = params.getRawParameterValue (id);
        return parameter != nullptr ? parameter->load() : 0.0f;
    };

    auto renderRms = [&processor] (float frequency)
    {
        constexpr int blockSize = 512;
        constexpr int totalBlocks = 16;
        constexpr int skipBlocks = 8;

        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;
        double phase = 0.0;
        double sumSquares = 0.0;

        for (int block = 0; block < totalBlocks; ++block)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const float sample = 0.2f * static_cast<float> (std::sin (phase));
                phase += 2.0 * juce::MathConstants<double>::pi
                       * static_cast<double> (frequency) / 48000.0;
                buffer.setSample (0, i, sample);
                buffer.setSample (1, i, sample);
            }

            processor.processBlock (buffer, midi);

            if (block >= skipBlocks)
                for (int i = 0; i < blockSize; ++i)
                {
                    const double sample = buffer.getSample (0, i);
                    sumSquares += sample * sample;
                }
        }

        const double countedSamples =
            static_cast<double> (totalBlocks - skipBlocks) * blockSize;
        return static_cast<float> (std::sqrt (sumSquares / countedSamples));
    };

    // Keep the rest of the chain out of the way so the tab bypass is the only
    // audible variable.
    setParam ("preFxBypass", 0.0f);
    setParam ("postFxBypass", 1.0f);
    setParam ("postEqBypass", 1.0f);
    setParam ("irBypass", 1.0f);
    setParam ("ampBypass", 1.0f);
    setParam ("acousticSimBypass", 1.0f);
    setParam ("gateBypass", 1.0f);
    setParam ("compBypass", 1.0f);
    setParam ("impersonatorBypass", 1.0f);
    setParam ("capoBypass", 1.0f);

    // Boost tab: pedal/pre-EQ are off, clean boost is +12 dB. The tab bypass
    // must mute that gain stage without touching the child bypass values.
    setParam ("pedalBypass", 1.0f);
    setParam ("preEqBypass", 1.0f);
    setParam ("boostBypass", 0.0f);
    setFloat ("boostLevel", 12.0f);
    setParam ("boostTabBypass", 0.0f);
    setParam ("envelopePhaseBypass", 1.0f);

    processor.prepareToPlay (48000.0, 512);
    const float boostActive = renderRms (220.0f);

    setParam ("boostTabBypass", 1.0f);
    processor.prepareToPlay (48000.0, 512);
    const float boostBypassed = renderRms (220.0f);

    // Pre FX is an independent tab now: bypassing it must not mute Boost.
    setParam ("boostTabBypass", 0.0f);
    setParam ("preFxBypass", 1.0f);
    processor.prepareToPlay (48000.0, 512);
    const float boostWithPreFxBypassed = renderRms (220.0f);
    setParam ("preFxBypass", 0.0f);

    // The compressor belongs to the Boost tab and runs before the pedal. A
    // heavy ratio must reduce the level, boostTabBypass must restore it, and
    // preFxBypass must not gate it.
    setParam ("boostBypass", 1.0f);
    setParam ("compBypass", 0.0f);
    setFloat ("compThreshold", -40.0f);
    setFloat ("compRatio", 20.0f);
    setFloat ("compAttack", 0.1f);
    setFloat ("compRelease", 100.0f);
    setFloat ("compMakeup", 0.0f);
    setParam ("boostTabBypass", 0.0f);

    processor.prepareToPlay (48000.0, 512);
    const float compActive = renderRms (220.0f);

    setParam ("boostTabBypass", 1.0f);
    processor.prepareToPlay (48000.0, 512);
    const float compBypassed = renderRms (220.0f);

    setParam ("boostTabBypass", 0.0f);
    setParam ("preFxBypass", 1.0f);
    processor.prepareToPlay (48000.0, 512);
    const float compWithPreFxBypassed = renderRms (220.0f);
    setParam ("preFxBypass", 0.0f);
    setParam ("boostBypass", 0.0f);

    // Envelope/Phase tab: a low-pass wah at position 0 should cut 400 Hz
    // heavily, and the tab bypass must restore the dry level.
    setParam ("boostTabBypass", 1.0f);
    setParam ("envelopePhaseBypass", 0.0f);
    setParam ("wahBypass", 0.0f);
    setFloat ("wahPosition", 0.0f);
    setFloat ("wahQ", 10.0f);
    setFloat ("wahMix", 100.0f);
    setParam ("autoWahBypass", 1.0f);
    setParam ("envFilterBypass", 1.0f);
    setParam ("phaserBypass", 1.0f);

    processor.prepareToPlay (48000.0, 512);
    const float envelopeActive = renderRms (400.0f);

    setParam ("envelopePhaseBypass", 1.0f);
    processor.prepareToPlay (48000.0, 512);
    const float envelopeBypassed = renderRms (400.0f);

    // Pre FX is independent here too.
    setParam ("envelopePhaseBypass", 0.0f);
    setParam ("preFxBypass", 1.0f);
    processor.prepareToPlay (48000.0, 512);
    const float envelopeWithPreFxBypassed = renderRms (400.0f);
    setParam ("envelopePhaseBypass", 0.0f);
    setParam ("preFxBypass", 0.0f);

    const bool boostAudioOk = boostActive > boostBypassed * 3.0f;
    const bool boostIndependentOk =
        std::abs (boostWithPreFxBypassed - boostActive) < boostActive * 0.2f;
    const bool compAudioOk = compBypassed > compActive * 2.0f;
    const bool compIndependentOk = compWithPreFxBypassed < compBypassed * 0.75f;
    const bool envelopeAudioOk = envelopeBypassed > envelopeActive * 1.5f;
    // If preFxBypass still gated the Envelope/Phase tab, this measurement
    // would match the dry bypass level; it must stay in wah-processed range.
    const bool envelopeIndependentOk =
        envelopeWithPreFxBypassed < envelopeBypassed * 0.5f;
    const bool childrenPreserved =
        value ("boostBypass") < 0.5f && value ("wahBypass") < 0.5f;

    const bool passed = boostAudioOk && boostIndependentOk
                     && compAudioOk && compIndependentOk
                     && envelopeAudioOk && envelopeIndependentOk
                     && childrenPreserved;

    std::cout << "tab bypass boost=" << boostActive << "/" << boostBypassed
              << " boostPreFx=" << boostWithPreFxBypassed
              << " comp=" << compActive << "/" << compBypassed
              << " compPreFx=" << compWithPreFxBypassed
              << " envelope=" << envelopeActive << "/" << envelopeBypassed
              << " envelopePreFx=" << envelopeWithPreFxBypassed
              << " childBoost=" << value ("boostBypass")
              << " childWah=" << value ("wahBypass")
              << " " << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 2;
}

} // namespace

int main (int argc, char** argv)
{
    if (argc > 1 && juce::String (argv[1]) == "--reference")
        return runReferenceTest();

    if (argc > 1 && juce::String (argv[1]) == "--reverb-dry")
        return runReverbDryTest();
    if (argc > 1 && juce::String (argv[1]) == "--reverb-tone")
        return runReverbToneTest();
    if (argc > 1 && juce::String (argv[1]) == "--reverb-shimmer")
        return runReverbShimmerTest();
    if (argc > 1 && juce::String (argv[1]) == "--reverb-ir")
        return runReverbIrTest();
    if (argc > 1 && juce::String (argv[1]) == "--reverb-ir-state")
        return runReverbIrStateTest();

    if (argc > 1 && juce::String (argv[1]) == "--delay-feedback")
        return runDelayFeedbackTest();

    if (argc > 1 && juce::String (argv[1]) == "--delay-reset")
        return runDelayResetTest();

    if (argc > 1 && juce::String (argv[1]) == "--delay-ping-pong")
        return runDelayPingPongTest();

    if (argc > 1 && juce::String (argv[1]) == "--delay-character")
        return runDelayCharacterTest();

    if (argc > 1 && juce::String (argv[1]) == "--room")
        return runRoomTest();

    if (argc > 1 && juce::String (argv[1]) == "--chorus-ensemble")
        return runChorusEnsembleTest();

    if (argc > 1 && juce::String (argv[1]) == "--modulation")
        return runModulationTest();

    if (argc > 1 && juce::String (argv[1]) == "--wah-boost")
        return runWahBoostTest();

    if (argc > 1 && juce::String (argv[1]) == "--tab-bypass")
        return runTabBypassTest();

    if (argc > 1 && juce::String (argv[1]) == "--fx-state")
        return runFxStateMigrationTest();

    if (argc > 1 && juce::String (argv[1]) == "--preset")
        return runPresetTest();

    if (argc > 1 && juce::String (argv[1]) == "--feedbacker")
        return runFeedbackerTest();

    if (argc > 1 && juce::String (argv[1]) == "--compressor")
        return runCompressorTest();

    if (argc > 1 && juce::String (argv[1]) == "--impersonator")
        return runImpersonatorTest();

    if (argc > 1 && juce::String (argv[1]) == "--acoustic-sim")
        return runAcousticSimTest();

    if (argc > 1 && juce::String (argv[1]) == "--acoustic-auto-off")
        return runAcousticAutoOffTest();

    if (argc > 1 && juce::String (argv[1]) == "--midi")
        return runMidiTest();

    if (argc > 1 && juce::String (argv[1]) == "--ir-level")
        return runIrLevelTest();

    if (argc > 1 && juce::String (argv[1]) == "--ir-state")
        return runIrStateMigrationTest();

    if (argc > 1 && juce::String (argv[1]) == "--post-eq")
        return runPostEqTest();

    if (argc > 1 && juce::String (argv[1]) == "--spectrum")
        return runSpectrumTest();

    if (argc > 1 && juce::String (argv[1]) == "--post-eq-state")
        return runPostEqStateMigrationTest();

    if (argc > 1 && juce::String (argv[1]) == "--persist")
        return runPersistenceTest();

    if (argc > 1 && juce::String (argv[1]) == "--dry-center")
        return runDryCenterTest();

    if (argc > 1 && juce::String (argv[1]) == "--detector")
        return runDetectorTest();

    if (argc > 1 && juce::String (argv[1]) == "--detected-stage")
        return runDetectedStageTest();

    if (argc > 1 && juce::String (argv[1]) == "--pitch-blocks")
        return runPitchBlockSizeTest();

    if (argc > 1 && juce::String (argv[1]) == "--pitch")
        return runPitchTest();

    if (argc > 1 && juce::String (argv[1]) == "--pitch-low")
        return runPitchLowNoteTest();

    if (argc > 1 && juce::String (argv[1]) == "--pitch-robust")
        return runPitchRobustnessTest();

    if (argc > 1 && juce::String (argv[1]) == "--pitch-chords")
        return runPitchChordTest();

    if (argc > 1 && juce::String (argv[1]) == "--pitch-state")
        return runPitchStateMigrationTest();

    if (argc > 1 && juce::String (argv[1]) == "--pitch-real")
        return runPitchRealTest();

    if (argc > 1 && juce::String (argv[1]) == "--dirs")
    {
        namberry::NAMBerryProcessor processor;
        const juce::File namDir ("/tmp/opencode/namberry-amp-dir");
        const juce::File pedalDir ("/tmp/opencode/namberry-pedal-dir");
        const juce::File irDir ("/tmp/opencode/namberry-ir-dir");
        namDir.createDirectory();
        pedalDir.createDirectory();
        irDir.createDirectory();

        processor.setNamDirectory (namDir);
        processor.setPedalDirectory (pedalDir);
        processor.setIrDirectory (irDir);

        std::cout << "amp=" << processor.getNamDirectory().getFullPathName() << "\n";
        std::cout << "pedal=" << processor.getPedalDirectory().getFullPathName() << "\n";
        std::cout << "ir=" << processor.getIrDirectory().getFullPathName() << "\n";
        return 0;
    }

    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    constexpr float inputAmplitude = 0.2f;
    constexpr double frequency = 220.0;
    constexpr int totalBlocks = 280; // ~3 s
    constexpr int skipBlocks = 20;   // settle / warm-up

    namberry::NAMBerryProcessor processor;
    processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);

    if (argc > 1)
    {
        const juce::File model { juce::String (argv[1]) };

        if (! processor.loadNamModel (model))
        {
            std::cerr << "FAIL: could not load model: " << argv[1] << "\n";
            return 1;
        }

        std::cout << "Loaded model: " << model.getFileName() << "\n";
    }
    else
    {
        std::cout << "No model supplied; testing the dry/effect chain.\n";
    }

    processor.prepareToPlay (sampleRate, blockSize);

    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::MidiBuffer midi;

    double phase = 0.0;
    double sumSquares = 0.0;
    float peak = 0.0f;
    float maxChannelDiff = 0.0f;
    bool finite = true;

    for (int block = 0; block < totalBlocks; ++block)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const auto sample = inputAmplitude
                * static_cast<float> (std::sin (phase));

            phase += 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

            buffer.setSample (0, i, sample);
            buffer.setSample (1, i, sample);
        }

        processor.processBlock (buffer, midi);

        for (int ch = 0; ch < 2; ++ch)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const float value = buffer.getSample (ch, i);

                if (! std::isfinite (value))
                    finite = false;

                peak = juce::jmax (peak, std::abs (value));

                if (block >= skipBlocks)
                    sumSquares += static_cast<double> (value) * value;
            }
        }

        for (int i = 0; i < blockSize; ++i)
            maxChannelDiff = juce::jmax (
                maxChannelDiff,
                std::abs (buffer.getSample (0, i) - buffer.getSample (1, i)));
    }

    const double countedSamples = static_cast<double> (totalBlocks - skipBlocks)
                                * blockSize * 2.0;
    const double rms = std::sqrt (sumSquares / juce::jmax (1.0, countedSamples));

    std::cout << "peak=" << peak
              << " rms=" << rms
              << " maxChannelDiff=" << maxChannelDiff
              << " finite=" << (finite ? "yes" : "no") << "\n";

    const bool ok = finite
                 && rms > 1.0e-4
                 && peak < 10.0f
                 && maxChannelDiff < 1.0e-3f;

    std::cout << (ok ? "PASS" : "FAIL") << "\n";
    return ok ? 0 : 2;
}
