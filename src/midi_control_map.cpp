#include "namberry/MidiControlMap.h"

namespace namberry {

MidiControlMap::~MidiControlMap() = default;

void MidiControlMap::setParameterLookup (
    std::function<juce::RangedAudioParameter* (const juce::String&)> lookup)
{
    lookup_ = std::move (lookup);
}

//==============================================================================
void MidiControlMap::handleMidiBuffer (const juce::MidiBuffer& midi)
{
    for (const auto metadata : midi)
    {
        // Parse raw bytes so nothing on the audio thread allocates.
        if (metadata.numBytes < 3)
            continue;

        const auto status = metadata.data[0] & 0xf0;

        if (status != 0xb0)   // control change only
            continue;

        const int cc = metadata.data[1] & 0x7f;
        const float normalised = (metadata.data[2] & 0x7f) / 127.0f;

        if (learning_.load (std::memory_order_relaxed))
        {
            if (auto* target = learnTargetParam_.load (std::memory_order_relaxed))
            {
                // Park the binding for the message thread and apply the value
                // right away so the learn feedback is immediate.
                pendingLearnCc_.store (cc, std::memory_order_relaxed);
                pendingLearnParam_.store (target, std::memory_order_relaxed);
                triggerAsyncUpdate();
                target->setValueNotifyingHost (normalised);
                continue;
            }
        }

        if (auto* param = ccParams_[(size_t) cc].load (std::memory_order_relaxed))
            param->setValueNotifyingHost (normalised);
    }
}

//==============================================================================
void MidiControlMap::armLearn (const juce::String& paramId)
{
    auto* param = lookup_ != nullptr ? lookup_ (paramId) : nullptr;

    if (param == nullptr)
        return;

    learnTargetId_ = paramId;
    learnTargetParam_.store (param, std::memory_order_release);
    learning_.store (true, std::memory_order_release);
}

void MidiControlMap::cancelLearn()
{
    learning_.store (false, std::memory_order_relaxed);
    learnTargetParam_.store (nullptr, std::memory_order_release);
    learnTargetId_.clear();
    pendingLearnCc_.store (-1, std::memory_order_relaxed);
    pendingLearnParam_.store (nullptr, std::memory_order_release);
}

bool MidiControlMap::isLearning() const
{
    return learning_.load (std::memory_order_relaxed);
}

juce::String MidiControlMap::getLearnTargetId() const
{
    return learning_.load (std::memory_order_relaxed) ? learnTargetId_
                                                      : juce::String();
}

void MidiControlMap::handleAsyncUpdate()
{
    const int cc = pendingLearnCc_.exchange (-1, std::memory_order_relaxed);
    auto* param = pendingLearnParam_.exchange (nullptr, std::memory_order_release);

    // A re-armed learn target between park and commit means the user moved on:
    // drop the stale binding instead of mapping the wrong parameter.
    if (cc < 0 || param == nullptr || ! learning_.load (std::memory_order_relaxed)
        || param != learnTargetParam_.load (std::memory_order_relaxed))
        return;

    applyMapping (cc, learnTargetId_);
    learning_.store (false, std::memory_order_relaxed);
    learnTargetParam_.store (nullptr, std::memory_order_release);
    learnTargetId_.clear();
    notifyChanged();
}

//==============================================================================
void MidiControlMap::applyMapping (int cc, const juce::String& paramId)
{
    jassert (cc >= 0 && cc < kNumControlChanges && paramId.isNotEmpty());

    // One-to-one: drop the parameter's previous CC and the CC's previous
    // parameter before binding.
    for (int i = 0; i < kNumControlChanges; ++i)
        if (i != cc && ccParamIds_[(size_t) i] == paramId)
            clearSlot (i);

    ccParamIds_[(size_t) cc] = paramId;
    ccParams_[(size_t) cc].store (lookup_ != nullptr ? lookup_ (paramId) : nullptr,
                                  std::memory_order_release);
}

void MidiControlMap::clearSlot (int cc)
{
    ccParamIds_[(size_t) cc].clear();
    ccParams_[(size_t) cc].store (nullptr, std::memory_order_release);
}

bool MidiControlMap::unmapParameter (const juce::String& paramId)
{
    bool changed = false;

    for (int i = 0; i < kNumControlChanges; ++i)
    {
        if (ccParamIds_[(size_t) i] == paramId)
        {
            clearSlot (i);
            changed = true;
        }
    }

    if (changed)
        notifyChanged();

    return changed;
}

void MidiControlMap::clearAll()
{
    for (int i = 0; i < kNumControlChanges; ++i)
        clearSlot (i);

    notifyChanged();
}

int MidiControlMap::getMappedCc (const juce::String& paramId) const
{
    for (int i = 0; i < kNumControlChanges; ++i)
        if (ccParamIds_[(size_t) i] == paramId)
            return i;

    return -1;
}

bool MidiControlMap::isMapped (const juce::String& paramId) const
{
    return getMappedCc (paramId) >= 0;
}

int MidiControlMap::getNumMappings() const
{
    int count = 0;

    for (int i = 0; i < kNumControlChanges; ++i)
        if (ccParamIds_[(size_t) i].isNotEmpty())
            ++count;

    return count;
}

//==============================================================================
juce::String MidiControlMap::toString() const
{
    juce::String result;

    for (int i = 0; i < kNumControlChanges; ++i)
    {
        if (ccParamIds_[(size_t) i].isEmpty())
            continue;

        if (result.isNotEmpty())
            result << ";";

        result << i << ":" << ccParamIds_[(size_t) i];
    }

    return result;
}

void MidiControlMap::fromString (const juce::String& data)
{
    for (int i = 0; i < kNumControlChanges; ++i)
        clearSlot (i);

    for (const auto& entry : juce::StringArray::fromTokens (data, ";", ""))
    {
        const int separator = entry.indexOfChar (':');

        if (separator <= 0)
            continue;

        const int cc = entry.substring (0, separator).getIntValue();
        const auto paramId = entry.substring (separator + 1);

        // Silently skip entries that no longer resolve to a live parameter.
        if (cc >= 0 && cc < kNumControlChanges && paramId.isNotEmpty()
            && lookup_ != nullptr && lookup_ (paramId) != nullptr)
            applyMapping (cc, paramId);
    }

    notifyChanged();
}

void MidiControlMap::notifyChanged()
{
    if (onMappingsChanged != nullptr)
        onMappingsChanged();
}

} // namespace namberry
