#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_data_structures/juce_data_structures.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>
#include <optional>
#include "namberry/NamModelLoader.h"
#include "namberry/IrLoader.h"
#include "namberry/ReverbIrLoader.h"
#include "namberry/MultiBandEQ.h"
#include "namberry/PostAmpEQ.h"
#include "namberry/SignalSpectrum.h"
#include "namberry/DropTuner.h"
#include "namberry/DigitalCapo.h"
#include "namberry/Compressor.h"
#include "namberry/NoiseGate.h"
#include "namberry/Impersonator.h"
#include "namberry/AcousticSim.h"
#include "namberry/PostEffects.h"
#include "namberry/RoomSim.h"
#include "namberry/MidiControlMap.h"
#include "namberry/WahEffects.h"
#include "namberry/CleanBoost.h"
#include "namberry/Feedbacker.h"

namespace namberry {

class NAMBerryProcessor : public juce::AudioProcessor,
                          private juce::AsyncUpdater
{
public:
    NAMBerryProcessor();
    ~NAMBerryProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int maxSamplesPerBlock) override;
    void releaseResources() override;
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }

    /// MIDI input is consumed for CC parameter control ("MIDI learn") only;
    /// the plugin produces no MIDI and never gates on note data.
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Init"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    //==============================================================================
    juce::AudioProcessorValueTreeState& getValueTreeState() { return apvts_; }

    /// MIDI CC → parameter mappings shared by every effect section. The editor
    /// arms learn targets and reads mapping state from here; the map writes
    /// parameters directly from processBlock.
    MidiControlMap& getMidiControlMap() { return midiControlMap_; }

    // Model loading (called from editor drag-and-drop or file chooser)
    bool loadNamModel (const juce::File& file);
    bool loadNamPedalModel (const juce::File& file);
    bool loadIr (int slot, const juce::File& file);
    bool loadReverbIr (int slot, const juce::File& file);

    // Last-used folders, stored separately for amps, pedals and IR files.
    juce::File getNamDirectory() const;
    void setNamDirectory (const juce::File& directory);
    juce::File getPedalDirectory() const;
    void setPedalDirectory (const juce::File& directory);
    juce::File getIrDirectory() const;
    void setIrDirectory (const juce::File& directory);
    juce::File getReverbIrDirectory (int slot) const;
    void setReverbIrDirectory (int slot, const juce::File& directory);

    // Preset save/load: parameter state plus the current amp, pedal and IR paths.
    bool savePreset (const juce::File& file);
    bool loadPreset (const juce::File& file);
    juce::File getPresetDirectory() const;
    void setPresetDirectory (const juce::File& directory);

    // Restores the last selected amp/pedal model and IR files.
    void restoreSavedFiles();

    // Getters for editor display
    DropTuner* getDropTuner() { return dropTuner_.get(); }
    Compressor* getCompressor() { return compressor_.get(); }
    DigitalCapo* getDigitalCapo() { return digitalCapo_.get(); }
    NamModelLoader* getNamModel() { return namModel_.get(); }
    NamModelLoader* getNamPedal() { return namPedal_.get(); }
    IrLoader* getIrLoader() { return irLoader_.get(); }
    ReverbIrLoader* getReverbIrLoader() { return reverbIrLoader_.get(); }

    /// Live pre/post-EQ signal taps drawn on the Post EQ graph. The editor calls
    /// update() from its message-thread timer before reading the bins.
    SignalSpectrum& getPreEqSpectrum() { return preEqSpectrum_; }
    SignalSpectrum& getPostEqSpectrum() { return postEqSpectrum_; }

private:
    void handleAsyncUpdate() override;

    //==============================================================================
    // DSP Modules
    std::unique_ptr<DropTuner> dropTuner_;
    std::unique_ptr<NoiseGate> noiseGate_;
    std::unique_ptr<Compressor> compressor_;
    std::unique_ptr<AcousticSim> acousticSim_;
    std::unique_ptr<DigitalCapo> digitalCapo_;
    std::unique_ptr<Impersonator> impersonator_;
    std::unique_ptr<NamModelLoader> namModel_;
    std::unique_ptr<NamModelLoader> namPedal_;
    std::unique_ptr<IrLoader> irLoader_;
    std::unique_ptr<ReverbIrLoader> reverbIrLoader_;
    std::unique_ptr<MultiBandEQ> preAmpEQ_;
    std::unique_ptr<PostAmpEQ> postAmpEQ_;
    SignalSpectrum preEqSpectrum_;
    SignalSpectrum postEqSpectrum_;
    std::unique_ptr<PostEffects> postEffects_;
    std::unique_ptr<RoomSim> room_;

    // Wah/envelope/phaser/boost stages added for the new Envelope/Phase and
    // Boost tabs. The phaser moved out of PostEffects into the pre-amp chain.
    std::unique_ptr<ManualWah> manualWah_;
    std::unique_ptr<AutoWah> autoWah_;
    std::unique_ptr<EnvelopeFilter> envFilter_;
    std::unique_ptr<Feedbacker> feedbacker_;
    std::unique_ptr<Phaser> phaser_;
    std::unique_ptr<CleanBoost> cleanBoost_;

    //==============================================================================
    // Acoustic-sim auto-off bookkeeping. The edge detector runs on the audio
    // thread; the actual parameter flips happen in handleAsyncUpdate() on the
    // message thread.
    void syncAcousticSimChainState();

    std::atomic<bool> acousticSimEngaged_ { false };
    bool acousticSimEqSynced_ = false;
    std::array<std::optional<float>, 6> acousticSimSavedEq_;

    //==============================================================================
    juce::AudioProcessorValueTreeState apvts_;
    std::unique_ptr<juce::PropertiesFile> settings_;

    // MIDI CC parameter control. Mappings persist next to the last-used
    // directories; the table is loaded in the constructor and saved whenever
    // the map reports a change.
    MidiControlMap midiControlMap_;
    void saveMidiMappings();

    // Raw Post EQ parameter pointers cached once so processBlock never has to
    // build parameter-ID strings on the audio thread.
    struct CachedPostEqParams
    {
        std::atomic<float>* bypass = nullptr;
        std::array<std::atomic<float>*, PostAmpEQ::kNumBands> frequency {};
        std::array<std::atomic<float>*, PostAmpEQ::kNumBands> gain {};
        std::array<std::atomic<float>*, PostAmpEQ::kNumBands> q {};
        std::array<std::atomic<float>*, PostAmpEQ::kNumBands> type {};
        std::array<std::atomic<float>*, PostAmpEQ::kNumBands> on {};
        std::atomic<float>* highPassFrequency = nullptr;
        std::atomic<float>* highPassQ = nullptr;
        std::atomic<float>* highPassOn = nullptr;
        std::atomic<float>* highPassSlope = nullptr;
        std::atomic<float>* lowPassFrequency = nullptr;
        std::atomic<float>* lowPassQ = nullptr;
        std::atomic<float>* lowPassOn = nullptr;
        std::atomic<float>* lowPassSlope = nullptr;
    };

    CachedPostEqParams postEqParams_;

    // Post FX parameters are read every block too. Cache the raw pointers so
    // this section also avoids constructing parameter-ID strings on audio.
    struct CachedPostFxParams
    {
        std::atomic<float>* bypass = nullptr;
        std::atomic<float>* chorusBypass = nullptr;
        std::atomic<float>* chorusMix = nullptr;
        std::atomic<float>* chorusRate = nullptr;
        std::atomic<float>* chorusDepth = nullptr;
        std::atomic<float>* chorusFeedback = nullptr;
        std::atomic<float>* chorusDelay = nullptr;
        std::atomic<float>* chorusStereo = nullptr;
        std::atomic<float>* flangerBypass = nullptr;
        std::atomic<float>* flangerMix = nullptr;
        std::atomic<float>* flangerRate = nullptr;
        std::atomic<float>* flangerDepth = nullptr;
        std::atomic<float>* flangerManual = nullptr;
        std::atomic<float>* flangerFeedback = nullptr;
        std::atomic<float>* roomAmount = nullptr;
        std::atomic<float>* delayBypass = nullptr;
        std::atomic<float>* delayMix = nullptr;
        std::atomic<float>* delayTimeMs = nullptr;
        std::atomic<float>* delayFeedback = nullptr;
        std::atomic<float>* delayPingPong = nullptr;
        std::atomic<float>* delayTone = nullptr;
        std::atomic<float>* delayFuzz = nullptr;
        std::atomic<float>* reverbBypass = nullptr;
        std::atomic<float>* reverbMix = nullptr;
        std::atomic<float>* reverbDecay = nullptr;
        std::atomic<float>* reverbWidth = nullptr;
        std::atomic<float>* reverbTone = nullptr;
        std::atomic<float>* reverbShimmer = nullptr;
        std::atomic<float>* reverbIrBypass = nullptr;
        std::atomic<float>* reverbIrLeftMix = nullptr;
        std::atomic<float>* reverbIrRightMix = nullptr;
        std::atomic<float>* reverbIrLeftCutoff = nullptr;
        std::atomic<float>* reverbIrRightCutoff = nullptr;
        std::atomic<float>* reverbIrLevel = nullptr;
    };

    CachedPostFxParams postFxParams_;

    // Wah / auto-wah / envelope filter / phaser parameters. The phaser moved
    // out of PostEffects, so its parameters are cached here instead.
    struct CachedWahParams
    {
        std::atomic<float>* envelopePhaseBypass = nullptr;
        std::atomic<float>* wahBypass = nullptr;
        std::atomic<float>* wahPosition = nullptr;
        std::atomic<float>* wahQ = nullptr;
        std::atomic<float>* wahMix = nullptr;

        std::atomic<float>* autoWahBypass = nullptr;
        std::atomic<float>* autoWahRate = nullptr;
        std::atomic<float>* autoWahDepth = nullptr;
        std::atomic<float>* autoWahFreq = nullptr;
        std::atomic<float>* autoWahQ = nullptr;
        std::atomic<float>* autoWahMix = nullptr;
        std::atomic<float>* autoWahWave = nullptr;

        std::atomic<float>* envFilterBypass = nullptr;
        std::atomic<float>* envFilterSensitivity = nullptr;
        std::atomic<float>* envFilterDepth = nullptr;
        std::atomic<float>* envFilterFreq = nullptr;
        std::atomic<float>* envFilterQ = nullptr;
        std::atomic<float>* envFilterAttack = nullptr;
        std::atomic<float>* envFilterRelease = nullptr;
        std::atomic<float>* envFilterMode = nullptr;
        std::atomic<float>* envFilterMix = nullptr;

        std::atomic<float>* phaserBypass = nullptr;
        std::atomic<float>* phaserRate = nullptr;
        std::atomic<float>* phaserDepth = nullptr;
        std::atomic<float>* phaserMix = nullptr;

        std::atomic<float>* feedbackerBypass = nullptr;
        std::atomic<float>* feedbackerHoldNote = nullptr;
        std::atomic<float>* feedbackerSensitivity = nullptr;
        std::atomic<float>* feedbackerSustain = nullptr;
        std::atomic<float>* feedbackerDuck = nullptr;
        std::atomic<float>* feedbackerHold = nullptr;
        std::atomic<float>* feedbackerBloom = nullptr;
        std::atomic<float>* feedbackerResponse = nullptr;
        std::atomic<float>* feedbackerDrive = nullptr;
        std::atomic<float>* feedbackerTone = nullptr;
        std::atomic<float>* feedbackerMix = nullptr;
    };

    CachedWahParams wahParams_;

    // Clean boost and IR polarity toggles.
    struct CachedBoostParams
    {
        std::atomic<float>* boostTabBypass = nullptr;
        std::atomic<float>* boostBypass = nullptr;
        std::atomic<float>* boostLevel = nullptr;
        std::atomic<float>* irInvert0 = nullptr;
        std::atomic<float>* irInvert1 = nullptr;
        std::atomic<float>* reverbIrLeftInvert = nullptr;
        std::atomic<float>* reverbIrRightInvert = nullptr;
    };

    CachedBoostParams boostParams_;

    // Cached so processBlock can skip the spectrum tap in performance mode
    // without constructing a parameter-ID string.
    std::atomic<float>* performanceModeParam_ = nullptr;

    std::atomic<int> pendingLatencySamples_ { 0 };
    std::atomic<int> appliedLatencySamples_ { 0 };

    //==============================================================================
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NAMBerryProcessor)
};

} // namespace namberry
