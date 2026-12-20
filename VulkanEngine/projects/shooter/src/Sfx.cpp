#include "Sfx.hpp"

#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

#include <algorithm>
#include <cmath>
#include <mutex>

namespace sh {

namespace {

constexpr float  kSampleRate = 48000.0f;
constexpr double kTwoPi      = 6.283185307179586;

float noteEnv(float t, float attack, float decay) {
    if (t < 0.0f) return 0.0f;
    const float a = attack > 0.0f ? std::min(t / attack, 1.0f) : 1.0f;
    return a * std::exp(-t * decay);
}

float saw(double ph)    { return float(2.0 * (ph - std::floor(ph)) - 1.0); }
float square(double ph) { return ph - std::floor(ph) < 0.5 ? 1.0f : -1.0f; }

} // namespace

struct Sfx::Impl {
    struct Voice {
        bool active = false;
        Sound kind = Sound::Shoot;
        float t = 0.0f;    // seconds since trigger
        float gain = 1.0f;
        float pan = 0.5f;
        double ph = 0.0;   // main oscillator phase
        double ph2 = 0.0;  // secondary oscillator phase
        uint32_t rng = 0x2545F491u;

        float frand() { // [-1, 1)
            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            return float(int32_t(rng)) / 2147483648.0f;
        }

        float duration() const {
            switch (kind) {
                case Sound::Shoot:      case Sound::EnemyShoot: return 0.15f;
                case Sound::ShootHeavy: case Sound::EnemyShootHeavy: return 0.32f;
                case Sound::HitConfirm: return 0.12f;
                case Sound::Hurt:       return 0.20f;
                case Sound::Death:      return 0.65f;
                case Sound::Kill:       return 0.28f;
                case Sound::Jump:       return 0.12f;
                case Sound::Land:       return 0.12f;
                case Sound::Respawn:    return 0.40f;
                case Sound::Win:        return 0.70f;
                case Sound::Lose:       return 0.50f;
                case Sound::Join:       case Sound::Leave: return 0.22f;
            }
            return 0.2f;
        }

        // One mono sample; advances internal phases.
        float sample() {
            const float dt = 1.0f / kSampleRate;
            float out = 0.0f;
            switch (kind) {
                case Sound::Shoot:
                case Sound::EnemyShoot: {
                    // Zap: saw sweeping down fast, with a dash of noise.
                    const float f0 = kind == Sound::Shoot ? 950.0f : 720.0f;
                    const float f = std::max(f0 - t * 4200.0f, 180.0f);
                    ph += f * dt;
                    out = saw(ph) * 0.55f + frand() * 0.12f;
                    out *= noteEnv(t, 0.002f, 26.0f);
                    break;
                }
                case Sound::ShootHeavy:
                case Sound::EnemyShootHeavy: {
                    // Boom-zap: low saw sweep over a sub-octave sine.
                    const float f0 = kind == Sound::ShootHeavy ? 330.0f : 270.0f;
                    const float f = std::max(f0 - t * 850.0f, 55.0f);
                    ph += f * dt;
                    ph2 += f * 0.5f * dt;
                    out = saw(ph) * 0.45f + float(std::sin(ph2 * kTwoPi)) * 0.5f +
                          frand() * 0.15f;
                    out *= noteEnv(t, 0.004f, 11.0f);
                    break;
                }
                case Sound::HitConfirm: {
                    // Two crisp high ticks.
                    ph += 1500.0 * dt;
                    ph2 += 1900.0 * dt;
                    out = float(std::sin(ph * kTwoPi)) * noteEnv(t, 0.001f, 90.0f) * 0.7f +
                          float(std::sin(ph2 * kTwoPi)) * noteEnv(t - 0.05f, 0.001f, 90.0f) * 0.7f;
                    break;
                }
                case Sound::Hurt: {
                    const float f = std::max(170.0f - t * 500.0f, 60.0f);
                    ph += f * dt;
                    out = float(std::sin(ph * kTwoPi)) * 0.8f + frand() * 0.25f;
                    out *= noteEnv(t, 0.002f, 16.0f);
                    break;
                }
                case Sound::Death: {
                    // Long falling tone with a sub octave.
                    const float f = 320.0f * std::exp(-t * 2.4f) + 45.0f;
                    ph += f * dt;
                    ph2 += f * 0.5f * dt;
                    out = (float(std::sin(ph * kTwoPi)) * 0.6f +
                           float(std::sin(ph2 * kTwoPi)) * 0.4f) *
                          noteEnv(t, 0.004f, 5.0f);
                    break;
                }
                case Sound::Kill: {
                    // Two rising square notes.
                    const bool second = t >= 0.11f;
                    const float f = second ? 784.0f : 523.0f;
                    ph += f * dt;
                    out = square(ph) * 0.35f * noteEnv(second ? t - 0.11f : t, 0.002f, 22.0f);
                    break;
                }
                case Sound::Jump: {
                    const float f = 240.0f + t * 900.0f;
                    ph += f * dt;
                    out = float(std::sin(ph * kTwoPi)) * 0.4f * noteEnv(t, 0.004f, 24.0f);
                    break;
                }
                case Sound::Land: {
                    ph += 74.0 * dt;
                    out = (float(std::sin(ph * kTwoPi)) * 0.9f + frand() * 0.2f) *
                          noteEnv(t, 0.001f, 30.0f);
                    break;
                }
                case Sound::Respawn: {
                    const bool second = t >= 0.13f;
                    const float f = second ? 990.0f : 660.0f;
                    ph += f * dt;
                    out = float(std::sin(ph * kTwoPi)) * 0.45f *
                          noteEnv(second ? t - 0.13f : t, 0.003f, 12.0f);
                    break;
                }
                case Sound::Win: {
                    // Three-note fanfare.
                    float f = 523.0f, local = t;
                    if (t >= 0.36f)      { f = 784.0f; local = t - 0.36f; }
                    else if (t >= 0.18f) { f = 659.0f; local = t - 0.18f; }
                    ph += f * dt;
                    out = (square(ph) * 0.25f + float(std::sin(ph * kTwoPi)) * 0.3f) *
                          noteEnv(local, 0.003f, 9.0f);
                    break;
                }
                case Sound::Lose: {
                    const bool second = t >= 0.20f;
                    const float f = second ? 311.0f : 392.0f;
                    ph += f * dt;
                    out = float(std::sin(ph * kTwoPi)) * 0.5f *
                          noteEnv(second ? t - 0.20f : t, 0.004f, 10.0f);
                    break;
                }
                case Sound::Join:
                case Sound::Leave: {
                    const bool second = t >= 0.09f;
                    float f = second ? 880.0f : 587.0f;
                    if (kind == Sound::Leave) f = second ? 587.0f : 880.0f;
                    ph += f * dt;
                    out = float(std::sin(ph * kTwoPi)) * 0.30f *
                          noteEnv(second ? t - 0.09f : t, 0.002f, 20.0f);
                    break;
                }
            }
            t += dt;
            return out * gain;
        }
    };

    ma_device device{};
    bool deviceReady = false;

    std::mutex mtx; // guards voices; both sides hold it only briefly
    Voice voices[24];

    static void dataCallback(ma_device* dev, void* out, const void*, ma_uint32 frames) {
        static_cast<Impl*>(dev->pUserData)->render(static_cast<float*>(out), frames);
    }

    void render(float* out, ma_uint32 frames) {
        std::lock_guard<std::mutex> lock(mtx);
        for (ma_uint32 i = 0; i < frames; ++i) {
            float l = 0.0f, r = 0.0f;
            for (Voice& v : voices) {
                if (!v.active) continue;
                if (v.t >= v.duration()) { v.active = false; continue; }
                const float s = v.sample();
                l += s * (1.0f - v.pan);
                r += s * v.pan;
            }
            out[i * 2 + 0] = std::tanh(l * 1.3f) * 0.85f;
            out[i * 2 + 1] = std::tanh(r * 1.3f) * 0.85f;
        }
    }
};

Sfx::~Sfx() { stop(); }

bool Sfx::start() {
    if (impl_) return true;
    impl_ = new Impl();

    ma_device_config cfg  = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format   = ma_format_f32;
    cfg.playback.channels = 2;
    cfg.sampleRate        = ma_uint32(kSampleRate);
    cfg.dataCallback      = Impl::dataCallback;
    cfg.pUserData         = impl_;

    if (ma_device_init(nullptr, &cfg, &impl_->device) != MA_SUCCESS) {
        delete impl_;
        impl_ = nullptr;
        return false;
    }
    impl_->deviceReady = true;

    if (ma_device_start(&impl_->device) != MA_SUCCESS) {
        stop();
        return false;
    }
    return true;
}

void Sfx::stop() {
    if (!impl_) return;
    if (impl_->deviceReady) ma_device_uninit(&impl_->device);
    delete impl_;
    impl_ = nullptr;
}

void Sfx::play(Sound s, float gain, float pan) {
    if (!impl_ || gain <= 0.0f) return;
    std::lock_guard<std::mutex> lock(impl_->mtx);
    // Take a free voice, or steal the oldest one.
    Impl::Voice* pick = nullptr;
    for (auto& v : impl_->voices)
        if (!v.active) { pick = &v; break; }
    if (!pick) {
        pick = &impl_->voices[0];
        for (auto& v : impl_->voices)
            if (v.t > pick->t) pick = &v;
    }
    *pick = Impl::Voice{};
    pick->active = true;
    pick->kind = s;
    pick->gain = std::min(gain, 1.5f);
    pick->pan = std::clamp(pan, 0.0f, 1.0f);
}

} // namespace sh
