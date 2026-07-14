#pragma once

// Coven — procedurally synthesized sound effects. No audio assets: every
// clip (spell casts, impacts, deaths, recruits, victory/defeat, UI blips)
// and the two ambience beds are generated once in init() from oscillator
// and noise primitives (sound.cpp), then played back through a single
// miniaudio ma_engine — same library as the backrooms project's audio, used
// the same "synthesize, don't ship assets" way as its ambience (Audio.cpp).
// Each clip owns a small round-robin pool of voices so it can overlap with
// itself (several bolts landing back to back, etc).
//
// Positional one-shots use a manual stereo pan + gentle distance falloff
// around a listener "focus" point rather than miniaudio's 3D spatializer:
// Coven's camera looks almost straight down from high above the arena, so
// true 3D attenuation computed from the camera's actual position would
// barely vary between a wizard underfoot and one at the far edge of the
// battle. Panning is computed off the camera's actual right vector (not
// raw world +X) so left/right stays correct even though the camera yaws
// 180 degrees for the second player (see CovenGame::resetMatch).

#include <miniaudio.h>

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <vector>

class Sfx {
public:
    enum class Clip {
        CastEmber, CastGale, CastBloom, CastWisp, CastThorn, CastFrost,
        CastAldous, CastKamnous,
        Impact, BlastResolve, Death, Recruit, Victory, Defeat,
        UiClick, UiConfirm,
        Count
    };

    Sfx() = default;
    ~Sfx();
    Sfx(const Sfx&) = delete;
    Sfx& operator=(const Sfx&) = delete;
    Sfx(Sfx&&) = delete;
    Sfx& operator=(Sfx&&) = delete;

    // Opens the default playback device and synthesizes every clip. If no
    // audio device is available the game just stays silent (every other
    // call becomes a cheap no-op) rather than failing. Safe to call once.
    void init();
    void shutdown();

    // Call once per frame with the camera's ground focus point and its
    // world-space right vector (e.g. camFocus_ / camera_->transform().right());
    // drives panning for play() and eases the forest/graveyard ambience
    // crossfade. spanHalf is roughly "how far from focus counts as far away"
    // for pan/volume normalization (Coven's arena half-extent works well).
    void update(float dt, const glm::vec3& focus, const glm::vec3& listenerRight,
               float spanHalf);

    void setMap(int mapIndex);          // 0 forest / 1 graveyard: crossfades the ambience bed
    void setMasterVolume(float v);      // 0..1, scales SFX and ambience alike
    float masterVolume() const { return masterVolume_; }

    // Positional one-shot: panned/attenuated around the last update() focus.
    void play(Clip clip, const glm::vec3& worldPos, float gain = 1.0f);
    // Centered one-shot at a flat gain — menus, HUD feedback.
    void playUi(Clip clip, float gain = 1.0f);

private:
    static constexpr int kVoices = 4; // concurrent overlaps per clip

    struct Voice {
        ma_audio_buffer_ref ref{};
        ma_sound sound{};
        bool ready = false;
    };
    struct Bank {
        std::vector<float> pcm;  // owns the samples; every voice's ref points into it
        std::array<Voice, kVoices> voices{};
        int next = 0;            // round-robin steal cursor once all voices are busy
    };

    void buildClip(Clip clip, std::vector<float> pcm);
    void playVoice(Bank& bank, float pan, float volume);
    uint32_t rngNext();

    ma_engine engine_{};
    bool running_ = false;

    std::array<Bank, size_t(Clip::Count)> banks_;

    std::array<std::vector<float>, 2>       ambPcm_;
    std::array<ma_audio_buffer_ref, 2>      ambRef_{};
    std::array<ma_sound, 2>                 ambSound_{};
    bool  ambReady_ = false;
    int   ambMap_ = 0;
    float ambBlend_[2] = {0.0f, 0.0f};

    glm::vec3 focus_{0.0f};
    glm::vec3 right_{1.0f, 0.0f, 0.0f};
    float spanHalf_ = 18.0f;
    float masterVolume_ = 0.7f;

    uint32_t rngState_ = 0x9E3779B9u;
};
