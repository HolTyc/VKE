// Coven wire protocol. Fixed-size little-endian POD structs memcpy'd into
// the engine's message channels (vke::Network::send). Standalone on purpose:
// it can be compiled and round-trip-tested without Vulkan or a window.
//
// Sync model (host-authoritative):
//   - each peer simulates its OWN coven's movement and streams positions
//     (ChPos, unreliable, 20 Hz); the remote side lerps
//   - casts are events (ChCast, reliable); both sides spawn the visuals,
//     only the authority applies gameplay
//   - the host resolves all damage/heals/roots/shrine captures/deaths and
//     broadcasts the result (ChState, unreliable, 12 Hz) — clients converge
//     on it and derive one-shot effects (death poofs, recruits) from diffs
//   - ChSetup (reliable) carries the randomized shrine layout on match
//     start and on every rematch; matchId stamps all packets so stale ones
//     from the previous match are dropped

#pragma once

#include <cstdint>
#include <cstring>
#include <string>

namespace proto {

constexpr uint8_t kVersion = 3;   // v3: coven picks + map selection; v2: empower10

constexpr int kMaxWizards = 9;   // 2 per team + up to 5 neutrals
constexpr int kMaxShrines = 5;
constexpr int kMaxCoven   = 5;

enum Channel : uint8_t {
    ChSetup = 1,   // host -> client, reliable: match layout (also = rematch)
    ChCast  = 2,   // both ways, reliable: "wizard i casts at (x,z)"
    ChPos   = 3,   // both ways, unreliable: own coven positions
    ChState = 4,   // host -> client, unreliable: authoritative game state
    ChPick  = 5,   // client -> host, reliable: my two starting wizards
};

#pragma pack(push, 1)

struct ShrineSpot {
    uint8_t spot;      // index into the fixed candidate-position table
    uint8_t role;      // RoleId of the neutral wizard waiting there
};

struct Setup {
    uint8_t version;   // proto::kVersion — mismatched builds bail politely
    uint8_t matchId;
    uint8_t map;       // 0 = enchanted forest, 1 = graveyard (host's choice)
    uint8_t startRoles[2][2];   // starting pair per team ([0] host, [1] client)
    uint8_t shrineCount;
    ShrineSpot shrines[kMaxShrines];
};

// client -> host after connecting: the coven chosen on the pick screen
struct Pick {
    uint8_t version;
    uint8_t roles[2];
};

struct Cast {
    uint8_t matchId;
    uint8_t wizard;    // global wizard slot index
    float   tx, tz;    // cursor target on the ground plane
};

struct PosEntry {
    uint8_t wizard;
    float   x, z;
    uint8_t moving;    // drives the walk-bob on the remote side
};

struct Pos {
    uint8_t  matchId;
    uint8_t  count;
    PosEntry e[kMaxCoven];
};

struct WizardState {
    int8_t   team;     // -1 neutral, else 0/1 — changes on recruit
    uint8_t  alive;
    uint16_t hp10;     // hp * 10
    uint8_t  root10;   // remaining seconds * 10
    uint8_t  slow10;
    uint8_t  haste10;
    uint8_t  empower10;
};

struct ShrineState {
    uint8_t progress100;  // capture progress 0..100
    int8_t  capturing;    // team currently capturing, -1 none
    int8_t  wizard;       // wizard slot waiting here, -1 once recruited
};

struct State {
    uint8_t     matchId;
    uint8_t     gameOver;   // 0 playing, 1 team0 wiped, 2 team1 wiped
    uint8_t     wizardCount;
    uint8_t     shrineCount;
    WizardState w[kMaxWizards];
    ShrineState s[kMaxShrines];
};

#pragma pack(pop)

static_assert(sizeof(Setup) == 18, "wire size drifted");
static_assert(sizeof(Pick) == 3, "wire size drifted");
static_assert(sizeof(Cast) == 10, "wire size drifted");
static_assert(sizeof(Pos) == 52, "wire size drifted");
static_assert(sizeof(State) == 91, "wire size drifted");

template <typename T>
inline std::string pack(const T& t) {
    return std::string(reinterpret_cast<const char*>(&t), sizeof(T));
}

template <typename T>
inline bool unpack(const std::string& data, T& out) {
    if (data.size() != sizeof(T)) return false;
    std::memcpy(&out, data.data(), sizeof(T));
    return true;
}

} // namespace proto
