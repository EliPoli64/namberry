# New tweaks I want to introduce

- Create 2 new tabs: "envelope/phase", that has an auto-wah, a wah, and the phaser from the post FX; and "boost" with the pedal NAM, EQ, clean boost with -12 db to +12 db. The tab order is now pre FX, envelope/phase, boost, amp, IR, post EQ, post FX

- Make the plugin start on the amp screen

- Add phase shift buttons to IR loaders

- Add a Feedbacker pedal right before the compressor, that produces automatic feedback with controls: character (knob, flat to mid boost), and:

```markdown
The bloom and the duck should both be driven by the **input envelope**. The loop gain stops being a fixed knob and becomes a function of how hard you're playing.

## The behavior you want

| Guitar state | Loop gain | What happens |
|---|---|---|
| Playing / picking | drops below 1, **fast** (~10-30 ms) | Feedback is killed almost instantly |
| Quiet, note decaying | rises above 1, **slow** (~0.5-2 s) | Loop catches the tail and sustains it |
| Silence | stays above 1 | Ambient noise seeds a slow bloom |

Three details make it feel natural:

1. **Asymmetric smoothing**: ducking is fast and blooming is slow. Real amps behave this way, since the room takes time to build up.
2. **Hysteresis + hold**: the detector needs a high threshold to enter "playing" and a lower one plus a hold time to leave it. Without that, the decay of each note chatters the gain up and down.
3. **Pitch latching**: the pitch tracker only updates while you're playing, then freezes. The loop rings at the last note you played, like a string that keeps getting re-excited.

## Code

```cpp
#include <vector>
#include <cmath>
#include <random>

class Feedbacker {
public:
    // --- user parameters ---
    float fbIdle    = 1.15f;   // loop gain when quiet (>1 = self-sustaining)
    float fbPlaying = 0.35f;   // loop gain while playing (<1 = dies fast)
    float thHigh    = 0.03f;   // enter "playing" above this envelope (~ -30 dBFS)
    float thLow     = 0.01f;   // leave "playing" below this (~ -40 dBFS)
    float holdMs    = 120.0f;  // stay in "playing" this long after dropping below thLow
    float duckMs    = 15.0f;   // how fast feedback is killed
    float bloomMs   = 900.0f;  // how slowly feedback builds
    float drive     = 4.0f;
    float dampHz    = 3000.0f;
    float mix       = 0.6f;

    void prepare(double sampleRate) {
        fs = sampleRate;
        buf.assign(size_t(fs * 0.05), 0.0f);
        writePos = 0;
        updateCoefs();
        setFrequency(220.0f);
    }

    void updateCoefs() {
        auto tc = [&](float ms) { return 1.0f - std::exp(-1.0f / (0.001f * ms * float(fs))); };
        envAtk    = tc(1.0f);       // envelope follower: fast attack
        envRel    = tc(60.0f);      //                    medium release
        duckCoef  = tc(duckMs);
        bloomCoef = tc(bloomMs);
        holdSamples = int(0.001f * holdMs * fs);
        lpfCoef = 1.0f - std::exp(-2.0f * 3.14159265f * dampHz / float(fs));
    }

    void setFrequency(float hz) { targetDelay = float(fs / hz) - 1.0f; }

    // Call per sample. `x` is the DRY guitar input (detector must never hear the loop).
    float process(float x, PitchTracker* tracker = nullptr) {

        // 1. Envelope follower on the dry input
        float a = std::abs(x);
        env += (a > env ? envAtk : envRel) * (a - env);

        // 2. Playing detector with hysteresis + hold
        if (env > thHigh) {
            playing = true;
            holdCounter = holdSamples;
        } else if (env < thLow) {
            if (holdCounter > 0) --holdCounter;
            else playing = false;
        }

        // 3. Pitch latching: only listen while you're actually playing
        if (tracker && playing) {
            tracker->push(x);
            if (tracker->confident()) setFrequency(tracker->hz());
        }

        // 4. Loop gain: fast down, slow up
        float target = playing ? fbPlaying : fbIdle;
        fb += (target > fb ? bloomCoef : duckCoef) * (target - fb);

        delay += 0.001f * (targetDelay - delay);

        // 5. Fractional delay read
        float rp = float(writePos) - delay;
        if (rp < 0) rp += float(buf.size());
        size_t i0 = size_t(rp) % buf.size();
        size_t i1 = (i0 + 1) % buf.size();
        float y = buf[i0] + (rp - std::floor(rp)) * (buf[i1] - buf[i0]);

        // 6. In-loop shaping
        lpf += lpfCoef * (y - lpf);
        y = lpf;
        float dc = y - dcX + 0.995f * dcY;  dcX = y;  dcY = dc;  y = dc;
        y = std::tanh(drive * y) / drive;           // small-signal gain = 1, so fb IS the loop gain

        // 7. Close the loop, plus a whisper of noise so it can bloom from silence
        float seed = noise(rng) * 1e-5f;
        buf[writePos] = x + fb * y + seed;
        writePos = (writePos + 1) % buf.size();

        // Normalize the wet level (loop saturates at roughly fb/drive)
        float wet = y * drive;
        return x * (1.0f - mix) + wet * mix;
    }

private:
    double fs = 44100.0;
    std::vector<float> buf;
    size_t writePos = 0;
    float delay = 200, targetDelay = 200;
    float fb = 0.35f;
    float lpf = 0, lpfCoef = 0.3f, dcX = 0, dcY = 0;
    float env = 0, envAtk = 0, envRel = 0, duckCoef = 0, bloomCoef = 0;
    bool  playing = false;
    int   holdCounter = 0, holdSamples = 0;
    std::mt19937 rng{1234};
    std::uniform_real_distribution<float> noise{-1.0f, 1.0f};
};
```

The pitch tracker is just an interface here. Plug in YIN or autocorrelation:

```cpp
struct PitchTracker {
    void  push(float x);     // feed samples into a ring buffer, run detection every N samples
    bool  confident() const; // e.g. YIN aperiodicity < 0.15 and in guitar range 70-1200 Hz
    float hz() const;
};
```

## Tuning guide

- **Bloom feels too sudden**: lower `fbIdle` toward 1.02 and raise `bloomMs`. Growth rate depends on how far above 1 you are.
- **Feedback creeps in while you're still playing**: raise `holdMs` or `thLow`, or lower `fbPlaying`.
- **Feedback takes too long to die when you pick**: shorten `duckMs` or lower `fbPlaying` (0.2 is very aggressive).
- **Threshold depends on your pickups and input gain**: expose `thHigh` as a sensitivity knob, or auto-calibrate it from the noise floor.
- **Feedback comes in on the wrong pitch**: the tracker is probably latching onto a decaying, inharmonic tail. Only accept pitches while `env > thHigh`, which the code above already does.

## Ways to push it further

- **Octave or harmonic jump**: real feedback often jumps to the 2nd or 3rd harmonic as it blooms. Slowly modulate `targetDelay` by `/2` or `/1.5` over the bloom, or add a rectifier plus bandpass at `2f` in the loop.
- **Dynamic damping**: let `dampHz` fall as the loop grows, so the feedback starts thin and gets warmer, like a speaker cone loading up.
- **Wet ducking**: also reduce the wet level by a few dB while `playing`, so the loop never muddies your attack.
- **Proximity control**: expose an "Amp distance" knob that scales `fbIdle` and `bloomMs` together, so closer means faster and stronger.

```

