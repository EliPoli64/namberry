# Licensing

NAMBerry is released under the **MIT licence**. The full text is in
[`LICENSE`](../LICENSE).

Third-party components keep their own terms. Before distributing a binary,
verify the obligations of every component you ship.

---

## Project licence

MIT covers the NAMBerry source code. It does not relicense JUCE, NeuralAudio,
Rubber Band, Signalsmith, NAM models or IR files.

## Third-party components

| Component | Use | Licence |
|---|---|---|
| **JUCE 8.0.6** | Plugin framework and DSP | AGPLv3 or commercial (dual) |
| **NeuralAudio** | NAM inference wrapper | MIT (Mike Oliphant) |
| **NeuralAmpModelerCore** | NAM model runtime (via NeuralAudio) | Its own upstream licence |
| **RTNeural** and other NeuralAudio submodules | Neural inference | Their own upstream licences |
| **Rubber Band Library** | Optional runtime pitch engine | GPL or commercial (Breakfast Quay) |
| **Signalsmith Stretch** | Fallback pitch engine | MIT (Signalsmith Audio) |
| **Signalsmith Linear** | Linear/FFT support | MIT (Signalsmith Audio) |
| **NAM model files** | User-supplied captures | Supplied by the user; not in this repository |
| **Cabinet/reverb IR files** | User-supplied IRs | Supplied by the user; not in this repository |

Upstream links:

- JUCE — https://juce.com
- NeuralAudio — https://github.com/mikeoliphant/NeuralAudio
- NeuralAmpModelerCore — https://github.com/sdatkinson/NeuralAmpModelerCore
- Rubber Band — https://breakfastquay.com/rubberband/
- Signalsmith Stretch — https://github.com/signalsmith-audio/signalsmith-stretch
- Signalsmith Linear — https://github.com/signalsmith-audio/linear

Read the upstream licence files in `JUCE/` and `deps/` for the exact terms that
apply to your build.

## JUCE

JUCE is dual-licensed. Distributing a closed-source binary under the commercial
licence requires a JUCE licence; otherwise the AGPLv3 applies. This repository
does not grant a JUCE licence.

## Rubber Band

Rubber Band is loaded dynamically at runtime when present. It is **not** bundled
in the repository or built by CMake. Shipping a binary together with
`librubberband` may trigger GPL obligations unless you hold a commercial Rubber
Band licence. The Stretch fallback exists so the plugin remains useful without
Rubber Band.

## Models and IRs

The repository intentionally contains **no** `.nam` models or IR files. Users
supply their own. Do not add third-party captures or IRs without confirming
their licence and asking the project owner.

## Redistribution checklist

1. Include the NAMBerry MIT `LICENSE`.
2. Include the JUCE licence notice and comply with AGPLv3 or hold a commercial
   licence.
3. Decide whether Rubber Band is bundled. If not, document it as optional.
4. Include NeuralAudio/Signalsmith notices as required by their licences.
5. Do not ship user models or IRs unless their terms allow it.
6. Check the upstream repositories for the exact version you built.
