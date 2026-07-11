#pragma once

// Procedurally synthesized one-shot sound effects (no audio assets), in the
// spirit of backrooms/Audio.cpp: a single miniaudio playback device mixing a
// small pool of synth voices. play() is called from the game thread; the
// audio thread renders. pan is 0 = left, 0.5 = center, 1 = right.

namespace sh {

enum class Sound {
    Shoot,           // your blaster
    ShootHeavy,      // your heavy launcher
    EnemyShoot,      // someone else's bolt appearing (pan/gain positional)
    EnemyShootHeavy, // someone else's heavy bolt
    HitConfirm, // your bolt connected
    Hurt,       // you took damage
    Death,      // you died
    Kill,       // you scored a kill
    Jump,
    Land,
    Respawn,
    Win,        // you won the round
    Lose,       // someone else won
    Join,       // peer joined
    Leave,      // peer left
};

class Sfx {
public:
    Sfx() = default;
    ~Sfx();

    Sfx(const Sfx&) = delete;
    Sfx& operator=(const Sfx&) = delete;

    // Opens the default playback device; returns false (game stays silent)
    // if none is available.
    bool start();
    void stop();

    void play(Sound s, float gain = 1.0f, float pan = 0.5f);

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace sh
