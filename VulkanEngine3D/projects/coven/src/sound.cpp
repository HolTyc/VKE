// Coven — sound synthesis + playback. See sound.hpp for the design rationale.
// This is the project's one miniaudio implementation TU (MINIAUDIO_IMPLEMENTATION),
// same split as the backrooms project's AudioSystem.cpp.

#define MINIAUDIO_IMPLEMENTATION
#include "sound.hpp"

#include <algorithm>
#include <cmath>
#include <functional>

namespace {

constexpr float kSR            = 44100.0f;
constexpr float kPi            = 3.14159265358979323846f;
constexpr float kTwoPi         = 6.28318530717958647692f;
constexpr float kAmbienceLevel = 0.35f; // ambience never competes with SFX

// ---------------------------------------------------------------- synth kit
//
// Every clip is a handful of additive sine/noise layers into a small mono
// float buffer, tanh-limited to a consistent loudness at the end. Nothing
// here is meant to be "musical" in a deep sense — just distinct, readable
// shapes so each spell/event has its own recognizable character.

struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed ? seed : 1u) {}
    float next() {   // -1..1
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        return static_cast<int32_t>(s) / 2147483648.0f;
    }
    float next01() { return next() * 0.5f + 0.5f; }
};

using Env = std::function<float(float)>; // shape over x in [0,1)

size_t at(float seconds) { return size_t(std::max(0.0f, seconds) * kSR); }

std::vector<float> makeBuf(float seconds) {
    return std::vector<float>(std::max<size_t>(1, at(seconds)), 0.0f);
}

// Adds a sine sweeping f0->f1 (Hz, linear) for n samples starting at sample
// `off`, shaped by env(x). Mixed additively so layers stack.
void addTone(std::vector<float>& buf, size_t off, size_t n, float f0, float f1, float amp,
            const Env& env) {
    double phase = 0.0;
    for (size_t i = 0; i < n && off + i < buf.size(); ++i) {
        float x = float(i) / float(std::max<size_t>(1, n - 1));
        float f = f0 + (f1 - f0) * x;
        buf[off + i] += float(std::sin(phase)) * amp * env(x);
        phase += double(kTwoPi) * double(f) / double(kSR);
    }
}

// Adds amplitude-shaped noise for n samples, optionally darkened by a
// one-pole lowpass (0 = bright/white, closer to 1 = duller/whoosh-like).
void addNoise(std::vector<float>& buf, size_t off, size_t n, Rng& rng, float amp,
             const Env& env, float lowpass = 0.0f) {
    float lp = 0.0f;
    for (size_t i = 0; i < n && off + i < buf.size(); ++i) {
        float x = float(i) / float(std::max<size_t>(1, n - 1));
        float w = rng.next();
        lp += (w - lp) * (1.0f - lowpass);
        float s = lowpass > 0.0f ? lp : w;
        buf[off + i] += s * amp * env(x);
    }
}

// Envelope shapes ------------------------------------------------------------
Env envPluck(float attack) {   // fast attack, curved decay to ~0
    return [attack](float x) {
        if (x < attack) return x / attack;
        float d = (x - attack) / std::max(0.001f, 1.0f - attack);
        return std::pow(std::max(0.0f, 1.0f - d), 1.6f);
    };
}
Env envSwell(float attack, float release) {  // slow in, hold, slow out
    return [attack, release](float x) {
        if (x < attack) return x / attack;
        if (x > 1.0f - release) return std::max(0.0f, (1.0f - x) / release);
        return 1.0f;
    };
}

void finalize(std::vector<float>& buf, float ceiling = 0.85f) {
    float peak = 0.0f;
    for (float s : buf) peak = std::max(peak, std::fabs(s));
    float g = peak > 1e-4f ? std::min(6.0f, ceiling / peak) : 1.0f;
    for (float& s : buf) s = std::tanh(s * g);
}

// -------------------------------------------------------------------- clips

std::vector<float> synthCastEmber() {   // fire bolt: warm punchy whump
    auto buf = makeBuf(0.34f);
    Rng rng(101);
    addTone(buf, 0, at(0.20f), 620.0f, 190.0f, 0.55f, envPluck(0.04f));
    addNoise(buf, 0, at(0.16f), rng, 0.40f, envPluck(0.03f), 0.55f);
    finalize(buf);
    return buf;
}

std::vector<float> synthCastGale() {   // blade fan: three quick airy swishes
    auto buf = makeBuf(0.30f);
    Rng rng(102);
    for (int k = 0; k < 3; ++k) {
        size_t off = at(0.05f * float(k));
        addNoise(buf, off, at(0.10f), rng, 0.42f, envPluck(0.02f), 0.15f);
        addTone(buf, off, at(0.08f), 1000.0f - 120.0f * float(k), 700.0f - 120.0f * float(k),
                0.22f, envPluck(0.02f));
    }
    finalize(buf);
    return buf;
}

std::vector<float> synthCastBloom() {   // heal burst: warm ascending soft chime
    auto buf = makeBuf(0.60f);
    const float notes[3] = {440.00f, 554.37f, 659.25f}; // A4 C#5 E5
    for (int k = 0; k < 3; ++k) {
        size_t off = at(0.06f * float(k));
        addTone(buf, off, at(0.42f), notes[k], notes[k], 0.30f, envSwell(0.18f, 0.55f));
    }
    finalize(buf, 0.75f);
    return buf;
}

std::vector<float> synthCastWisp() {   // quicken: sparkly higher shimmer
    auto buf = makeBuf(0.42f);
    const float notes[3] = {784.00f, 987.77f, 1174.66f}; // G5 B5 D6
    for (int k = 0; k < 3; ++k) {
        size_t off = at(0.035f * float(k));
        addTone(buf, off, at(0.30f), notes[k], notes[k] * 1.02f, 0.22f, envSwell(0.05f, 0.55f));
    }
    Env shimmerBase = envSwell(0.05f, 0.6f);
    addTone(buf, 0, at(0.40f), 1500.0f, 1500.0f, 0.10f,
           [shimmerBase](float x) { return (0.5f + 0.5f * std::sin(x * kTwoPi * 6.0f)) * shimmerBase(x); });
    finalize(buf, 0.7f);
    return buf;
}

std::vector<float> synthCastThorn() {   // root vines: low wooden creak + thud
    auto buf = makeBuf(0.46f);
    Rng rng(105);
    addTone(buf, 0, at(0.30f), 95.0f, 68.0f, 0.55f, envPluck(0.03f));
    addNoise(buf, at(0.03f), at(0.38f), rng, 0.20f, envSwell(0.15f, 0.5f), 0.85f);
    finalize(buf);
    return buf;
}

std::vector<float> synthCastFrost() {   // frost field: icy tinkle + cold swell
    auto buf = makeBuf(0.46f);
    Rng rng(106);
    const float notes[3] = {1760.0f, 2093.0f, 2637.0f};
    for (int k = 0; k < 3; ++k) {
        size_t off = at(0.05f + 0.07f * float(k));
        addTone(buf, off, at(0.14f), notes[k], notes[k] * 0.97f, 0.16f, envPluck(0.06f));
    }
    addNoise(buf, 0, at(0.42f), rng, 0.22f, envSwell(0.12f, 0.6f), 0.55f);
    finalize(buf, 0.75f);
    return buf;
}

std::vector<float> synthCastAldous() {   // time stop: deep reality-warp boom + shimmer
    auto buf = makeBuf(1.1f);
    Rng rng(107);
    addTone(buf, 0, at(0.9f), 58.0f, 34.0f, 0.75f, envSwell(0.05f, 0.85f));
    addNoise(buf, 0, at(1.0f), rng, 0.30f, envSwell(0.25f, 0.6f), 0.75f);
    addTone(buf, at(0.1f), at(0.9f), 2600.0f, 900.0f, 0.10f, envSwell(0.3f, 0.5f));
    finalize(buf, 0.85f);
    return buf;
}

std::vector<float> synthCastKamnous() {   // war chant: rousing horn + call-to-arms hits
    auto buf = makeBuf(0.9f);
    Rng rng(108);
    const float notes[3] = {220.00f, 277.18f, 329.63f};
    for (float note : notes)
        addTone(buf, 0, at(0.55f), note, note, 0.22f, envSwell(0.06f, 0.7f));
    addNoise(buf, 0, at(0.05f), rng, 0.50f, envPluck(0.15f), 0.10f);
    addNoise(buf, at(0.16f), at(0.05f), rng, 0.45f, envPluck(0.15f), 0.10f);
    finalize(buf, 0.85f);
    return buf;
}

std::vector<float> synthImpact() {   // bolt hits a wizard: sharp crack + low thud
    auto buf = makeBuf(0.18f);
    Rng rng(109);
    addNoise(buf, 0, at(0.06f), rng, 0.55f, envPluck(0.10f), 0.05f);
    addTone(buf, 0, at(0.14f), 150.0f, 85.0f, 0.45f, envPluck(0.06f));
    finalize(buf);
    return buf;
}

std::vector<float> synthBlastResolve() {   // root/frost telegraph landing: soft whump
    auto buf = makeBuf(0.32f);
    Rng rng(110);
    addNoise(buf, 0, at(0.28f), rng, 0.42f, envSwell(0.03f, 0.7f), 0.7f);
    addTone(buf, 0, at(0.22f), 130.0f, 80.0f, 0.30f, envPluck(0.08f));
    finalize(buf);
    return buf;
}

std::vector<float> synthDeath() {   // a wizard falls: descending mournful tone
    auto buf = makeBuf(0.75f);
    Rng rng(111);
    addTone(buf, 0, at(0.65f), 300.0f, 65.0f, 0.5f, envSwell(0.03f, 0.85f));
    addNoise(buf, 0, at(0.5f), rng, 0.18f, envSwell(0.02f, 0.9f), 0.8f);
    finalize(buf);
    return buf;
}

std::vector<float> synthRecruit() {   // a wizard joins: bright ascending bell arpeggio
    auto buf = makeBuf(0.55f);
    const float notes[3] = {523.25f, 659.25f, 783.99f}; // C5 E5 G5
    for (int k = 0; k < 3; ++k) {
        size_t off = at(0.09f * float(k));
        addTone(buf, off, at(0.30f), notes[k], notes[k], 0.35f, envPluck(0.02f));
    }
    finalize(buf, 0.8f);
    return buf;
}

std::vector<float> synthVictory() {
    auto buf = makeBuf(1.5f);
    Rng rng(113);
    const float notes[4] = {392.00f, 523.25f, 659.25f, 784.00f}; // G4 C5 E5 G5
    for (int k = 0; k < 4; ++k) {
        size_t off = at(0.10f * float(k));
        addTone(buf, off, at(1.1f), notes[k], notes[k], 0.24f, envSwell(0.25f, 0.55f));
    }
    addNoise(buf, at(0.5f), at(0.9f), rng, 0.10f, envSwell(0.3f, 0.6f), 0.15f);
    finalize(buf, 0.85f);
    return buf;
}

std::vector<float> synthDefeat() {
    auto buf = makeBuf(1.5f);
    Rng rng(114);
    addTone(buf, 0, at(1.3f), 330.0f, 155.0f, 0.30f, envSwell(0.15f, 0.7f));
    addTone(buf, 0, at(1.3f), 311.0f, 148.0f, 0.26f, envSwell(0.15f, 0.7f)); // detuned -> uneasy beating
    addNoise(buf, 0, at(1.2f), rng, 0.16f, envSwell(0.2f, 0.7f), 0.85f);
    finalize(buf, 0.8f);
    return buf;
}

std::vector<float> synthUiClick() {
    auto buf = makeBuf(0.05f);
    addTone(buf, 0, at(0.045f), 1000.0f, 850.0f, 0.4f, envPluck(0.15f));
    finalize(buf, 0.6f);
    return buf;
}

std::vector<float> synthUiConfirm() {
    auto buf = makeBuf(0.16f);
    addTone(buf, 0, at(0.06f), 700.0f, 700.0f, 0.35f, envPluck(0.12f));
    addTone(buf, at(0.06f), at(0.08f), 1050.0f, 1050.0f, 0.35f, envPluck(0.12f));
    finalize(buf, 0.65f);
    return buf;
}

// Ambient bed: brown-noise wind that "breathes" (same recipe family as the
// backrooms project's synthesized rumble), reparametrized per map. Generates
// dur+tail seconds and folds the tail onto the head with an equal-power
// crossfade so the returned dur-second buffer loops with no audible seam.
std::vector<float> synthAmbience(bool graveyard) {
    const float dur = 7.0f, tail = 0.4f;
    const size_t N = at(dur), T = at(tail);
    std::vector<float> raw(N + T, 0.0f);
    Rng rng(graveyard ? 9001u : 9002u);
    float brown = 0.0f, dark = 0.0f;
    for (size_t i = 0; i < raw.size(); ++i) {
        float t = float(i) / kSR;
        float w = rng.next();
        brown = (brown + w * 0.02f) * 0.997f;
        float breathe = 0.75f + 0.25f * std::sin(t * kTwoPi * (graveyard ? 0.028f : 0.045f));
        float s = brown * (graveyard ? 0.60f : 0.40f) * breathe;
        if (graveyard) {
            dark += (brown - dark) * 0.01f;
            s += dark * 0.35f;
            s += 0.045f * std::sin(t * kTwoPi * 54.0f) + 0.040f * std::sin(t * kTwoPi * 54.6f);
        } else {
            // sparse soft two-note chirps, roughly every couple of seconds
            const float cellLen = 2.6f;
            float cellT = std::fmod(t, cellLen);
            uint32_t cell = uint32_t(t / cellLen);
            Rng chirpRng(cell * 2654435761u ^ 0x51ED270Bu);
            bool has = chirpRng.next01() < 0.55f;
            float onset = 0.3f + chirpRng.next01() * 1.8f;
            float chirpF = 2200.0f + chirpRng.next01() * 900.0f;
            if (has && cellT > onset && cellT < onset + 0.12f) {
                float x = (cellT - onset) / 0.12f;
                s += std::sin(t * kTwoPi * chirpF) * 0.05f * std::sin(x * kPi);
            }
        }
        raw[i] = s;
    }
    std::vector<float> out(raw.begin(), raw.begin() + N);
    for (size_t k = 0; k < T; ++k) {
        float a = float(k) / float(T);
        float fadeOutHead = std::cos(a * 1.57079633f);
        float fadeInTail  = std::sin(a * 1.57079633f);
        out[k] = out[k] * fadeOutHead + raw[N + k] * fadeInTail;
    }
    finalize(out, 0.5f);
    return out;
}

} // namespace

// ------------------------------------------------------------------- Sfx

Sfx::~Sfx() { shutdown(); }

void Sfx::buildClip(Clip clip, std::vector<float> pcm) {
    Bank& bank = banks_[size_t(clip)];
    bank.pcm = std::move(pcm);
    for (auto& v : bank.voices) {
        if (ma_audio_buffer_ref_init(ma_format_f32, 1, bank.pcm.data(),
                                     ma_uint64(bank.pcm.size()), &v.ref) != MA_SUCCESS)
            continue;
        v.ref.sampleRate = ma_uint32(kSR); // ma_audio_buffer_ref_init leaves this at 0;
                                           // the engine resamples per-voice off this field.
        if (ma_sound_init_from_data_source(&engine_, &v.ref, MA_SOUND_FLAG_NO_SPATIALIZATION,
                                           nullptr, &v.sound) != MA_SUCCESS) {
            ma_audio_buffer_ref_uninit(&v.ref);
            continue;
        }
        v.ready = true;
    }
}

void Sfx::init() {
    if (running_) return;
    if (ma_engine_init(nullptr, &engine_) != MA_SUCCESS) return;
    running_ = true;

    buildClip(Clip::CastEmber,    synthCastEmber());
    buildClip(Clip::CastGale,     synthCastGale());
    buildClip(Clip::CastBloom,    synthCastBloom());
    buildClip(Clip::CastWisp,     synthCastWisp());
    buildClip(Clip::CastThorn,    synthCastThorn());
    buildClip(Clip::CastFrost,    synthCastFrost());
    buildClip(Clip::CastAldous,   synthCastAldous());
    buildClip(Clip::CastKamnous,  synthCastKamnous());
    buildClip(Clip::Impact,       synthImpact());
    buildClip(Clip::BlastResolve, synthBlastResolve());
    buildClip(Clip::Death,        synthDeath());
    buildClip(Clip::Recruit,      synthRecruit());
    buildClip(Clip::Victory,      synthVictory());
    buildClip(Clip::Defeat,       synthDefeat());
    buildClip(Clip::UiClick,      synthUiClick());
    buildClip(Clip::UiConfirm,    synthUiConfirm());

    ambPcm_[0] = synthAmbience(false);
    ambPcm_[1] = synthAmbience(true);
    bool ambOk = true;
    for (int i = 0; i < 2; ++i) {
        if (ma_audio_buffer_ref_init(ma_format_f32, 1, ambPcm_[i].data(),
                                     ma_uint64(ambPcm_[i].size()), &ambRef_[i]) != MA_SUCCESS) {
            ambOk = false;
            continue;
        }
        ambRef_[i].sampleRate = ma_uint32(kSR);
        ma_uint32 flags = MA_SOUND_FLAG_NO_SPATIALIZATION | MA_SOUND_FLAG_NO_PITCH;
        if (ma_sound_init_from_data_source(&engine_, &ambRef_[i], flags, nullptr, &ambSound_[i]) != MA_SUCCESS) {
            ma_audio_buffer_ref_uninit(&ambRef_[i]);
            ambOk = false;
            continue;
        }
        ma_sound_set_looping(&ambSound_[i], MA_TRUE);
        ma_sound_set_volume(&ambSound_[i], 0.0f);
        ma_sound_start(&ambSound_[i]);
    }
    ambReady_ = ambOk;
}

void Sfx::shutdown() {
    if (!running_) return;
    for (auto& bank : banks_)
        for (auto& v : bank.voices)
            if (v.ready) {
                ma_sound_uninit(&v.sound);
                ma_audio_buffer_ref_uninit(&v.ref);
                v.ready = false;
            }
    if (ambReady_)
        for (int i = 0; i < 2; ++i) {
            ma_sound_uninit(&ambSound_[i]);
            ma_audio_buffer_ref_uninit(&ambRef_[i]);
        }
    ambReady_ = false;
    ma_engine_uninit(&engine_);
    running_ = false;
}

uint32_t Sfx::rngNext() {
    rngState_ ^= rngState_ << 13;
    rngState_ ^= rngState_ >> 17;
    rngState_ ^= rngState_ << 5;
    return rngState_;
}

void Sfx::playVoice(Bank& bank, float pan, float volume) {
    int idx = -1;
    for (int i = 0; i < kVoices; ++i)
        if (bank.voices[i].ready && !ma_sound_is_playing(&bank.voices[i].sound)) { idx = i; break; }
    if (idx < 0) {   // every voice busy: steal round-robin rather than drop the sound
        idx = bank.next;
        bank.next = (bank.next + 1) % kVoices;
    }
    Voice& v = bank.voices[idx];
    if (!v.ready) return;

    float jitter = 1.0f + (float(rngNext() % 2001) / 1000.0f - 1.0f) * 0.035f; // +-3.5%
    ma_sound_seek_to_pcm_frame(&v.sound, 0);
    ma_sound_set_volume(&v.sound, std::clamp(volume, 0.0f, 1.5f) * masterVolume_);
    ma_sound_set_pan(&v.sound, std::clamp(pan, -1.0f, 1.0f));
    ma_sound_set_pitch(&v.sound, jitter);
    ma_sound_start(&v.sound);
}

void Sfx::play(Clip clip, const glm::vec3& worldPos, float gain) {
    if (!running_) return;
    glm::vec3 d = worldPos - focus_;
    float side = d.x * right_.x + d.z * right_.z;         // signed offset along screen-right
    float dist = std::sqrt(d.x * d.x + d.z * d.z);
    float span = std::max(1.0f, spanHalf_);
    float pan  = std::clamp(side / span, -1.0f, 1.0f) * 0.85f;
    float atten = std::clamp(1.0f - dist / (span * 2.2f), 0.35f, 1.0f);
    playVoice(banks_[size_t(clip)], pan, gain * atten);
}

void Sfx::playUi(Clip clip, float gain) {
    if (!running_) return;
    playVoice(banks_[size_t(clip)], 0.0f, gain);
}

void Sfx::update(float dt, const glm::vec3& focus, const glm::vec3& listenerRight, float spanHalf) {
    focus_ = focus;
    right_ = listenerRight;
    spanHalf_ = std::max(4.0f, spanHalf);
    if (!running_ || !ambReady_) return;
    float k = std::clamp(dt * 1.1f, 0.0f, 1.0f);
    for (int i = 0; i < 2; ++i) {
        float target = (i == ambMap_) ? 1.0f : 0.0f;
        ambBlend_[i] += (target - ambBlend_[i]) * k;
        ma_sound_set_volume(&ambSound_[i], ambBlend_[i] * masterVolume_ * kAmbienceLevel);
    }
}

void Sfx::setMap(int mapIndex) { ambMap_ = mapIndex; }

void Sfx::setMasterVolume(float v) { masterVolume_ = std::clamp(v, 0.0f, 1.0f); }
