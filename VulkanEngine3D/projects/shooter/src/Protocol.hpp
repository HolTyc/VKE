#pragma once

// Game-level wire messages for the shooter, riding on vke::Network::send().
// The engine already replicates entity spawns/transforms/despawns; these
// messages carry only what it can't know: damage, deaths and score catch-up
// for late joiners. Everything is fixed-size byte packing (all peers run the
// same build, little-endian — the engine already assumes both).
//
// Authority model: the *shooter* detects a bolt hitting a replica and sends
// Hit to the victim only; the *victim* applies damage to itself and, on
// reaching zero, broadcasts Death. Every peer folds the same Death stream
// into the same scoreboard, so scores stay consistent without a server.

#include <cstdint>
#include <string>
#include <vector>

namespace sh {

// vke::Network channels used by the game.
inline constexpr uint8_t kChanHit    = 1; // shooter -> victim, reliable
inline constexpr uint8_t kChanDeath  = 2; // victim -> everyone, reliable
inline constexpr uint8_t kChanScores = 3; // host -> late joiner, reliable

struct HitMsg {
    uint8_t victim = 0;
    uint8_t shooter = 0;
    uint8_t damage = 0;
};

struct DeathMsg {
    uint8_t victim = 0;
    uint8_t killer = 0;
};

struct ScoreRow {
    uint8_t peer = 0;
    uint8_t kills = 0;
    uint8_t deaths = 0;
};

// Snapshot of the round for a late joiner.
struct ScoresMsg {
    bool roundOver = false;
    uint8_t winner = 0;
    std::vector<ScoreRow> rows;
};

inline std::string encode(const HitMsg& m) {
    std::string s;
    s.push_back(char(m.victim));
    s.push_back(char(m.shooter));
    s.push_back(char(m.damage));
    return s;
}

inline bool decode(const std::string& s, HitMsg& m) {
    if (s.size() != 3) return false;
    m.victim  = uint8_t(s[0]);
    m.shooter = uint8_t(s[1]);
    m.damage  = uint8_t(s[2]);
    return true;
}

inline std::string encode(const DeathMsg& m) {
    std::string s;
    s.push_back(char(m.victim));
    s.push_back(char(m.killer));
    return s;
}

inline bool decode(const std::string& s, DeathMsg& m) {
    if (s.size() != 2) return false;
    m.victim = uint8_t(s[0]);
    m.killer = uint8_t(s[1]);
    return true;
}

inline std::string encode(const ScoresMsg& m) {
    std::string s;
    s.push_back(char(m.roundOver ? 1 : 0));
    s.push_back(char(m.winner));
    s.push_back(char(uint8_t(m.rows.size())));
    for (const ScoreRow& r : m.rows) {
        s.push_back(char(r.peer));
        s.push_back(char(r.kills));
        s.push_back(char(r.deaths));
    }
    return s;
}

inline bool decode(const std::string& s, ScoresMsg& m) {
    if (s.size() < 3) return false;
    const size_t count = uint8_t(s[2]);
    if (s.size() != 3 + count * 3) return false;
    m.roundOver = s[0] != 0;
    m.winner    = uint8_t(s[1]);
    m.rows.clear();
    for (size_t i = 0; i < count; ++i) {
        const size_t o = 3 + i * 3;
        m.rows.push_back({uint8_t(s[o]), uint8_t(s[o + 1]), uint8_t(s[o + 2])});
    }
    return true;
}

} // namespace sh
