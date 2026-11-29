#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <functional>

namespace namberry {

/// MIDI CC → parameter mapping ("MIDI learn") shared by every effect section.
///
/// Any parameter can be bound to any controller: moving that controller then
/// drives the parameter like a hardware knob. Mappings are one-to-one (a CC
/// drives at most one parameter and vice versa) and channel-agnostic, and
/// values map 0-127 onto the parameter's normalised range.
///
/// Threading contract:
/// - handleMidiBuffer() runs on the audio thread. A mapped CC writes its
///   parameter immediately through setValueNotifyingHost(); JUCE attachments
///   and host notification follow asynchronously. The CC scan parses raw MIDI
///   bytes so the audio thread never allocates.
/// - armLearn()/cancelLearn()/unmapParameter()/clearAll() run on the message
///   thread. A learn binding first seen on the audio thread is parked and
///   committed from handleAsyncUpdate() on the message thread.
/// - The mapping table is written only on the message thread; the audio thread
///   reads the cached per-CC parameter pointers, which are atomics.
class MidiControlMap : private juce::AsyncUpdater
{
public:
    static constexpr int kNumControlChanges = 128;

    MidiControlMap() = default;
    ~MidiControlMap() override;

    /// Resolves parameter IDs to parameters; must be set before use.
    void setParameterLookup (std::function<juce::RangedAudioParameter* (const juce::String&)> lookup);

    /// Invoked on the message thread after every mapping change (learn, unmap,
    /// clear) so the owner can persist the table.
    std::function<void()> onMappingsChanged;

    // Audio thread ----------------------------------------------------------

    /// Scans CC messages: while learn mode is armed the first CC binds to the
    /// armed parameter (and applies its value for immediate feedback),
    /// otherwise mapped CCs are applied to their parameter.
    void handleMidiBuffer (const juce::MidiBuffer& midi);

    // Message thread --------------------------------------------------------

    /// Arms the given parameter as the learn target: the next CC received
    /// binds to it and learn mode switches itself off.
    void armLearn (const juce::String& paramId);
    void cancelLearn();
    bool isLearning() const;
    juce::String getLearnTargetId() const;

    /// Removes every CC bound to this parameter. Returns true when a mapping
    /// was actually removed.
    bool unmapParameter (const juce::String& paramId);
    void clearAll();

    int getMappedCc (const juce::String& paramId) const;   // -1 when unmapped
    bool isMapped (const juce::String& paramId) const;
    int getNumMappings() const;

    /// Compact "cc:parameterId;cc:parameterId" form for persistence.
    juce::String toString() const;
    void fromString (const juce::String& data);

private:
    void handleAsyncUpdate() override;
    void applyMapping (int cc, const juce::String& paramId);
    void clearSlot (int cc);
    void notifyChanged();

    std::function<juce::RangedAudioParameter* (const juce::String&)> lookup_;

    // Message-thread view: parameter IDs per CC, used for lookups, menus and
    // serialization. Empty string = unmapped.
    std::array<juce::String, kNumControlChanges> ccParamIds_;

    // Audio-thread view: resolved parameter pointers per CC (nullptr = none).
    std::array<std::atomic<juce::RangedAudioParameter*>, kNumControlChanges> ccParams_ {};

    std::atomic<juce::RangedAudioParameter*> learnTargetParam_ { nullptr };
    juce::String learnTargetId_;
    std::atomic<bool> learning_ { false };

    // A learn binding parked by the audio thread until handleAsyncUpdate().
    std::atomic<int> pendingLearnCc_ { -1 };
    std::atomic<juce::RangedAudioParameter*> pendingLearnParam_ { nullptr };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiControlMap)
};

} // namespace namberry
