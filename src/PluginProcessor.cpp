#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>
#include <cstdlib>

namespace namberry {

//==============================================================================
// Parameter Layout
//==============================================================================
static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    auto makeFrequencyRange = [] (float minimum, float maximum)
    {
        juce::NormalisableRange<float> range (minimum, maximum, 1.0f);
        range.setSkewForCentre (std::sqrt (minimum * maximum));
        return range;
    };

    // ---- Tuner reference ----
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "tuningReference", "Tuning Reference",
        juce::NormalisableRange<float>(400.0f, 480.0f, 0.1f), 440.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")));

    // ---- Impersonator pickup shaper ----
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "impersonatorToNeck", "Impersonator To Neck", true));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "impersonatorLevel", "Impersonator Level",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "impersonatorBypass", "Impersonator Bypass", true));

    // ---- Noise Gate ----
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "gateThreshold", "Gate Threshold",
        juce::NormalisableRange<float>(-100.0f, 0.0f, 0.1f), -60.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "gateAttack", "Gate Attack",
        juce::NormalisableRange<float>(0.1f, 1000.0f, 0.1f), 1.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "gateRelease", "Gate Release",
        juce::NormalisableRange<float>(0.1f, 2000.0f, 0.1f), 20.0f));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "gateBypass", "Gate Bypass", false));

    // ---- Shared pitch stage (capo + drop tune) ----
    params.push_back(std::make_unique<juce::AudioParameterInt>(
        "capoFret", "Pitch Semitones", -12, 12, 0));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "capoMix", "Pitch Mix",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "capoBypass", "Pitch Bypass", false));

    // ---- Compressor ----
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "compAttack", "Comp Attack",
        juce::NormalisableRange<float>(0.1f, 1000.0f, 0.1f), 5.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "compRelease", "Comp Release",
        juce::NormalisableRange<float>(0.1f, 1000.0f, 0.1f), 120.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "compThreshold", "Comp Threshold",
        juce::NormalisableRange<float>(-60.0f, 0.0f, 0.1f), -24.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "compRatio", "Comp Ratio",
        juce::NormalisableRange<float>(1.0f, 20.0f, 0.1f), 8.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "compMakeup", "Comp Makeup",
        juce::NormalisableRange<float>(-60.0f, 60.0f, 0.1f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "compTight", "Comp Tight", false));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "compBypass", "Comp Bypass", false));

    // ---- Acoustic Simulator (Boss-style electric-to-acoustic modeling) ----
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "acousticSimBypass", "Acoustic Sim Bypass", true));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        "acousticSimMode", "Acoustic Sim Mode",
        juce::StringArray { "Standard", "Jumbo", "Enhanced", "Piezo" }, 0));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "acousticSimTop", "Acoustic Sim Top",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "acousticSimBody", "Acoustic Sim Body",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 65.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "acousticSimPiezo", "Acoustic Sim Piezo",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "acousticSimLevel", "Acoustic Sim Level",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    // ---- NAM Pedal / Preamp (separate .nam model) ----
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "pedalGain", "Pedal Gain",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "pedalOutput", "Pedal Output",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "pedalBass", "Pedal Bass",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "pedalMid", "Pedal Mid",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "pedalTreble", "Pedal Treble",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "pedalBypass", "Pedal Bypass", true));

    // ---- Pre-Amp EQ (3 bands) ----
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "preEqBypass", "Pre EQ Bypass", false));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "preEqVolume", "Pre EQ Volume",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "preEqFreq0", "Pre EQ Low Freq",
        juce::NormalisableRange<float>(20.0f, 200.0f, 1.0f), 200.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "preEqGain0", "Pre EQ Low Gain",
        juce::NormalisableRange<float>(-24.0f, 24.0f, 0.1f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "preEqQ0", "Pre EQ Low Q",
        juce::NormalisableRange<float>(0.1f, 10.0f, 0.01f), 1.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "preEqFreq1", "Pre EQ Mid Freq",
        juce::NormalisableRange<float>(200.0f, 4000.0f, 1.0f), 1000.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "preEqGain1", "Pre EQ Mid Gain",
        juce::NormalisableRange<float>(-24.0f, 24.0f, 0.1f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "preEqQ1", "Pre EQ Mid Q",
        juce::NormalisableRange<float>(0.1f, 10.0f, 0.01f), 1.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "preEqFreq2", "Pre EQ High Freq",
        juce::NormalisableRange<float>(4000.0f, 20000.0f, 1.0f), 4000.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "preEqGain2", "Pre EQ High Gain",
        juce::NormalisableRange<float>(-24.0f, 24.0f, 0.1f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "preEqQ2", "Pre EQ High Q",
        juce::NormalisableRange<float>(0.1f, 10.0f, 0.01f), 1.0f));

    // ---- Post-Amp EQ (8-band graphical EQ) ----
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "postEqBypass", "Post EQ Bypass", false));

    const juce::StringArray postEqTypes { "Low Pass", "High Pass", "Band" };
    const juce::StringArray postEqSlopes { "12 dB/oct", "24 dB/oct", "48 dB/oct" };
    const PostAmpEQ::Settings postEqDefaults;

    for (int band = 0; band < PostAmpEQ::kNumBands; ++band)
    {
        const auto index = juce::String (band);
        const auto displayNumber = juce::String (band + 1);
        const auto& defaults = postEqDefaults.bands[static_cast<size_t> (band)];

        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            "postEqBand" + index + "Freq",
            "Post EQ Band " + displayNumber + " Freq",
            makeFrequencyRange (20.0f, 20000.0f), defaults.frequency,
            juce::AudioParameterFloatAttributes().withLabel ("Hz")));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            "postEqBand" + index + "Gain",
            "Post EQ Band " + displayNumber + " Gain",
            juce::NormalisableRange<float>(-24.0f, 24.0f, 0.1f), 0.0f,
            juce::AudioParameterFloatAttributes().withLabel ("dB")));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            "postEqBand" + index + "Q",
            "Post EQ Band " + displayNumber + " Q",
            juce::NormalisableRange<float>(0.1f, 10.0f, 0.01f), defaults.q));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            "postEqBand" + index + "Type",
            "Post EQ Band " + displayNumber + " Type",
            postEqTypes, PostAmpEQ::bandTypeToInt (defaults.type)));
        params.push_back(std::make_unique<juce::AudioParameterBool>(
            "postEqBand" + index + "On",
            "Post EQ Band " + displayNumber + " On", true));
    }

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "postEqHpfFreq", "Post EQ HPF",
        makeFrequencyRange (20.0f, 2000.0f), 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "postEqHpfQ", "Post EQ HPF Q",
        juce::NormalisableRange<float>(0.1f, 10.0f, 0.01f), 0.707f));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "postEqHpfOn", "Post EQ HPF On", false));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        "postEqHpfSlope", "Post EQ HPF Slope", postEqSlopes, 1));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "postEqLpfFreq", "Post EQ LPF",
        makeFrequencyRange (2000.0f, 20000.0f), 20000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "postEqLpfQ", "Post EQ LPF Q",
        juce::NormalisableRange<float>(0.1f, 10.0f, 0.01f), 0.707f));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "postEqLpfOn", "Post EQ LPF On", false));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        "postEqLpfSlope", "Post EQ LPF Slope", postEqSlopes, 1));

    // ---- NAM Amp controls ----
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "ampBypass", "Amp Bypass", false));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "ampGain", "Amp Gain",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "ampBass", "Amp Bass",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "ampMid", "Amp Mid",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "ampTreble", "Amp Treble",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "ampPresence", "Amp Presence",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.5f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "ampDepth", "Amp Depth",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.5f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "ampOutput", "Amp Output",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f));

    // ---- Master output ----
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "masterOutput", "Master Output",
        juce::NormalisableRange<float>(-60.0f, 6.0f, 0.1f), 0.0f));

    // ---- Input gain ----
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "inputGain", "Input Gain",
        juce::NormalisableRange<float>(-24.0f, 24.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    // ---- Section bypass (right-click tab icons) ----
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "preFxBypass", "Pre FX Bypass", false));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "envelopePhaseBypass", "Envelope/Phase Bypass", false));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "boostTabBypass", "Boost Tab Bypass", false));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "postFxBypass", "Post FX Bypass", false));

    // ---- Post effects ----
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "chorusBypass", "Chorus Bypass", true));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "chorusRate", "Chorus Rate",
        juce::NormalisableRange<float>(0.1f, 5.0f, 0.01f), 0.8f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "chorusDepth", "Chorus Depth",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "chorusFeedback", "Chorus Feedback",
        juce::NormalisableRange<float>(0.0f, 70.0f, 1.0f), 15.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "chorusDelay", "Chorus Delay",
        juce::NormalisableRange<float>(5.0f, 30.0f, 0.1f), 15.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "chorusMix", "Chorus Mix",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "chorusStereo", "Chorus Stereo", true));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "flangerBypass", "Flanger Bypass", true));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "flangerRate", "Flanger Rate",
        juce::NormalisableRange<float>(0.05f, 10.0f, 0.01f), 0.4f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "flangerDepth", "Flanger Depth",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "flangerManual", "Flanger Manual",
        juce::NormalisableRange<float>(0.5f, 10.0f, 0.1f), 2.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "flangerFeedback", "Flanger Feedback",
        juce::NormalisableRange<float>(-95.0f, 95.0f, 1.0f), 40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "flangerMix", "Flanger Mix",
        juce::NormalisableRange<float>(0.0f, 50.0f, 1.0f), 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "phaserBypass", "Phaser Bypass", true));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "phaserRate", "Phaser Rate",
        juce::NormalisableRange<float>(0.05f, 8.0f, 0.01f), 0.8f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "phaserDepth", "Phaser Depth",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "phaserMix", "Phaser Mix",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    // ---- Envelope/Phase tab: Wah, Auto-Wah, Envelope Filter ----
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "wahBypass", "Wah Bypass", true));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "wahPosition", "Wah Position",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "wahQ", "Wah Q",
        juce::NormalisableRange<float>(0.5f, 10.0f, 0.01f), 2.5f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "wahMix", "Wah Mix",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "autoWahBypass", "Auto Wah Bypass", true));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "autoWahRate", "Auto Wah Rate",
        juce::NormalisableRange<float>(0.05f, 8.0f, 0.01f), 0.5f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "autoWahDepth", "Auto Wah Depth",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 70.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "autoWahFreq", "Auto Wah Freq",
        juce::NormalisableRange<float>(100.0f, 2000.0f, 1.0f), 700.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "autoWahQ", "Auto Wah Q",
        juce::NormalisableRange<float>(0.5f, 10.0f, 0.01f), 2.5f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "autoWahMix", "Auto Wah Mix",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "autoWahWave", "Auto Wah Wave", false));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "envFilterBypass", "Envelope Filter Bypass", true));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "envFilterSensitivity", "Env Filter Sensitivity",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "envFilterDepth", "Env Filter Depth",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 70.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "envFilterFreq", "Env Filter Freq",
        juce::NormalisableRange<float>(100.0f, 1000.0f, 1.0f), 300.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "envFilterQ", "Env Filter Q",
        juce::NormalisableRange<float>(0.5f, 10.0f, 0.01f), 2.5f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "envFilterAttack", "Env Filter Attack",
        juce::NormalisableRange<float>(1.0f, 100.0f, 1.0f), 5.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "envFilterRelease", "Env Filter Release",
        juce::NormalisableRange<float>(20.0f, 1000.0f, 1.0f), 250.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "envFilterMode", "Env Filter Mode", true));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "envFilterMix", "Env Filter Mix",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    // ---- Envelope/Phase tab: Feedbacker ----
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "feedbackerBypass", "Feedbacker Bypass", true));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "feedbackerHoldNote", "Feedbacker Hold Note", false));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "feedbackerSensitivity", "Feedbacker Sensitivity",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "feedbackerSustain", "Feedbacker Sustain",
        juce::NormalisableRange<float>(1.0f, 1.5f, 0.01f), 1.15f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "feedbackerDuck", "Feedbacker Duck",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.35f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "feedbackerHold", "Feedbacker Hold",
        juce::NormalisableRange<float>(0.0f, 500.0f, 1.0f), 120.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "feedbackerBloom", "Feedbacker Bloom",
        juce::NormalisableRange<float>(0.0f, 3000.0f, 1.0f), 900.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "feedbackerResponse", "Feedbacker Response",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "feedbackerDrive", "Feedbacker Drive",
        juce::NormalisableRange<float>(1.0f, 12.0f, 0.1f), 4.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "feedbackerTone", "Feedbacker Tone",
        makeFrequencyRange (500.0f, 10000.0f), 3000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "feedbackerMix", "Feedbacker Mix",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "delayBypass", "Delay Bypass", true));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "delayMix", "Delay Mix",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.25f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "delayTimeMs", "Delay Time",
        juce::NormalisableRange<float>(10.0f, 2000.0f, 1.0f), 200.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "delayFeedback", "Delay Feedback",
        juce::NormalisableRange<float>(0.0f, 10.0f, 0.1f), 4.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "delayTone", "Delay Tone",
        juce::NormalisableRange<float>(-100.0f, 100.0f, 1.0f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "delayFuzz", "Delay Fuzz",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "delayPingPong", "Delay Ping-Pong", true));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "reverbBypass", "Reverb Bypass", true));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "reverbMix", "Reverb Mix",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.2f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "reverbDecay", "Reverb Decay",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.5f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "reverbWidth", "Reverb Width",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.7f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "reverbTone", "Reverb Tone",
        juce::NormalisableRange<float>(-100.0f, 100.0f, 1.0f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "reverbShimmer", "Reverb Shimmer", false));

    // ---- Convolution reverb IR (separate Post FX pedal) ----
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "reverbIrBypass", "Reverb IR Bypass", true));
    const auto makeReverbIrMix = [] (const char* id, const char* name)
    {
        return std::make_unique<juce::AudioParameterFloat> (
            id, name,
            juce::NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.25f,
            juce::AudioParameterFloatAttributes()
                .withStringFromValueFunction ([] (float value, int)
                {
                    return juce::String (juce::roundToInt (value * 100.0f)) + "%";
                }));
    };

    params.push_back (makeReverbIrMix ("reverbIrLeftMix", "Reverb IR L Mix"));
    params.push_back (makeReverbIrMix ("reverbIrRightMix", "Reverb IR R Mix"));

    const auto makeReverbIrCutoff = [] (const char* id, const char* name)
    {
        return std::make_unique<juce::AudioParameterFloat> (
            id, name,
            juce::NormalisableRange<float> (0.05f, 3.0f, 0.01f),
            namberry::ReverbIrLoader::kDefaultCutoffSeconds,
            juce::AudioParameterFloatAttributes()
                .withStringFromValueFunction ([] (float value, int)
                {
                    return juce::String (value, 2) + " s";
                }));
    };

    params.push_back (makeReverbIrCutoff ("reverbIrLeftCutoff", "Reverb IR L Cutoff"));
    params.push_back (makeReverbIrCutoff ("reverbIrRightCutoff", "Reverb IR R Cutoff"));
    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        "reverbIrLevel", "Reverb IR Level",
        juce::NormalisableRange<float> (
            namberry::ReverbIrLoader::kMinLevelDb,
            namberry::ReverbIrLoader::kMaxLevelDb, 0.5f),
        namberry::ReverbIrLoader::kDefaultLevelDb,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float value, int)
            {
                return juce::String (value > 0.0f ? "+" : "")
                     + juce::String (value, 1) + " dB";
            })));

    // ---- Room (short dark ambience at the very end of the chain) ----
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "roomAmount", "Room",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    // ---- UI preference: performance mode (historic ID: reducedMotion) ----
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "reducedMotion", "Performance Mode", false));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "irBypass", "IR Bypass", false));

    // ---- IR Loader (2 IRs, one crossfade) ----
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "irBlend", "IR Blend",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float value, int)
            {
                return juce::String (juce::roundToInt (value * 100.0f)) + "%";
            })));

    // ---- Boost tab: clean gain stage and IR polarity toggles ----
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "boostBypass", "Boost Bypass", false));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        "boostLevel", "Boost Level",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "irInvert0", "IR A Polarity", false));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "irInvert1", "IR B Polarity", false));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "reverbIrLeftInvert", "Reverb IR L Polarity", false));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        "reverbIrRightInvert", "Reverb IR R Polarity", false));

    return { params.begin(), params.end() };
}

//==============================================================================
namespace {

constexpr int kPostFxStateVersion = 3;
constexpr int kIrStateVersion = 4;
constexpr int kPostEqStateVersion = 6;
constexpr int kReverbIrLevelStateVersion = 12;
constexpr int kChorusStereoStateVersion = 13;
constexpr int kDelayToneStateVersion = 14;
constexpr int kWahBoostStateVersion = 15;
constexpr int kTabBypassStateVersion = 16;
constexpr int kPhase90StateVersion = 17;
constexpr int kFeedbackerStateVersion = 18;
constexpr int kReverbToneStateVersion = 19;
constexpr int kFeedbackerResponseStateVersion = 20;
constexpr int kPostEqBandEnableStateVersion = 21;
constexpr int kPostEqPassFilterStateVersion = 22;
constexpr int kReverbShimmerStateVersion = 23;
constexpr int kPitchEngineStateVersion = 24;
constexpr int kFxStateVersion = kPitchEngineStateVersion;

juce::ValueTree findParameterState (const juce::ValueTree& state, const juce::String& id)
{
    return state.getChildWithProperty ("id", id);
}

float parameterValue (const juce::ValueTree& state, const juce::String& id, float fallback)
{
    const auto child = findParameterState (state, id);
    return child.isValid() ? static_cast<float> (child.getProperty ("value", fallback))
                           : fallback;
}

void setParameterValue (juce::ValueTree& state, const juce::String& id, float value)
{
    auto child = findParameterState (state, id);

    if (child.isValid())
        child.setProperty ("value", value, nullptr);
}

void addParameterIfMissing (juce::ValueTree& state, const juce::String& id, float value)
{
    if (findParameterState (state, id).isValid())
        return;

    juce::ValueTree parameter ("PARAM");
    parameter.setProperty ("id", id, nullptr);
    parameter.setProperty ("value", value, nullptr);
    state.appendChild (parameter, nullptr);
}

void migrateStereoImagerState (juce::ValueTree& state)
{
    // Version 7 replaced the short FDN room with a mid/side stereo imager.
    // Knob positions carry over; the old ambience sound intentionally does
    // not. A saved room bypass means the imager starts fully dry.
    const auto roomBypass = findParameterState (state, "roomBypass");
    const bool wasBypassed = roomBypass.isValid()
        && static_cast<float> (roomBypass.getProperty ("value", 1.0f)) > 0.5f;

    addParameterIfMissing (state, "imageWidth",
                           parameterValue (state, "roomSize", 50.0f));
    addParameterIfMissing (state, "imageMix",
                           wasBypassed ? 0.0f
                                       : parameterValue (state, "roomBlend", 0.0f));

    for (const auto* id : { "roomSize", "roomBlend", "roomBypass" })
    {
        auto child = findParameterState (state, id);

        if (child.isValid())
            state.removeChild (child, nullptr);
    }

    state.setProperty ("fxVersion", 7, nullptr);
}

void migrateRoomState (juce::ValueTree& state)
{
    // Version 8 brings back a single Room control in place of the imager. The
    // old Image Mix position is the closest match to the new amount; if a very
    // old state still has the original room parameters, use those instead.
    float amount = parameterValue (state, "imageMix", -1.0f);

    if (amount < 0.0f)
        amount = parameterValue (state, "roomBlend", 0.0f);

    const auto roomBypass = findParameterState (state, "roomBypass");

    if (roomBypass.isValid()
        && static_cast<float> (roomBypass.getProperty ("value", 1.0f)) > 0.5f)
        amount = 0.0f;

    addParameterIfMissing (state, "roomAmount", juce::jlimit (0.0f, 100.0f, amount));

    // Ping-pong delay is new; older states get the default-on behaviour.
    addParameterIfMissing (state, "delayPingPong", 1.0f);

    for (const auto* id : { "imageWidth", "imageMix",
                            "roomSize", "roomBlend", "roomBypass" })
    {
        auto child = findParameterState (state, id);

        if (child.isValid())
            state.removeChild (child, nullptr);
    }

    state.setProperty ("fxVersion", 8, nullptr);
}

void migrateReverbIrState (juce::ValueTree& state)
{
    // Version 9 adds the post-FX convolution reverb pedal. Older projects keep
    // their sound: the new pedal starts bypassed with a modest wet mix.
    addParameterIfMissing (state, "reverbIrBypass", 1.0f);
    addParameterIfMissing (state, "reverbIrMix", 0.25f);
    state.setProperty ("fxVersion", 9, nullptr);
}

void migrateReverbIrStereoState (juce::ValueTree& state)
{
    // Version 10 splits the single reverb IR into two parallel stereo slots.
    // The old Mix becomes both channel Mix values so an existing project keeps
    // the same wet level in each channel; there is no Blend crossfade.
    const float legacyMix = parameterValue (state, "reverbIrMix", 0.25f);

    addParameterIfMissing (state, "reverbIrLeftMix", legacyMix);
    addParameterIfMissing (state, "reverbIrRightMix", legacyMix);

    if (auto child = findParameterState (state, "reverbIrMix"); child.isValid())
        state.removeChild (child, nullptr);

    state.setProperty ("fxVersion", 10, nullptr);
}

void migrateReverbIrCutoffState (juce::ValueTree& state)
{
    // Version 11 gives each parallel slot a tail-length Cutoff. Default to the
    // maximum so existing projects keep their full IR tails.
    addParameterIfMissing (state, "reverbIrLeftCutoff",
                           namberry::ReverbIrLoader::kDefaultCutoffSeconds);
    addParameterIfMissing (state, "reverbIrRightCutoff",
                           namberry::ReverbIrLoader::kDefaultCutoffSeconds);
    state.setProperty ("fxVersion", 11, nullptr);
}

void migrateReverbIrLevelState (juce::ValueTree& state)
{
    // Version 12 replaces the pedal's link to global Master with a local
    // wet-output boost/cut. Unity gain preserves existing project levels.
    addParameterIfMissing (state, "reverbIrLevel",
                           namberry::ReverbIrLoader::kDefaultLevelDb);
    state.setProperty ("fxVersion", kReverbIrLevelStateVersion, nullptr);
}

void migrateChorusStereoState (juce::ValueTree& state)
{
    // Version 13 adds the chorus mono/stereo switch. Stereo is the legacy
    // ensemble behaviour, so older projects keep their spread.
    addParameterIfMissing (state, "chorusStereo", 1.0f);
    state.setProperty ("fxVersion", kChorusStereoStateVersion, nullptr);
}

void migrateDelayCharacterState (juce::ValueTree& state)
{
    // Version 14 adds the delay tone tilt and fuzz drive. Both default to 0,
    // which leaves the legacy repeats untouched.
    addParameterIfMissing (state, "delayTone", 0.0f);
    addParameterIfMissing (state, "delayFuzz", 0.0f);
    state.setProperty ("fxVersion", kDelayToneStateVersion, nullptr);
}

void migrateWahBoostState (juce::ValueTree& state)
{
    // The three new pedals start bypassed; the boost and polarity toggles are
    // neutral. Everything defaults to bypassed/neutral so old sessions sound
    // identical.
    for (const auto* id : { "wahBypass", "autoWahBypass", "envFilterBypass" })
        addParameterIfMissing (state, id, 1.0f);

    for (const auto* id : { "boostBypass", "irInvert0", "irInvert1",
                            "reverbIrLeftInvert", "reverbIrRightInvert" })
        addParameterIfMissing (state, id, 0.0f);

    addParameterIfMissing (state, "wahPosition", 50.0f);
    addParameterIfMissing (state, "wahQ", 2.5f);
    addParameterIfMissing (state, "wahMix", 100.0f);

    addParameterIfMissing (state, "autoWahRate", 0.5f);
    addParameterIfMissing (state, "autoWahDepth", 70.0f);
    addParameterIfMissing (state, "autoWahFreq", 700.0f);
    addParameterIfMissing (state, "autoWahQ", 2.5f);
    addParameterIfMissing (state, "autoWahMix", 100.0f);
    addParameterIfMissing (state, "autoWahWave", 0.0f);

    addParameterIfMissing (state, "envFilterSensitivity", 50.0f);
    addParameterIfMissing (state, "envFilterDepth", 70.0f);
    addParameterIfMissing (state, "envFilterFreq", 300.0f);
    addParameterIfMissing (state, "envFilterQ", 2.5f);
    addParameterIfMissing (state, "envFilterAttack", 5.0f);
    addParameterIfMissing (state, "envFilterRelease", 250.0f);
    addParameterIfMissing (state, "envFilterMode", 1.0f);
    addParameterIfMissing (state, "envFilterMix", 100.0f);

    addParameterIfMissing (state, "boostLevel", 0.0f);

    state.setProperty ("fxVersion", kWahBoostStateVersion, nullptr);
}

void migrateTabBypassState (juce::ValueTree& state)
{
    // The grouped Envelope/Phase and Boost tabs now have their own section
    // bypass. Default to active so existing sessions keep their child pedal
    // bypasses exactly as saved.
    addParameterIfMissing (state, "envelopePhaseBypass", 0.0f);
    addParameterIfMissing (state, "boostTabBypass", 0.0f);
    state.setProperty ("fxVersion", kTabBypassStateVersion, nullptr);
}

void migratePhase90State (juce::ValueTree& state)
{
    // The phaser is now a fixed four-stage Phase 90-style unit with no
    // feedback. The old Feedback and Stages controls have no replacement, so
    // drop their saved children; Rate, Depth and Mix carry over.
    for (const auto* id : { "phaserFeedback", "phaserStages" })
    {
        if (auto child = findParameterState (state, id); child.isValid())
            state.removeChild (child, nullptr);
    }

    state.setProperty ("fxVersion", kPhase90StateVersion, nullptr);
}

void migrateFeedbackerState (juce::ValueTree& state)
{
    // The feedbacker is new. Seed it bypassed with the pedal defaults so old
    // sessions sound exactly as before.
    addParameterIfMissing (state, "feedbackerBypass", 1.0f);
    addParameterIfMissing (state, "feedbackerHoldNote", 0.0f);
    addParameterIfMissing (state, "feedbackerSensitivity", 50.0f);
    addParameterIfMissing (state, "feedbackerSustain", 1.15f);
    addParameterIfMissing (state, "feedbackerDuck", 0.35f);
    addParameterIfMissing (state, "feedbackerHold", 120.0f);
    addParameterIfMissing (state, "feedbackerBloom", 900.0f);
    addParameterIfMissing (state, "feedbackerDrive", 4.0f);
    addParameterIfMissing (state, "feedbackerTone", 3000.0f);
    addParameterIfMissing (state, "feedbackerMix", 60.0f);
    state.setProperty ("fxVersion", kFeedbackerStateVersion, nullptr);
}

void migrateReverbToneState (juce::ValueTree& state)
{
    // Version 19 adds the algorithmic reverb's Tone tilt. Older sessions start
    // with the neutral setting, which is a bit-transparent wet path.
    addParameterIfMissing (state, "reverbTone", 0.0f);
    state.setProperty ("fxVersion", kReverbToneStateVersion, nullptr);
}

void migrateFeedbackerResponseState (juce::ValueTree& state)
{
    // Version 20 adds the feedbacker Response macro. The 50 % default keeps the
    // engage, bloom and wet-fade timings of earlier sessions.
    addParameterIfMissing (state, "feedbackerResponse", 50.0f);
    state.setProperty ("fxVersion", kFeedbackerResponseStateVersion, nullptr);
}

void migratePostEqBandEnableState (juce::ValueTree& state)
{
    // Version 21 gives each Post EQ band an explicit on/off switch. Older
    // projects start with every band on, so a band at 0 dB behaves exactly as
    // before.
    for (int band = 0; band < PostAmpEQ::kNumBands; ++band)
        addParameterIfMissing (state, "postEqBand" + juce::String (band) + "On", 1.0f);

    state.setProperty ("fxVersion", kPostEqBandEnableStateVersion, nullptr);
}

void migratePostEqPassFilterState (juce::ValueTree& state)
{
    // Version 22 gives the HPF/LPF explicit switches and an adjustable slope.
    // Both start disabled with the old 20 Hz / 20 kHz defaults, so older
    // sessions sound unchanged.
    addParameterIfMissing (state, "postEqHpfOn", 0.0f);
    addParameterIfMissing (state, "postEqLpfOn", 0.0f);
    addParameterIfMissing (state, "postEqHpfSlope", 1.0f);
    addParameterIfMissing (state, "postEqLpfSlope", 1.0f);
    state.setProperty ("fxVersion", kPostEqPassFilterStateVersion, nullptr);
}

void migrateReverbShimmerState (juce::ValueTree& state)
{
    // Version 23 adds an optional octave-up wet layer. Old sessions keep the
    // original algorithmic reverb sound with Shimmer disabled.
    addParameterIfMissing (state, "reverbShimmer", 0.0f);
    state.setProperty ("fxVersion", kReverbShimmerStateVersion, nullptr);
}

void migratePitchEngineState (juce::ValueTree& state)
{
    // Version 24 removes the phase-vocoder Quality engine and its Tone Match
    // control: the pitch stage is now the splice engine only. Neither parameter
    // has a replacement, so drop their saved children; Semitones, Mix and
    // Bypass carry over. Removing the children matters: a later save must not
    // be able to resurrect two representations of a control that no longer
    // exists.
    for (const auto* id : { "capoQuality", "capoTone" })
    {
        if (auto child = findParameterState (state, id); child.isValid())
            state.removeChild (child, nullptr);
    }

    state.setProperty ("fxVersion", kPitchEngineStateVersion, nullptr);
}

void migrateFxCamelCaseState (juce::ValueTree& state)
{
    // The original post-FX parameters stored mix/depth in 0..1. The revamped
    // pedals use 0..100 (%), so convert existing project state once.
    for (const auto* id : { "chorusMix", "chorusDepth",
                            "flangerMix", "flangerDepth",
                            "phaserMix", "phaserDepth" })
    {
        setParameterValue (state, id, parameterValue (state, id, 0.0f) * 100.0f);
    }

    setParameterValue (state, "flangerFeedback",
                       juce::jlimit (-95.0f, 95.0f,
                                     parameterValue (state, "flangerFeedback", 0.0f) * 95.0f));

    setParameterValue (state, "chorusRate",
                       juce::jlimit (0.1f, 5.0f, parameterValue (state, "chorusRate", 1.5f)));
    setParameterValue (state, "flangerRate",
                       juce::jlimit (0.05f, 10.0f, parameterValue (state, "flangerRate", 0.8f)));
    setParameterValue (state, "phaserRate",
                       juce::jlimit (0.05f, 8.0f, parameterValue (state, "phaserRate", 0.7f)));

    addParameterIfMissing (state, "chorusFeedback", 15.0f);
    addParameterIfMissing (state, "chorusDelay", 15.0f);
    addParameterIfMissing (state, "flangerManual", 2.0f);

    // Room was added after the original post-FX block; keep old projects
    // usable if they predate it. The room is now always available with a 0 %
    // default mix, so no bypass parameter is added.
    addParameterIfMissing (state, "roomSize", 45.0f);
    addParameterIfMissing (state, "roomBlend", 0.0f);

    state.setProperty ("fxVersion", 2, nullptr);
}

void migratePostFxRangeState (juce::ValueTree& state)
{
    // Version 3 narrowed the chorus/flanger mix controls from 0..100 to 0..50
    // and changed delay feedback from a coefficient to a 0..10 repeat control.
    // The phaser mix is 0..100 again, so leave its value alone.
    for (const auto* id : { "chorusMix", "flangerMix" })
    {
        setParameterValue (state, id,
                           juce::jlimit (0.0f, 50.0f,
                                         parameterValue (state, id, 50.0f)));
    }

    setParameterValue (state, "delayFeedback",
                       juce::jlimit (0.0f, 10.0f,
                                     parameterValue (state, "delayFeedback", 0.4f) * 10.0f));

    addParameterIfMissing (state, "preFxBypass", 0.0f);
    addParameterIfMissing (state, "postFxBypass", 0.0f);
    state.setProperty ("fxVersion", kPostFxStateVersion, nullptr);
}

void migrateIrBlendState (juce::ValueTree& state)
{
    // Version 4 replaced the four-slot mixer (per-slot mix/pan/phase) with two
    // IRs crossfaded by a single blend control.
    const bool hadIr0 = findParameterState (state, "irMix0").isValid();
    const float mix0 = parameterValue (state, "irMix0", 1.0f);
    const float mix1 = parameterValue (state, "irMix1", 1.0f);

    // Remove the legacy four-slot mixer parameters wherever they appear.
    for (int slot = 0; slot < 4; ++slot)
    {
        const auto idx = juce::String (slot);

        for (const auto* prefix : { "irMix", "irPan", "irPhase" })
        {
            auto child = findParameterState (state, juce::String (prefix) + idx);

            if (child.isValid())
                state.removeChild (child, nullptr);
        }
    }

    if (! findParameterState (state, "irBlend").isValid())
    {
        // Keep the cabinet an old project was actually hearing: if only the
        // second slot was up, the blend follows it.
        const float blend = (hadIr0 && mix0 <= 0.001f && mix1 > 0.001f)
            ? 1.0f
            : 0.0f;

        addParameterIfMissing (state, "irBlend", blend);
    }

    state.setProperty ("fxVersion", kIrStateVersion, nullptr);
}

void migratePostEqEightBandState (juce::ValueTree& state)
{
    // Version 5 replaced the three-band post EQ with an eight-band graphical
    // EQ. Add the new parameters with their defaults, then map the legacy low,
    // mid and high bands onto the low shelf, first bell and high shelf.
    const float defaultFrequencies[] = {
        63.0f, 125.0f, 250.0f, 500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f
    };
    const float defaultQs[] = {
        0.707f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.707f
    };

    for (int band = 0; band < 8; ++band)
    {
        const auto index = juce::String (band);
        addParameterIfMissing (state, "postEqBand" + index + "Freq",
                               defaultFrequencies[band]);
        addParameterIfMissing (state, "postEqBand" + index + "Gain", 0.0f);
        addParameterIfMissing (state, "postEqBand" + index + "Q", defaultQs[band]);
    }

    addParameterIfMissing (state, "postEqHpfFreq", 20.0f);
    addParameterIfMissing (state, "postEqHpfQ", 0.707f);
    addParameterIfMissing (state, "postEqLpfFreq", 20000.0f);
    addParameterIfMissing (state, "postEqLpfQ", 0.707f);

    struct LegacyBandMap
    {
        const char* legacyIndex;
        int newBand;
    };

    const LegacyBandMap legacyBands[] = {
        { "0", 0 }, // low shelf
        { "1", 1 }, // mid peak
        { "2", 7 }  // high shelf
    };

    for (const auto& mapping : legacyBands)
    {
        const auto oldIndex = juce::String (mapping.legacyIndex);
        const auto newIndex = juce::String (mapping.newBand);

        const auto oldFreqId = "postEqFreq" + oldIndex;
        const auto oldGainId = "postEqGain" + oldIndex;
        const auto oldQId = "postEqQ" + oldIndex;

        if (findParameterState (state, oldFreqId).isValid())
            setParameterValue (state, "postEqBand" + newIndex + "Freq",
                               parameterValue (state, oldFreqId,
                                               defaultFrequencies[mapping.newBand]));

        if (findParameterState (state, oldGainId).isValid())
            setParameterValue (state, "postEqBand" + newIndex + "Gain",
                               parameterValue (state, oldGainId, 0.0f));

        if (findParameterState (state, oldQId).isValid())
            setParameterValue (state, "postEqBand" + newIndex + "Q",
                               parameterValue (state, oldQId, defaultQs[mapping.newBand]));
    }

    // Drop the obsolete children so a later save cannot keep mixing two
    // representations of the same EQ.
    for (const auto* prefix : { "postEqFreq", "postEqGain", "postEqQ" })
    {
        for (int band = 0; band < 3; ++band)
        {
            auto child = findParameterState (state, juce::String (prefix) + juce::String (band));

            if (child.isValid())
                state.removeChild (child, nullptr);
        }
    }

    state.setProperty ("fxVersion", 5, nullptr);
}

void migratePostEqBandTypeState (juce::ValueTree& state)
{
    // Version 6 gave each band its own curve type. Existing projects keep the
    // curve they had: band 0 was a low shelf, band 7 a high shelf, and the
    // middle bands were peaks.
    const PostAmpEQ::Settings defaults;

    for (int band = 0; band < PostAmpEQ::kNumBands; ++band)
    {
        const auto index = juce::String (band);
        const auto type = defaults.bands[static_cast<size_t> (band)].type;

        addParameterIfMissing (state, "postEqBand" + index + "Type",
                               static_cast<float> (PostAmpEQ::bandTypeToInt (type)));
    }

    state.setProperty ("fxVersion", kPostEqStateVersion, nullptr);
}

} // namespace

//==============================================================================
NAMBerryProcessor::NAMBerryProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts_ (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    // Persistent, per-user settings (last-used NAM/IR folders).
    juce::PropertiesFile::Options options;
    options.applicationName = "NAMBerry";
    options.filenameSuffix = "settings";
    options.folderName = "NAMBerry";
    options.osxLibrarySubFolder = "Application Support";

    auto settingsFile =
        juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
            .getChildFile ("NAMBerry")
            .getChildFile ("NAMBerry.settings");

    // Tests point NAMBERRY_SETTINGS_FILE at a scratch file (see AGENTS.md §11)
    // so they cannot clobber the user's real settings.
    if (const char* overridePath = std::getenv ("NAMBERRY_SETTINGS_FILE"))
        if (overridePath[0] != '\0')
            settingsFile = juce::File (juce::String::fromUTF8 (overridePath));

    settingsFile.getParentDirectory().createDirectory();
    settings_ = std::make_unique<juce::PropertiesFile> (settingsFile, options);

    // MIDI CC → parameter mappings ("MIDI learn") persist next to the
    // last-used directories. The lookup resolves parameter IDs lazily so the
    // map never owns APVTS internals.
    midiControlMap_.setParameterLookup ([this] (const juce::String& id)
    {
        return apvts_.getParameter (id);
    });
    midiControlMap_.onMappingsChanged = [this] { saveMidiMappings(); };
    midiControlMap_.fromString (settings_->getValue ("midiMappings"));

    postEqParams_.bypass = apvts_.getRawParameterValue ("postEqBypass");

    for (int band = 0; band < PostAmpEQ::kNumBands; ++band)
    {
        const auto index = juce::String (band);
        const auto slot = static_cast<size_t> (band);

        postEqParams_.frequency[slot] = apvts_.getRawParameterValue (
            "postEqBand" + index + "Freq");
        postEqParams_.gain[slot] = apvts_.getRawParameterValue (
            "postEqBand" + index + "Gain");
        postEqParams_.q[slot] = apvts_.getRawParameterValue (
            "postEqBand" + index + "Q");
        postEqParams_.type[slot] = apvts_.getRawParameterValue (
            "postEqBand" + index + "Type");
        postEqParams_.on[slot] = apvts_.getRawParameterValue (
            "postEqBand" + index + "On");
    }

    postEqParams_.highPassFrequency = apvts_.getRawParameterValue ("postEqHpfFreq");
    postEqParams_.highPassQ = apvts_.getRawParameterValue ("postEqHpfQ");
    postEqParams_.highPassOn = apvts_.getRawParameterValue ("postEqHpfOn");
    postEqParams_.highPassSlope = apvts_.getRawParameterValue ("postEqHpfSlope");
    postEqParams_.lowPassFrequency = apvts_.getRawParameterValue ("postEqLpfFreq");
    postEqParams_.lowPassQ = apvts_.getRawParameterValue ("postEqLpfQ");
    postEqParams_.lowPassOn = apvts_.getRawParameterValue ("postEqLpfOn");
    postEqParams_.lowPassSlope = apvts_.getRawParameterValue ("postEqLpfSlope");

    auto cacheFx = [this] (const char* id)
    {
        return apvts_.getRawParameterValue (id);
    };

    postFxParams_.bypass = cacheFx ("postFxBypass");
    postFxParams_.chorusBypass = cacheFx ("chorusBypass");
    postFxParams_.chorusMix = cacheFx ("chorusMix");
    postFxParams_.chorusRate = cacheFx ("chorusRate");
    postFxParams_.chorusDepth = cacheFx ("chorusDepth");
    postFxParams_.chorusFeedback = cacheFx ("chorusFeedback");
    postFxParams_.chorusDelay = cacheFx ("chorusDelay");
    postFxParams_.chorusStereo = cacheFx ("chorusStereo");
    postFxParams_.flangerBypass = cacheFx ("flangerBypass");
    postFxParams_.flangerMix = cacheFx ("flangerMix");
    postFxParams_.flangerRate = cacheFx ("flangerRate");
    postFxParams_.flangerDepth = cacheFx ("flangerDepth");
    postFxParams_.flangerManual = cacheFx ("flangerManual");
    postFxParams_.flangerFeedback = cacheFx ("flangerFeedback");
    postFxParams_.roomAmount = cacheFx ("roomAmount");
    postFxParams_.delayBypass = cacheFx ("delayBypass");
    postFxParams_.delayMix = cacheFx ("delayMix");
    postFxParams_.delayTimeMs = cacheFx ("delayTimeMs");
    postFxParams_.delayFeedback = cacheFx ("delayFeedback");
    postFxParams_.delayPingPong = cacheFx ("delayPingPong");
    postFxParams_.delayTone = cacheFx ("delayTone");
    postFxParams_.delayFuzz = cacheFx ("delayFuzz");
    postFxParams_.reverbBypass = cacheFx ("reverbBypass");
    postFxParams_.reverbMix = cacheFx ("reverbMix");
    postFxParams_.reverbDecay = cacheFx ("reverbDecay");
    postFxParams_.reverbWidth = cacheFx ("reverbWidth");
    postFxParams_.reverbTone = cacheFx ("reverbTone");
    postFxParams_.reverbShimmer = cacheFx ("reverbShimmer");
    postFxParams_.reverbIrBypass = cacheFx ("reverbIrBypass");
    postFxParams_.reverbIrLeftMix = cacheFx ("reverbIrLeftMix");
    postFxParams_.reverbIrRightMix = cacheFx ("reverbIrRightMix");
    postFxParams_.reverbIrLeftCutoff = cacheFx ("reverbIrLeftCutoff");
    postFxParams_.reverbIrRightCutoff = cacheFx ("reverbIrRightCutoff");
    postFxParams_.reverbIrLevel = cacheFx ("reverbIrLevel");
    performanceModeParam_ = cacheFx ("reducedMotion");

    // Wah / auto-wah / envelope filter / phaser (phaser moved out of PostEffects).
    wahParams_.envelopePhaseBypass = cacheFx ("envelopePhaseBypass");
    wahParams_.wahBypass = cacheFx ("wahBypass");
    wahParams_.wahPosition = cacheFx ("wahPosition");
    wahParams_.wahQ = cacheFx ("wahQ");
    wahParams_.wahMix = cacheFx ("wahMix");

    wahParams_.autoWahBypass = cacheFx ("autoWahBypass");
    wahParams_.autoWahRate = cacheFx ("autoWahRate");
    wahParams_.autoWahDepth = cacheFx ("autoWahDepth");
    wahParams_.autoWahFreq = cacheFx ("autoWahFreq");
    wahParams_.autoWahQ = cacheFx ("autoWahQ");
    wahParams_.autoWahMix = cacheFx ("autoWahMix");
    wahParams_.autoWahWave = cacheFx ("autoWahWave");

    wahParams_.envFilterBypass = cacheFx ("envFilterBypass");
    wahParams_.envFilterSensitivity = cacheFx ("envFilterSensitivity");
    wahParams_.envFilterDepth = cacheFx ("envFilterDepth");
    wahParams_.envFilterFreq = cacheFx ("envFilterFreq");
    wahParams_.envFilterQ = cacheFx ("envFilterQ");
    wahParams_.envFilterAttack = cacheFx ("envFilterAttack");
    wahParams_.envFilterRelease = cacheFx ("envFilterRelease");
    wahParams_.envFilterMode = cacheFx ("envFilterMode");
    wahParams_.envFilterMix = cacheFx ("envFilterMix");

    wahParams_.phaserBypass = cacheFx ("phaserBypass");
    wahParams_.phaserRate = cacheFx ("phaserRate");
    wahParams_.phaserDepth = cacheFx ("phaserDepth");
    wahParams_.phaserMix = cacheFx ("phaserMix");

    wahParams_.feedbackerBypass = cacheFx ("feedbackerBypass");
    wahParams_.feedbackerHoldNote = cacheFx ("feedbackerHoldNote");
    wahParams_.feedbackerSensitivity = cacheFx ("feedbackerSensitivity");
    wahParams_.feedbackerSustain = cacheFx ("feedbackerSustain");
    wahParams_.feedbackerDuck = cacheFx ("feedbackerDuck");
    wahParams_.feedbackerHold = cacheFx ("feedbackerHold");
    wahParams_.feedbackerBloom = cacheFx ("feedbackerBloom");
    wahParams_.feedbackerResponse = cacheFx ("feedbackerResponse");
    wahParams_.feedbackerDrive = cacheFx ("feedbackerDrive");
    wahParams_.feedbackerTone = cacheFx ("feedbackerTone");
    wahParams_.feedbackerMix = cacheFx ("feedbackerMix");

    // Clean boost and IR polarity toggles.
    boostParams_.boostTabBypass = cacheFx ("boostTabBypass");
    boostParams_.boostBypass = cacheFx ("boostBypass");
    boostParams_.boostLevel = cacheFx ("boostLevel");
    boostParams_.irInvert0 = cacheFx ("irInvert0");
    boostParams_.irInvert1 = cacheFx ("irInvert1");
    boostParams_.reverbIrLeftInvert = cacheFx ("reverbIrLeftInvert");
    boostParams_.reverbIrRightInvert = cacheFx ("reverbIrRightInvert");

    // Instantiate all DSP modules
    dropTuner_ = std::make_unique<DropTuner>();
    noiseGate_ = std::make_unique<NoiseGate>();
    compressor_ = std::make_unique<Compressor>();
    acousticSim_ = std::make_unique<AcousticSim>();
    digitalCapo_ = std::make_unique<DigitalCapo>();
    impersonator_ = std::make_unique<Impersonator>();
    namModel_ = std::make_unique<NamModelLoader>();
    namPedal_ = std::make_unique<NamModelLoader>();
    irLoader_ = std::make_unique<IrLoader>();
    reverbIrLoader_ = std::make_unique<ReverbIrLoader>();
    preAmpEQ_ = std::make_unique<MultiBandEQ>();
    postAmpEQ_ = std::make_unique<PostAmpEQ>();
    postEffects_ = std::make_unique<PostEffects>();
    room_ = std::make_unique<RoomSim>();

    manualWah_ = std::make_unique<ManualWah>();
    autoWah_ = std::make_unique<AutoWah>();
    envFilter_ = std::make_unique<EnvelopeFilter>();
    feedbacker_ = std::make_unique<Feedbacker>();
    phaser_ = std::make_unique<Phaser>();
    cleanBoost_ = std::make_unique<CleanBoost>();
}

NAMBerryProcessor::~NAMBerryProcessor() = default;

//==============================================================================
void NAMBerryProcessor::prepareToPlay (double sampleRate, int maxSamplesPerBlock)
{
    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sampleRate;
    spec.maximumBlockSize = static_cast<juce::uint32>(maxSamplesPerBlock);
    spec.numChannels = static_cast<juce::uint32>(getTotalNumOutputChannels());

    dropTuner_->prepare(spec);
    noiseGate_->prepare(spec);
    compressor_->prepare(spec);
    acousticSim_->prepare(spec);
    digitalCapo_->prepare(spec);
    impersonator_->prepare(spec);

    const int initialPitchLatency = digitalCapo_->getReportedLatencySamples();
    setLatencySamples (initialPitchLatency);
    pendingLatencySamples_.store (initialPitchLatency);
    appliedLatencySamples_.store (initialPitchLatency);

    namModel_->prepare(spec);
    namPedal_->prepare(spec);
    irLoader_->prepare(spec);
    reverbIrLoader_->prepare(spec);
    preAmpEQ_->prepare(spec);
    postAmpEQ_->prepare(spec);
    preEqSpectrum_.prepare (sampleRate);
    postEqSpectrum_.prepare (sampleRate);
    postEffects_->prepare (spec);
    room_->prepare (spec);

    manualWah_->prepare (spec);
    autoWah_->prepare (spec);
    envFilter_->prepare (spec);
    feedbacker_->prepare (spec);
    phaser_->prepare (spec);
    cleanBoost_->prepare (spec);

    restoreSavedFiles();
}

void NAMBerryProcessor::releaseResources()
{
    // Release any resources here
}

void NAMBerryProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    // MIDI CC mappings first so a controller move takes effect in this block.
    // Mapped CCs write parameters through setValueNotifyingHost(); learn
    // bindings are parked for handleAsyncUpdate(). No notes are consumed here.
    midiControlMap_.handleMidiBuffer (midiMessages);

    // Clear unused output channels
    for (auto i = getTotalNumInputChannels(); i < getTotalNumOutputChannels(); ++i)
        buffer.clear (i, 0, buffer.getNumSamples());

    // Input gain (unity by default, so this is a no-op unless the user turns it up).
    {
        const float inputGain = apvts_.getRawParameterValue ("inputGain")->load();
        buffer.applyGain (juce::Decibels::decibelsToGain (inputGain));
    }

    //==============================================================================
    // Signal chain order (see docs/signal-chain.md):
    // Input → Tuner (detect) → Impersonator → Pitch (capo/drop) → NoiseGate →
    // Acoustic Sim → Wah / Auto-Wah / Envelope Filter → Feedbacker → Phaser →
    // Compressor → NAM Pedal → Pre-Amp EQ → Clean Boost → NAM Amp → Post-Amp EQ →
    // IR Loader → Post FX → Reverb IR → Room → Master
    //==============================================================================

    const bool preFxBypassed = apvts_.getRawParameterValue("preFxBypass")->load() > 0.5f;

    // 1. Tuner (detection/display only; the shared pitch stage does the shifting)
    if (auto* reference = apvts_.getRawParameterValue ("tuningReference"))
        dropTuner_->setReferenceFrequency (reference->load());

    dropTuner_->processBlock(buffer, midiMessages);

    // 2. Impersonator pickup shaper (after the tuner detector, before pitch)
    {
        const bool toNeck = apvts_.getRawParameterValue("impersonatorToNeck")->load() > 0.5f;

        impersonator_->setBypass (preFxBypassed
                                  || apvts_.getRawParameterValue("impersonatorBypass")->load() > 0.5f);
        impersonator_->setMode (toNeck ? Impersonator::Mode::bridgeToNeck
                                       : Impersonator::Mode::neckToBridge);
        impersonator_->setOutputLevelDb (apvts_.getRawParameterValue("impersonatorLevel")->load());
        impersonator_->processBlock (buffer, midiMessages);
    }

    // 3. Shared pitch stage for the digital capo and drop tuning
    {
        const bool pitchBypassed = apvts_.getRawParameterValue("capoBypass")->load() > 0.5f;
        const float semitones = apvts_.getRawParameterValue("capoFret")->load();
        const float mix = apvts_.getRawParameterValue("capoMix")->load() / 100.0f;

        digitalCapo_->setBypass (preFxBypassed || pitchBypassed);
        digitalCapo_->setSemitones (semitones);
        digitalCapo_->setMix (mix);
        digitalCapo_->processBlock (buffer, midiMessages);

        const int pitchLatency = digitalCapo_->getReportedLatencySamples();

        // Never call setLatencySamples() from the audio thread. Some hosts
        // respond by reconfiguring their audio stream, which can produce the
        // ALSA "broken pipe" errors seen when pitch was activated.
        if (pitchLatency != appliedLatencySamples_.load()
            && pitchLatency != pendingLatencySamples_.load())
        {
            pendingLatencySamples_.store (pitchLatency);
            triggerAsyncUpdate();
        }
    }

    // 4. Noise Gate
    {
        noiseGate_->setThresholdDb(apvts_.getRawParameterValue("gateThreshold")->load());
        noiseGate_->setAttackMs(apvts_.getRawParameterValue("gateAttack")->load());
        noiseGate_->setReleaseMs(apvts_.getRawParameterValue("gateRelease")->load());
        noiseGate_->setBypass(preFxBypassed
                              || apvts_.getRawParameterValue("gateBypass")->load() > 0.5f);
        noiseGate_->processBlock(buffer, midiMessages);
    }

    // 5. Acoustic Sim (Boss-style electric-to-acoustic modeling, before the
    // compressor so the sim shapes the raw pickup before dynamics). Engaging
    // the pedal also forces the distortion, EQ and IR stages off; that
    // bookkeeping runs on the message thread via handleAsyncUpdate().
    {
        const bool engaged = apvts_.getRawParameterValue("acousticSimBypass")->load() <= 0.5f;

        if (engaged != acousticSimEngaged_.load())
        {
            acousticSimEngaged_.store (engaged);
            triggerAsyncUpdate();
        }

        acousticSim_->setBypass (! engaged || preFxBypassed);
        acousticSim_->setMode (static_cast<AcousticSim::Mode> (
            static_cast<int> (apvts_.getRawParameterValue("acousticSimMode")->load())));
        acousticSim_->setTop (apvts_.getRawParameterValue("acousticSimTop")->load() * 0.01f);
        acousticSim_->setBody (apvts_.getRawParameterValue("acousticSimBody")->load() * 0.01f);
        acousticSim_->setPiezo (apvts_.getRawParameterValue("acousticSimPiezo")->load() * 0.01f);
        acousticSim_->setOutputLevelDb (apvts_.getRawParameterValue("acousticSimLevel")->load());

        acousticSim_->processBlock(buffer, midiMessages);
    }

    // 6. Envelope/Phase tab pedals (pre-amp, after the acoustic sim).
    {
        const auto value = [] (const std::atomic<float>* parameter)
        {
            return parameter != nullptr ? parameter->load() : 0.0f;
        };

        const bool sectionBypassed = value (wahParams_.envelopePhaseBypass) > 0.5f;

        // Manual/MIDI wah.
        manualWah_->setBypass (sectionBypassed || value (wahParams_.wahBypass) > 0.5f);
        manualWah_->setPosition (value (wahParams_.wahPosition));
        manualWah_->setQ (value (wahParams_.wahQ));
        manualWah_->setMix (value (wahParams_.wahMix));
        manualWah_->processBlock (buffer);

        // Timing-based auto-wah.
        autoWah_->setBypass (sectionBypassed || value (wahParams_.autoWahBypass) > 0.5f);
        autoWah_->setRate (value (wahParams_.autoWahRate));
        autoWah_->setDepth (value (wahParams_.autoWahDepth));
        autoWah_->setFreq (value (wahParams_.autoWahFreq));
        autoWah_->setQ (value (wahParams_.autoWahQ));
        autoWah_->setMix (value (wahParams_.autoWahMix));
        autoWah_->setWaveformSine (value (wahParams_.autoWahWave) > 0.5f);
        autoWah_->processBlock (buffer);

        // Dynamics-based envelope filter.
        envFilter_->setBypass (sectionBypassed || value (wahParams_.envFilterBypass) > 0.5f);
        envFilter_->setSensitivity (value (wahParams_.envFilterSensitivity));
        envFilter_->setDepth (value (wahParams_.envFilterDepth));
        envFilter_->setFreq (value (wahParams_.envFilterFreq));
        envFilter_->setQ (value (wahParams_.envFilterQ));
        envFilter_->setAttackMs (value (wahParams_.envFilterAttack));
        envFilter_->setReleaseMs (value (wahParams_.envFilterRelease));
        envFilter_->setUpMode (value (wahParams_.envFilterMode) > 0.5f);
        envFilter_->setMix (value (wahParams_.envFilterMix));
        envFilter_->processBlock (buffer);

        // Envelope-driven feedbacker. Runs before the phaser so the sustained
        // loop is swept by the phaser and the rest of the pre-amp chain.
        feedbacker_->setBypass (sectionBypassed || value (wahParams_.feedbackerBypass) > 0.5f);
        feedbacker_->setHoldNote (value (wahParams_.feedbackerHoldNote) > 0.5f);
        feedbacker_->setSensitivityPercent (value (wahParams_.feedbackerSensitivity));
        feedbacker_->setSustain (value (wahParams_.feedbackerSustain));
        feedbacker_->setDuck (value (wahParams_.feedbackerDuck));
        feedbacker_->setHoldMs (value (wahParams_.feedbackerHold));
        feedbacker_->setBloomMs (value (wahParams_.feedbackerBloom));
        feedbacker_->setResponsePercent (value (wahParams_.feedbackerResponse));
        feedbacker_->setDrive (value (wahParams_.feedbackerDrive));
        feedbacker_->setToneHz (value (wahParams_.feedbackerTone));
        feedbacker_->setMixPercent (value (wahParams_.feedbackerMix));
        feedbacker_->processBlock (buffer);

        // Phaser moved out of Post FX into the pre-amp position.
        phaser_->setBypass (sectionBypassed || value (wahParams_.phaserBypass) > 0.5f);
        phaser_->setRate (juce::jlimit (0.05f, 8.0f, value (wahParams_.phaserRate)));
        phaser_->setDepthPercent (value (wahParams_.phaserDepth));
        phaser_->setMixPercent (value (wahParams_.phaserMix));
        phaser_->processBlock (buffer);
    }

    // The Boost tab bypass gates its four stages without touching their
    // individual bypass parameters.
    const bool boostTabBypassed = boostParams_.boostTabBypass != nullptr
                               && boostParams_.boostTabBypass->load() > 0.5f;

    // 7. Compressor (Boost tab, before the pedal)
    {
        const bool compBypassed = apvts_.getRawParameterValue("compBypass")->load() > 0.5f;
        compressor_->setBypass(boostTabBypassed || compBypassed);
        compressor_->setAttackMs(apvts_.getRawParameterValue("compAttack")->load());
        compressor_->setReleaseMs(apvts_.getRawParameterValue("compRelease")->load());
        compressor_->setThresholdDb(apvts_.getRawParameterValue("compThreshold")->load());
        compressor_->setRatio(apvts_.getRawParameterValue("compRatio")->load());
        compressor_->setMakeupGainDb(apvts_.getRawParameterValue("compMakeup")->load());
        compressor_->setTightMode(apvts_.getRawParameterValue("compTight")->load() > 0.5f);
        compressor_->processBlock(buffer, midiMessages);
    }

    // 8. NAM Pedal / Preamp model (optional, bypassable) — runs before the amp section
    {
        const bool pedalBypassed = apvts_.getRawParameterValue("pedalBypass")->load() > 0.5f;
        if (!boostTabBypassed && !pedalBypassed && namPedal_->hasModel())
        {
            const float pedalGainDb = apvts_.getRawParameterValue("pedalGain")->load();
            const float pedalOutputDb = apvts_.getRawParameterValue("pedalOutput")->load();
            namPedal_->setBypass(false);
            namPedal_->setGain(juce::Decibels::decibelsToGain(pedalGainDb));
            namPedal_->setBass(apvts_.getRawParameterValue("pedalBass")->load());
            namPedal_->setMid(apvts_.getRawParameterValue("pedalMid")->load());
            namPedal_->setTreble(apvts_.getRawParameterValue("pedalTreble")->load());
            namPedal_->setOutputLevel(juce::Decibels::decibelsToGain(pedalOutputDb));
            namPedal_->processBlock(buffer, midiMessages);
        }
        else
        {
            namPedal_->setBypass(true);
        }
    }

    // 9. Pre-Amp EQ
    {
        const bool preEqBypassed = apvts_.getRawParameterValue("preEqBypass")->load() > 0.5f;
        preAmpEQ_->setBypass(boostTabBypassed || preEqBypassed);
        preAmpEQ_->setBandParameters(0,
            apvts_.getRawParameterValue("preEqFreq0")->load(),
            apvts_.getRawParameterValue("preEqGain0")->load(),
            apvts_.getRawParameterValue("preEqQ0")->load());
        preAmpEQ_->setBandParameters(1,
            apvts_.getRawParameterValue("preEqFreq1")->load(),
            apvts_.getRawParameterValue("preEqGain1")->load(),
            apvts_.getRawParameterValue("preEqQ1")->load());
        preAmpEQ_->setBandParameters(2,
            apvts_.getRawParameterValue("preEqFreq2")->load(),
            apvts_.getRawParameterValue("preEqGain2")->load(),
            apvts_.getRawParameterValue("preEqQ2")->load());
        preAmpEQ_->setOutputGainDb(apvts_.getRawParameterValue("preEqVolume")->load());
        preAmpEQ_->processBlock(buffer, midiMessages);
    }

    // 10. Clean Boost (transparent gain stage before the amp).
    {
        cleanBoost_->setBypass (boostTabBypassed
                                || (boostParams_.boostBypass != nullptr
                                    && boostParams_.boostBypass->load() > 0.5f));
        cleanBoost_->setLevelDb (boostParams_.boostLevel != nullptr
                                 ? boostParams_.boostLevel->load() : 0.0f);
        cleanBoost_->processBlock (buffer);
    }

    // 11. NAM Amp Model
    {
        const bool ampBypassed = apvts_.getRawParameterValue("ampBypass")->load() > 0.5f;
        const float ampGainDb = apvts_.getRawParameterValue("ampGain")->load();
        const float ampOutputDb = apvts_.getRawParameterValue("ampOutput")->load();
        namModel_->setBypass(ampBypassed);
        namModel_->setGain(juce::Decibels::decibelsToGain(ampGainDb));
        namModel_->setBass(apvts_.getRawParameterValue("ampBass")->load());
        namModel_->setMid(apvts_.getRawParameterValue("ampMid")->load());
        namModel_->setTreble(apvts_.getRawParameterValue("ampTreble")->load());
        namModel_->setPresence(apvts_.getRawParameterValue("ampPresence")->load());
        namModel_->setDepth(apvts_.getRawParameterValue("ampDepth")->load());
        namModel_->setOutputLevel(juce::Decibels::decibelsToGain(ampOutputDb));
        namModel_->processBlock(buffer, midiMessages);
    }

    // 12. Post-Amp EQ (8-band graphical EQ)
    {
        if (postEqParams_.bypass != nullptr)
            postAmpEQ_->setBypass (postEqParams_.bypass->load() > 0.5f);

        for (int band = 0; band < PostAmpEQ::kNumBands; ++band)
        {
            const auto slot = static_cast<size_t> (band);
            auto* frequency = postEqParams_.frequency[slot];
            auto* gain = postEqParams_.gain[slot];
            auto* q = postEqParams_.q[slot];
            auto* type = postEqParams_.type[slot];
            auto* on = postEqParams_.on[slot];

            if (frequency == nullptr || gain == nullptr || q == nullptr
                || type == nullptr || on == nullptr)
                continue;

            postAmpEQ_->setBandParameters (
                band, frequency->load(), gain->load(), q->load(),
                PostAmpEQ::bandTypeFromInt (static_cast<int> (type->load())),
                on->load() > 0.5f);
        }

        if (postEqParams_.highPassFrequency != nullptr && postEqParams_.highPassQ != nullptr
            && postEqParams_.highPassOn != nullptr && postEqParams_.highPassSlope != nullptr)
        {
            const float slopeChoice = postEqParams_.highPassSlope->load();
            const int slope = slopeChoice < 0.5f ? 12 : (slopeChoice < 1.5f ? 24 : 48);

            postAmpEQ_->setHighPassParameters (
                postEqParams_.highPassFrequency->load(),
                postEqParams_.highPassQ->load(),
                slope,
                postEqParams_.highPassOn->load() > 0.5f);
        }

        if (postEqParams_.lowPassFrequency != nullptr && postEqParams_.lowPassQ != nullptr
            && postEqParams_.lowPassOn != nullptr && postEqParams_.lowPassSlope != nullptr)
        {
            const float slopeChoice = postEqParams_.lowPassSlope->load();
            const int slope = slopeChoice < 0.5f ? 12 : (slopeChoice < 1.5f ? 24 : 48);

            postAmpEQ_->setLowPassParameters (
                postEqParams_.lowPassFrequency->load(),
                postEqParams_.lowPassQ->load(),
                slope,
                postEqParams_.lowPassOn->load() > 0.5f);
        }

        if (performanceModeParam_ == nullptr || performanceModeParam_->load() <= 0.5f)
            preEqSpectrum_.pushBlock (buffer);

        postAmpEQ_->processBlock(buffer, midiMessages);
    }

    // Post-EQ spectrum tap captures the shaped signal before the cabinet.
    // pushBlock only copies samples into a lock-free FIFO, and performance
    // mode skips both taps entirely.
    if (performanceModeParam_ == nullptr || performanceModeParam_->load() <= 0.5f)
        postEqSpectrum_.pushBlock (buffer);

    // 13. IR Loader (two IRs, crossfaded by one blend control)
    {
        const auto value = [] (const std::atomic<float>* parameter)
        {
            return parameter != nullptr ? parameter->load() : 0.0f;
        };

        const bool irBypassed = apvts_.getRawParameterValue("irBypass")->load() > 0.5f;
        irLoader_->setBypass(irBypassed);
        irLoader_->setBlend(apvts_.getRawParameterValue("irBlend")->load());
        irLoader_->setSlotInvert (0, value (boostParams_.irInvert0) > 0.5f);
        irLoader_->setSlotInvert (1, value (boostParams_.irInvert1) > 0.5f);
        irLoader_->processBlock(buffer, midiMessages);
    }

    // 14. Post effects
    {
        const auto& fx = postFxParams_;
        const auto value = [] (const std::atomic<float>* parameter)
        {
            return parameter != nullptr ? parameter->load() : 0.0f;
        };

        postEffects_->setBypass (value (fx.bypass) > 0.5f
            || (value (fx.chorusBypass) > 0.5f
                && value (fx.flangerBypass) > 0.5f
                && value (fx.delayBypass) > 0.5f
                && value (fx.reverbBypass) > 0.5f));

        postEffects_->setChorusBypass (value (fx.chorusBypass) > 0.5f);
        postEffects_->setChorusMix (value (fx.chorusMix));
        postEffects_->setChorusRate (value (fx.chorusRate));
        postEffects_->setChorusDepth (value (fx.chorusDepth));
        postEffects_->setChorusFeedback (value (fx.chorusFeedback));
        postEffects_->setChorusDelay (value (fx.chorusDelay));
        postEffects_->setChorusStereo (value (fx.chorusStereo) > 0.5f);

        postEffects_->setFlangerBypass (value (fx.flangerBypass) > 0.5f);
        postEffects_->setFlangerMix (value (fx.flangerMix));
        postEffects_->setFlangerRate (value (fx.flangerRate));
        postEffects_->setFlangerDepth (value (fx.flangerDepth));
        postEffects_->setFlangerManual (value (fx.flangerManual));
        postEffects_->setFlangerFeedback (value (fx.flangerFeedback));

        postEffects_->setDelayBypass (value (fx.delayBypass) > 0.5f);
        postEffects_->setDelayMix (value (fx.delayMix));
        postEffects_->setDelayTimeMs (value (fx.delayTimeMs));
        postEffects_->setDelayFeedback (value (fx.delayFeedback));
        postEffects_->setDelayPingPong (value (fx.delayPingPong) > 0.5f);
        postEffects_->setDelayTone (value (fx.delayTone));
        postEffects_->setDelayFuzz (value (fx.delayFuzz));

        postEffects_->setReverbBypass (value (fx.reverbBypass) > 0.5f);
        postEffects_->setReverbMix (value (fx.reverbMix));
        postEffects_->setReverbDecay (value (fx.reverbDecay));
        postEffects_->setReverbWidth (value (fx.reverbWidth));
        postEffects_->setReverbTone (value (fx.reverbTone));
        postEffects_->setReverbShimmer (value (fx.reverbShimmer) > 0.5f);

        postEffects_->processBlock(buffer, midiMessages);
    }

    // 15. Convolution reverb IR pedal. Two full stereo IRs run in parallel as
    // wet sends; the highest Mix crossfades the dry signal out. The whole Post
    // FX tab bypass also shuts this stage off.
    {
        const auto& fx = postFxParams_;
        const auto value = [] (const std::atomic<float>* parameter)
        {
            return parameter != nullptr ? parameter->load() : 0.0f;
        };

        reverbIrLoader_->setBypass (value (fx.bypass) > 0.5f
            || value (fx.reverbIrBypass) > 0.5f);
        reverbIrLoader_->setMix (0, value (fx.reverbIrLeftMix));
        reverbIrLoader_->setMix (1, value (fx.reverbIrRightMix));
        reverbIrLoader_->setLevelDb (value (fx.reverbIrLevel));

        reverbIrLoader_->setSlotInvert (0, value (boostParams_.reverbIrLeftInvert) > 0.5f);
        reverbIrLoader_->setSlotInvert (1, value (boostParams_.reverbIrRightInvert) > 0.5f);

        // Cutoff rewrites the IR waveform, so only the atomic is stored here;
        // the actual file reload happens on the message thread.
        const bool cutoffChanged =
            reverbIrLoader_->setCutoff (0, value (fx.reverbIrLeftCutoff))
            || reverbIrLoader_->setCutoff (1, value (fx.reverbIrRightCutoff));

        if (cutoffChanged)
            triggerAsyncUpdate();

        reverbIrLoader_->processBlock (buffer, midiMessages);
    }

    // 16. Room. A short dark ambience tail at the end of the chain, before the
    // fixed master trim. The raw parameter is cached with the other FX values
    // so nothing constructs parameter IDs on the audio thread.
    {
        const float amount = postFxParams_.roomAmount != nullptr
            ? postFxParams_.roomAmount->load() : 0.0f;
        room_->setAmount (amount * 0.01f);
        room_->processBlock (buffer);
    }

    // 17. Master output. A fixed +6 dB trim makes the plugin sit at a more
    // useful level without changing the saved Master value.
    {
        const float gainDb = apvts_.getRawParameterValue("masterOutput")->load();
        const float gain = juce::Decibels::decibelsToGain (gainDb + 6.0f);
        buffer.applyGain(gain);
    }
}

//==============================================================================
// The acoustic sim force-bypasses the distortion, EQ and IR stages when it is
// engaged. Stages the sim switched off are restored on disengagement unless
// the user changed them while the sim was on; a loaded preset is ground
// truth and clears this bookkeeping entirely.
void NAMBerryProcessor::syncAcousticSimChainState()
{
    static constexpr std::array<const char*, 6> managedIds {
        "pedalBypass", "ampBypass", "preEqBypass", "postEqBypass", "irBypass", "boostBypass"
    };

    const bool engaged = apvts_.getRawParameterValue("acousticSimBypass")->load() <= 0.5f;

    if (engaged == acousticSimEqSynced_)
        return;

    acousticSimEqSynced_ = engaged;

    for (size_t i = 0; i < managedIds.size(); ++i)
    {
        auto* param = apvts_.getParameter (managedIds[i]);

        if (param == nullptr)
            continue;

        if (engaged)
        {
            // Remember the stages that are currently on, then bypass them.
            const float current = param->getValue();

            if (current < 0.5f)
            {
                acousticSimSavedEq_[i] = current;
                param->setValueNotifyingHost (1.0f);
            }
            else
            {
                acousticSimSavedEq_[i].reset();
            }
        }
        else
        {
            // Restore only stages the sim switched off and the user left alone.
            if (acousticSimSavedEq_[i].has_value() && param->getValue() > 0.999f)
                param->setValueNotifyingHost (*acousticSimSavedEq_[i]);

            acousticSimSavedEq_[i].reset();
        }
    }
}

//==============================================================================
void NAMBerryProcessor::handleAsyncUpdate()
{
    syncAcousticSimChainState();
    reverbIrLoader_->applyPendingCutoffChanges();

    const int latency = pendingLatencySamples_.load();

    if (latency != appliedLatencySamples_.load())
    {
        setLatencySamples (latency);
        appliedLatencySamples_.store (latency);
    }
}

//==============================================================================
juce::AudioProcessorEditor* NAMBerryProcessor::createEditor()
{
    return new NAMBerryEditor(*this);
}

//==============================================================================
bool NAMBerryProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    // Only stereo in / stereo out for now
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;
    if (layouts.getMainInputChannelSet() != juce::AudioChannelSet::stereo())
        return false;
    return true;
}

//==============================================================================
void NAMBerryProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts_.copyState();
    state.setProperty ("fxVersion", kFxStateVersion, nullptr);
    std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destData);
}

void NAMBerryProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));
    if (xml != nullptr)
    {
        auto state = juce::ValueTree::fromXml (*xml);

        if (state.isValid())
        {
            const int version = static_cast<int> (state.getProperty ("fxVersion", 0));

            if (version < 2)
                migrateFxCamelCaseState (state);

            if (version < kPostFxStateVersion)
                migratePostFxRangeState (state);

            if (version < kIrStateVersion)
                migrateIrBlendState (state);

            if (version < 5)
                migratePostEqEightBandState (state);

            if (version < kPostEqStateVersion)
                migratePostEqBandTypeState (state);

            if (version < 7)
                migrateStereoImagerState (state);

            if (version < 8)
                migrateRoomState (state);

            if (version < 9)
                migrateReverbIrState (state);

            if (version < 10)
                migrateReverbIrStereoState (state);

            if (version < 11)
                migrateReverbIrCutoffState (state);

            if (version < kReverbIrLevelStateVersion)
                migrateReverbIrLevelState (state);

            if (version < kChorusStereoStateVersion)
                migrateChorusStereoState (state);

            if (version < kDelayToneStateVersion)
                migrateDelayCharacterState (state);

            if (version < kWahBoostStateVersion)
                migrateWahBoostState (state);

            if (version < kTabBypassStateVersion)
                migrateTabBypassState (state);

            if (version < kPhase90StateVersion)
                migratePhase90State (state);

            if (version < kFeedbackerStateVersion)
                migrateFeedbackerState (state);

            if (version < kReverbToneStateVersion)
                migrateReverbToneState (state);

            if (version < kFeedbackerResponseStateVersion)
                migrateFeedbackerResponseState (state);

            if (version < kPostEqBandEnableStateVersion)
                migratePostEqBandEnableState (state);

            if (version < kPostEqPassFilterStateVersion)
                migratePostEqPassFilterState (state);

            if (version < kReverbShimmerStateVersion)
                migrateReverbShimmerState (state);

            if (version < kPitchEngineStateVersion)
                migratePitchEngineState (state);

            apvts_.replaceState (state);

            // A freshly loaded preset is ground truth for the acoustic-sim
            // auto-off bookkeeping: drop any saved states, mark the sync
            // state as matching the loaded engage state and re-align the
            // edge detector so the next footswitch press behaves normally.
            acousticSimSavedEq_ = {};
            const bool simEngaged =
                apvts_.getRawParameterValue("acousticSimBypass")->load() <= 0.5f;
            acousticSimEqSynced_ = simEngaged;
            acousticSimEngaged_.store (simEngaged);
        }
    }
}

//==============================================================================
bool NAMBerryProcessor::loadNamModel (const juce::File& file)
{
    const bool loaded = namModel_->loadModel(file);

    if (loaded && settings_ != nullptr)
    {
        settings_->setValue ("ampModelPath", file.getFullPathName());
        settings_->saveIfNeeded();
    }

    return loaded;
}

bool NAMBerryProcessor::loadNamPedalModel (const juce::File& file)
{
    const bool loaded = namPedal_->loadModel(file);

    if (loaded && settings_ != nullptr)
    {
        settings_->setValue ("pedalModelPath", file.getFullPathName());
        settings_->saveIfNeeded();
    }

    return loaded;
}

bool NAMBerryProcessor::loadIr (int slot, const juce::File& file)
{
    const bool loaded = irLoader_->loadIr(slot, file);

    if (loaded && settings_ != nullptr)
    {
        settings_->setValue ("irSlot" + juce::String (slot) + "Path",
                             file.getFullPathName());
        settings_->saveIfNeeded();
    }

    return loaded;
}

bool NAMBerryProcessor::loadReverbIr (int slot, const juce::File& file)
{
    const bool loaded = reverbIrLoader_->loadIr (slot, file);

    if (loaded && settings_ != nullptr)
    {
        const juce::String key = slot == 0 ? "reverbIrLeftPath" : "reverbIrRightPath";
        settings_->setValue (key, file.getFullPathName());
        settings_->saveIfNeeded();
    }

    return loaded;
}

//==============================================================================
bool NAMBerryProcessor::savePreset (const juce::File& file)
{
    const auto target = file.hasFileExtension ("namberrypreset")
        ? file
        : file.withFileExtension ("namberrypreset");

    target.getParentDirectory().createDirectory();

    auto root = std::make_unique<juce::XmlElement> ("NAMBERRYPRESET");
    root->setAttribute ("version", 1);

    auto state = apvts_.copyState();
    state.setProperty ("fxVersion", kFxStateVersion, nullptr);

    if (auto stateXml = std::unique_ptr<juce::XmlElement> (state.createXml()))
        root->addChildElement (stateXml.release());

    auto* files = root->createNewChildElement ("FILES");

    auto addFile = [files] (const char* name, const juce::File& path)
    {
        if (path.existsAsFile())
            files->setAttribute (name, path.getFullPathName());
    };

    addFile ("amp", namModel_ != nullptr ? namModel_->getLoadedFile() : juce::File());
    addFile ("pedal", namPedal_ != nullptr ? namPedal_->getLoadedFile() : juce::File());

    if (irLoader_ != nullptr)
        for (int slot = 0; slot < IrLoader::kNumSlots; ++slot)
            addFile (("ir" + juce::String (slot)).toRawUTF8(),
                     irLoader_->getLoadedFile (slot));

    if (reverbIrLoader_ != nullptr)
        for (int slot = 0; slot < ReverbIrLoader::kNumSlots; ++slot)
        {
            const juce::String attribute = slot == 0 ? "reverbIrLeft" : "reverbIrRight";
            addFile (attribute.toRawUTF8(), reverbIrLoader_->getLoadedFile (slot));
        }

    if (! root->writeTo (target))
        return false;

    setPresetDirectory (target.getParentDirectory());
    return true;
}

bool NAMBerryProcessor::loadPreset (const juce::File& file)
{
    auto xml = juce::XmlDocument::parse (file);

    if (xml == nullptr || ! xml->hasTagName ("NAMBERRYPRESET"))
        return false;

    auto* params = xml->getChildByName ("PARAMETERS");

    if (params == nullptr)
        return false;

    juce::MemoryBlock stateBlock;
    copyXmlToBinary (*params, stateBlock);
    setStateInformation (stateBlock.getData(), static_cast<int> (stateBlock.getSize()));

    bool filesOk = true;

    if (auto* files = xml->getChildByName ("FILES"))
    {
        auto loadFile = [this, &filesOk, files] (const char* attribute,
                                                 std::function<bool (const juce::File&)> loader)
        {
            const auto path = files->getStringAttribute (attribute);

            if (path.isEmpty())
                return;

            const juce::File modelOrIr (path);

            if (! modelOrIr.existsAsFile() || ! loader (modelOrIr))
                filesOk = false;
        };

        loadFile ("amp", [this] (const juce::File& f) { return loadNamModel (f); });
        loadFile ("pedal", [this] (const juce::File& f) { return loadNamPedalModel (f); });

        for (int slot = 0; slot < IrLoader::kNumSlots; ++slot)
        {
            const auto attribute = "ir" + juce::String (slot);
            loadFile (attribute.toRawUTF8(),
                      [this, slot] (const juce::File& f) { return loadIr (slot, f); });
        }

        for (int slot = 0; slot < ReverbIrLoader::kNumSlots; ++slot)
        {
            // A v9 preset stored one reverb IR; load it into the left slot.
            juce::String attribute = slot == 0 ? "reverbIrLeft" : "reverbIrRight";
            if (slot == 0 && ! files->hasAttribute (attribute))
                attribute = "reverbIr";

            loadFile (attribute.toRawUTF8(),
                      [this, slot] (const juce::File& f)
                      {
                          return loadReverbIr (slot, f);
                      });
        }
    }

    setPresetDirectory (file.getParentDirectory());
    return filesOk;
}

juce::File NAMBerryProcessor::getPresetDirectory() const
{
    if (settings_ != nullptr)
    {
        const auto path = settings_->getValue ("lastPresetDirectory");

        if (path.isNotEmpty())
        {
            const juce::File directory (path);

            if (directory.isDirectory())
                return directory;
        }
    }

    const auto directory = juce::File::getSpecialLocation (
        juce::File::userApplicationDataDirectory)
            .getChildFile ("NAMBerry")
            .getChildFile ("Presets");

    directory.createDirectory();
    return directory;
}

void NAMBerryProcessor::setPresetDirectory (const juce::File& directory)
{
    if (settings_ == nullptr || ! directory.isDirectory())
        return;

    settings_->setValue ("lastPresetDirectory", directory.getFullPathName());
    settings_->saveIfNeeded();
}

void NAMBerryProcessor::restoreSavedFiles()
{
    if (settings_ == nullptr)
        return;

    auto restoreNam = [this] (const juce::String& key, bool pedal)
    {
        auto* loader = pedal ? namPedal_.get() : namModel_.get();

        if (loader == nullptr || loader->hasModel())
            return;

        const auto path = settings_->getValue (key);

        if (path.isEmpty())
            return;

        const juce::File file (path);

        if (file.existsAsFile())
        {
            if (pedal)
                loadNamPedalModel (file);
            else
                loadNamModel (file);
        }
    };

    restoreNam ("ampModelPath", false);
    restoreNam ("pedalModelPath", true);

    if (irLoader_ != nullptr)
    {
        for (int slot = 0; slot < IrLoader::kNumSlots; ++slot)
        {
            const auto path = settings_->getValue ("irSlot" + juce::String (slot) + "Path");

            if (path.isEmpty())
                continue;

            const juce::File file (path);

            if (file.existsAsFile())
                irLoader_->loadIr (slot, file);
        }
    }

    if (reverbIrLoader_ != nullptr)
    {
        for (int slot = 0; slot < ReverbIrLoader::kNumSlots; ++slot)
        {
            if (reverbIrLoader_->isLoaded (slot))
                continue;

            juce::String key = slot == 0 ? "reverbIrLeftPath" : "reverbIrRightPath";
            auto path = settings_->getValue (key);

            if (slot == 0 && path.isEmpty())
                path = settings_->getValue ("reverbIrPath");

            if (path.isEmpty())
                continue;

            const juce::File file (path);

            if (file.existsAsFile())
                reverbIrLoader_->loadIr (slot, file);
        }
    }
}

//==============================================================================
juce::File NAMBerryProcessor::getNamDirectory() const
{
    if (settings_ != nullptr)
    {
        const auto path = settings_->getValue ("lastAmpDirectory");

        if (path.isNotEmpty())
            return juce::File (path);

        // Migrate the old shared NAM root to the amp root.
        const auto legacy = settings_->getValue ("lastNamDirectory");

        if (legacy.isNotEmpty())
            return juce::File (legacy);
    }

    return juce::File::getSpecialLocation (juce::File::userHomeDirectory);
}

void NAMBerryProcessor::setNamDirectory (const juce::File& directory)
{
    if (settings_ != nullptr && directory.isDirectory())
    {
        settings_->setValue ("lastAmpDirectory", directory.getFullPathName());
        settings_->saveIfNeeded();
    }
}

juce::File NAMBerryProcessor::getPedalDirectory() const
{
    if (settings_ != nullptr)
    {
        const auto path = settings_->getValue ("lastPedalDirectory");

        if (path.isNotEmpty())
            return juce::File (path);

        // Until the user picks a pedal folder, start from the amp folder.
        const auto legacy = settings_->getValue ("lastNamDirectory");

        if (legacy.isNotEmpty())
            return juce::File (legacy);
    }

    return getNamDirectory();
}

void NAMBerryProcessor::setPedalDirectory (const juce::File& directory)
{
    if (settings_ != nullptr && directory.isDirectory())
    {
        settings_->setValue ("lastPedalDirectory", directory.getFullPathName());
        settings_->saveIfNeeded();
    }
}

juce::File NAMBerryProcessor::getIrDirectory() const
{
    if (settings_ != nullptr)
    {
        const auto path = settings_->getValue ("lastIrDirectory");

        if (path.isNotEmpty())
            return juce::File (path);
    }

    return juce::File::getSpecialLocation (juce::File::userHomeDirectory);
}

void NAMBerryProcessor::setIrDirectory (const juce::File& directory)
{
    if (settings_ != nullptr && directory.isDirectory())
    {
        settings_->setValue ("lastIrDirectory", directory.getFullPathName());
        settings_->saveIfNeeded();
    }
}

void NAMBerryProcessor::saveMidiMappings()
{
    if (settings_ != nullptr)
    {
        settings_->setValue ("midiMappings", midiControlMap_.toString());
        settings_->saveIfNeeded();
    }
}

juce::File NAMBerryProcessor::getReverbIrDirectory (int slot) const
{
    if (settings_ != nullptr)
    {
        const juce::String key = slot == 0
            ? "lastReverbIrLeftDirectory"
            : "lastReverbIrRightDirectory";

        for (const auto& pathKey : { key, juce::String ("lastReverbIrDirectory") })
        {
            const auto path = settings_->getValue (pathKey);

            if (path.isEmpty())
                continue;

            const juce::File directory (path);

            if (directory.isDirectory())
                return directory;
        }
    }

    // Until the user picks a reverb folder, start where cabinet IRs live.
    return getIrDirectory();
}

void NAMBerryProcessor::setReverbIrDirectory (int slot, const juce::File& directory)
{
    if (settings_ != nullptr && directory.isDirectory())
    {
        const juce::String key = slot == 0
            ? "lastReverbIrLeftDirectory"
            : "lastReverbIrRightDirectory";

        settings_->setValue (key, directory.getFullPathName());
        settings_->saveIfNeeded();
    }
}

} // namespace namberry

//==============================================================================
// JUCE Plugin Factory Function
//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new namberry::NAMBerryProcessor();
}
