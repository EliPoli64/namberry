---
name: audio-realtime-safety
description: Keep NAMBerry's audio thread safe — allocation, locks, parameter reads, latency, async work, denormals and smoothing. Use when editing processBlock or any DSP module.
---

# Audio real-time safety

The audio thread has a hard budget and a hard rule: **do no unbounded work**.
One allocation, lock or file read can cause a dropout.

## Never in `processBlock()`

- `new` / `delete` / `std::vector::resize` / `push_back`,
- `juce::String` construction (including parameter-ID strings),
- `std::mutex`, `juce::CriticalSection`, `ScopedLock`,
- file I/O or `juce::File` calls,
- logging (`DBG`, `std::cout`, `juce::Logger`),
- `setLatencySamples()`,
- `triggerAsyncUpdate()` in a loop or per sample,
- `MessageManager` calls,
- `prepare()` on a DSP module.

## Correct patterns in this codebase

### Read raw parameter atomics

```cpp
const float gainDb = apvts_.getRawParameterValue ("masterOutput")->load();
```

Do **not** call `getParameter(...)->getValue()` or build `"postEqBand" + i`
strings on audio.

### Cache pointers once

`PluginProcessor.h` has `CachedPostEqParams`, `CachedPostFxParams`,
`CachedWahParams`, `CachedBoostParams`. Follow that pattern for any hot section.

### Defer message-thread work

`NAMBerryProcessor` implements `juce::AsyncUpdater`:

- audio stores a pending value / edge,
- audio calls `triggerAsyncUpdate()`,
- `handleAsyncUpdate()` does the real work.

Current uses:

- `setLatencySamples()` for pitch,
- acoustic-sim bypass flips,
- Reverb IR cutoff file reload.

### Pre-allocate in `prepare()`

All delays, convolutions, filters, scratch buffers, FFT plans and coefficient
storage are sized in `prepare()`. `reset()` clears state without reallocating.

### Smooth audible changes

Use `juce::SmoothedValue` or a short crossfade for gain and mode switches. Never
hard-switch a gain that can click.

### Guard denormals

`juce::ScopedNoDenormals` at the processor `processBlock()` boundary.

### Keep output finite

Clamp or sanitize feedback paths. Tests stress extremes and randomized block
sizes; a NaN will fail them.

## Latency

- Only the pitch stage reports latency.
- Report it on the message thread.
- While pitch is inactive (bypass, 0 semitones, 0 % mix) report 0 and pass dry
  immediately.
- The standalone does not compensate; DAWs do.

## MIDI

`MidiControlMap::handleMidiBuffer()` scans raw MIDI at the top of
`processBlock()`. It writes parameters via `setValueNotifyingHost()`. Keep it
allocation-free. Learn bindings are parked for the message thread.

## Buffers and channels

- The plugin is stereo in / stereo out.
- NAM models are mono and stateful: sum to mono, run one instance, copy out.
- Clear unused output channels before processing.
- Do not assume the host block size is constant or a power of two.

## Review checklist

When reviewing an audio-path diff, ask:

- [ ] Is anything allocated or freed?
- [ ] Is a `juce::String` or `std::vector` created?
- [ ] Is there a lock or a `juce::File`?
- [ ] Is a parameter read through the non-raw API?
- [ ] Is `setLatencySamples()` or a message-loop call present?
- [ ] Are buffers sized in `prepare()`?
- [ ] Are frequencies clamped below Nyquist?
- [ ] Are gain/mode changes smoothed?
- [ ] Is bypass an exact passthrough where required?
- [ ] Can feedback run away or denormal?
- [ ] Is output finite at extremes?

## If you need shared state

Prefer, in order:

1. `std::atomic` for a scalar,
2. a pre-allocated single-producer/single-consumer FIFO,
3. `AsyncUpdater` for message-thread work,
4. a lock-free swap of a prepared object.

Do **not** add a mutex to the audio path.

## Related

- [Signal chain](signal-chain.md)
- [Feature implementation](feature-implementation.md)
- [Testing](testing.md)
