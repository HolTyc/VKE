// Coven — 1v1 squad wizard duel. Class + data definitions; the
// implementation is split across game.cpp (sim), net.cpp (multiplayer)
// and hud.cpp (ImGui). See README.md for the design.

#pragma once

#include "proto.hpp"
#include "sound.hpp"

#include <vke/vke.hpp>
#include <vke/Keys.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <deque>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

using glm::vec2;
using glm::vec3;
using glm::vec4;

// ---------------------------------------------------------------- constants

constexpr float kArenaHalf   = 19.5f;
constexpr float kWizardR     = 0.55f;
constexpr float kTreeR       = 1.0f;
constexpr float kCastRange   = 9.0f;    // area spells
constexpr float kShrineR     = 2.6f;
constexpr float kCaptureTime = 3.0f;
constexpr float kBlastDelay  = 0.45f;   // control spells telegraph, then hit
constexpr float kRootTime    = 1.6f;
constexpr float kSlowTime    = 2.5f;
constexpr float kSlowFactor  = 0.55f;
constexpr float kHasteTime   = 3.0f;
constexpr float kHasteFactor = 1.6f;
constexpr float kStopTime      = 4.0f;   // Aldous: global enemy movement lock
constexpr float kEmpowerTime   = 10.0f;  // Kamnous: coven-wide damage buff
constexpr float kEmpowerFactor = 1.5f;
constexpr float kPosSendHz   = 20.0f;
constexpr float kStateSendHz = 12.0f;

// ------------------------------------------------------------------- roles

enum RoleId { REmber = 0, RGale, RBloom, RWisp, RThorn, RFrost, RAldous, RKamnous, kRoleCount };
enum Category { CatAttack = 0, CatSupport, CatControl };

// Aldous and Kamnous are "specials": rarer-feeling, global, long cooldowns
inline bool isSpecial(int role) { return role >= RAldous; }

struct RoleDef {
    const char* name;
    Category    cat;
    const char* spell;
    const char* desc;
    float maxHp, speed, cooldown;
    // attack roles: projectile tuning (others ignore)
    float boltDamage, boltSpeed, boltLife;
    int   boltCount;
    float areaR;               // area spells: effect radius
    vec4  body;
};

inline const RoleDef kRoles[kRoleCount] = {
    {"Ember", CatAttack,  "Fire Bolt",  "A fast bolt: 26 damage. Trees block it.",
     80.0f, 6.8f, 2.0f,   26.0f, 16.0f, 1.6f, 1, 0.0f, {0.90f, 0.36f, 0.16f, 1}},
    {"Gale",  CatAttack,  "Blade Fan",  "3 short-range blades, 12 damage each.",
     70.0f, 7.4f, 3.5f,   12.0f, 15.0f, 0.85f, 3, 0.0f, {0.30f, 0.72f, 0.75f, 1}},
    {"Bloom", CatSupport, "Heal Burst", "Heals allies in the area for 30.",
     115.0f, 5.2f, 6.0f,  0, 0, 0, 0,          3.0f, {0.30f, 0.75f, 0.35f, 1}},
    {"Wisp",  CatSupport, "Quicken",    "Allies in the area gain +60% speed for 3s.",
     85.0f, 7.0f, 8.0f,   0, 0, 0, 0,          3.2f, {0.92f, 0.80f, 0.35f, 1}},
    {"Thorn", CatControl, "Root Vines", "After a short delay, roots enemies for 1.6s.",
     90.0f, 6.0f, 7.5f,   0, 0, 0, 0,          2.6f, {0.60f, 0.35f, 0.85f, 1}},
    {"Frost", CatControl, "Frost Field","After a short delay, slows enemies for 2.5s.",
     95.0f, 5.6f, 6.5f,   0, 0, 0, 0,          3.2f, {0.45f, 0.70f, 0.95f, 1}},
    {"Aldous", CatControl, "Time Stop", "Stops EVERY enemy wizard for 4s. Global.",
     100.0f, 5.4f, 20.0f, 0, 0, 0, 0,          0.0f, {0.30f, 0.24f, 0.58f, 1}},
    {"Kamnous", CatSupport, "War Chant", "ALL allies deal +50% damage for 10s. Global.",
     95.0f, 5.8f, 16.0f,  0, 0, 0, 0,          0.0f, {0.82f, 0.22f, 0.30f, 1}},
};

// shrine candidate positions: two point-symmetric pairs + the center
inline const vec3 kShrineSpots[proto::kMaxShrines] = {
    {11, 0, 6}, {-11, 0, -6}, {11, 0, -11}, {-11, 0, 11}, {0, 0, 0},
};

// -------------------------------------------------------------------- maps

enum MapId { MapForest = 0, MapGraveyard = 1, kMapCount };
inline const char* kMapNames[kMapCount] = {"Enchanted Forest", "Graveyard"};

// anything wizards collide with; tall obstacles also block bolts & sight,
// low ones (gravestones) only block movement
struct Obstacle {
    vec3  pos{0.0f};
    float r = 1.0f;
    bool  blocksBolts = true;
};

// ------------------------------------------------------------------ things

struct Wizard {
    int  team = -1;                  // -1 neutral, else 0 (host side) / 1
    int  role = REmber;
    bool used = false;               // slot participates in this match
    vec3 pos{0.0f}, moveTarget{0.0f}, vel{0.0f};
    vec3 netPos{0.0f};               // remote wizards lerp toward this
    bool netMoving = false;
    bool moving = false, alive = true, selected = false;
    float hp = 1, cd = 0, root = 0, slow = 0, haste = 0, empower = 0;
    float bobPhase = 0, bob = 0, aiThink = 0;
    float castAnim = 0;              // seconds left holding the cast animation
    float faceYaw = 0;               // degrees; leans into movement, snaps on cast
    int  dressedAs = -1;             // CharSet index the visual currently wears
    vke::Entity *ring = nullptr;     // ground disc: team/selection/status
    vke::Entity *visual = nullptr;   // KayKit puppet (SkinnedMeshRendererComponent)
};

// one loadable character look (friendly mage / hostile skeleton) + its clips
struct CharSet {
    std::shared_ptr<vke::SkinnedModel> model;
    float scale = 1.0f;
    float castDur = 0.8f;
    int idle = -1, run = -1, cast = -1, death = -1, cheer = -1;
};

struct Projectile {
    bool  active = false;
    int   team = 0;
    float damage = 0, life = 0, trailT = 0;
    vec3  pos{0.0f}, vel{0.0f};
    vke::Entity* e = nullptr;
};

// pooled expanding disc / sphere used for every spell & feedback visual
struct Effect {
    bool  active = false, sphere = false;
    float t = 0, dur = 0, r0 = 0, r1 = 0;
    vec3  pos{0.0f};
    vke::Entity* e = nullptr;
};

// a control spell in its telegraph window; resolves when t reaches 0
struct Blast {
    bool  active = false;
    int   role = RThorn, team = 0;
    float t = 0;
    vec3  pos{0.0f};
};

struct Shrine {
    bool  used = false;
    int   spot = 0;
    int   wizard = -1;
    int   capturingTeam = -1;
    float progress = 0;
    vke::Entity* parts[5] = {};      // disc + 3 stones + light, parked when unused
};

// one piece of static map dressing (tree, rock, crypt, ...): applyMap() parks
// the inactive map's pieces off-world AND clears their mesh so the renderer
// (which has no frustum/visibility culling) skips them entirely instead of
// issuing a draw call for geometry nobody can see.
struct WorldPiece {
    vke::Entity* e = nullptr;
    vec3 home{0.0f};
    std::shared_ptr<vke::Mesh> mesh;   // remembered so it can be restored
};

struct Firefly {
    vec3  anchor{0.0f};
    float fa = 0, fb = 0, fc = 0, phase = 0;
    vke::Entity* e = nullptr;
};

struct DamageNumber {
    bool  active = false;
    float t = 0;
    vec3  pos{0.0f};
    char  text[8] = {};
    bool  good = false;              // green (heals) vs red (damage)
};

struct Layout {                      // one match's setup (picked + randomized)
    uint8_t matchId = 0;
    uint8_t map = MapForest;
    uint8_t startRoles[2][2] = {{REmber, RBloom}, {REmber, RBloom}};
    int     count = 0;
    proto::ShrineSpot shrines[proto::kMaxShrines] = {};
};

enum class Screen { Menu, Pick, HostWait, JoinWait, Playing };
enum class Pending { Practice, Host, Join };   // what "Fight!" on the pick screen does

// -------------------------------------------------------------------- game

struct ImFont;

class CovenGame : public vke::Application {
public:
    using vke::Application::Application;

private:
    // game.cpp — setup & simulation
    void onStart() override;
    void onUpdate(float dt) override;
    void buildShared();              // ground, walls, moon, atmosphere lights
    void buildForestSet();
    void buildGraveyardSet();
    void applyMap(int map);          // park one world set, place the other
    void buildPools();
    vke::Entity* makePart(const char* name, vke::Primitive prim, const vec4& color,
                          const vec3& pos, const vec3& scale);
    // dresses a part in a tileable texture on the box-mapped toon shader
    void texify(vke::Entity* e, const std::shared_ptr<vke::Texture>& tex, float tiling);
    void loadFonts();                // fantasy HUD fonts into the ImGui atlas
    void setColor(vke::Entity* e, const vec4& c);
    void loadCharacters();           // the two KayKit looks + clip indices
    void dressWizard(Wizard& w, int look);
    void initWizard(int i, int team, int role, const vec3& pos);
    Layout rollLayout();             // shrines + matchId only; caller sets picks/map
    Layout rematchLayout();          // fresh shrines, same picks & map as layout_
    void resetMatch(const Layout& layout);
    void startPractice();
    void openPicker(Pending action);
    void confirmPick();              // the pick screen's Fight!/Host/Connect button
    bool authority();                // offline or hosting: I resolve gameplay
    void castSpell(int wi, vec3 target, bool remoteVisualOnly);
    void spawnEffect(const vec3& pos, float r0, float r1, float dur, const vec4& color,
                     float y = 0.07f, bool sphere = false);
    void spawnDamageNumber(const vec3& pos, float amount, bool good);
    void deactivateBolt(Projectile& b);
    void deactivateEffect(Effect& fx);
    void spawnBolts(const Wizard& w, const vec3& target);
    void handleInput();
    bool keyPressed(int key);
    bool cardClick(const vec2& mouse);
    void cardRect(int n, vec2& lo, vec2& hi);
    void updateAI(float dt);
    bool lineOfSight(const vec3& a, const vec3& b);
    int  nearestWizard(const vec3& from, int team, float maxD = 1e9f);
    void updateMovement(float dt);
    void updateBolts(float dt);
    void updateBlasts(float dt);
    void updateEffects(float dt);
    void updateShrines(float dt);
    void updateDeaths();
    void onWizardDeath(Wizard& w);
    void onRecruit(int shrineIdx, int team, bool announceEffects);
    void syncVisuals(float dt);
    void updateCameraMatrices();
    vec3 cursorOnGround();
    bool worldToScreen(const vec3& p, vec2& out);
    void addKillFeed(const Wizard& w);

    // net.cpp — multiplayer
    void setupNetwork();             // installs vke::Network callbacks
    void hostGame();
    void joinGame(const std::string& pin);
    void leaveToMenu(const char* notice);
    void netTick(float dt);          // periodic Pos / State broadcasts
    void onNetMessage(uint8_t from, uint8_t channel, const std::string& data);
    void applySetup(const proto::Setup& s);
    void applyState(const proto::State& s);
    void sendSetup();

    // hud.cpp
    void onGui() override;
    void drawMenus();
    void drawPicker();
    void drawGameHud();

    // ---- state
    std::vector<Wizard>       wizards_;      // fixed proto::kMaxWizards slots
    std::vector<int>          roster_[2];    // slot indices per team, recruit order
    std::vector<Projectile>   bolts_;
    std::vector<Effect>       effects_;
    std::vector<Blast>        blasts_;
    std::vector<Shrine>       shrines_;      // fixed kMaxShrines slots
    std::vector<Obstacle>     obstacles_;    // active map's collision
    std::vector<Firefly>      fireflies_;
    std::vector<DamageNumber> dmgNumbers_;
    std::deque<std::pair<std::string, float>> killFeed_;

    // world sets: both maps are built once; the inactive one is parked (and
    // has its mesh cleared — see WorldPiece).
    std::vector<WorldPiece>   forestSet_, graveSet_;
    std::vector<Obstacle>     forestObs_, graveObs_;
    vke::Entity *ground_ = nullptr, *moon_ = nullptr;
    vke::Entity *walls_[4] = {}, *atmoLights_[2] = {};
    vec3 atmoSpots_[kMapCount][2] = {};                 // atmosphere light anchors per map
    int currentMap_ = -1;

    CharSet chars_[2];               // [0] friendly+neutral look, [1] hostile look

    Sfx sfx_;                        // procedurally synthesized cast/impact/UI sounds

    // tileable textures (ambientCG, CC0) + the HUD's fantasy fonts
    std::shared_ptr<vke::Texture> texMoss_, texDead_, texStone_, texBark_;
    ImFont *fontTitle_ = nullptr;    // Cinzel Decorative, large (banners)
    ImFont *fontHeader_ = nullptr;   // Cinzel Decorative, small (names, buttons)
    ImFont *fontBody_ = nullptr;     // Almendra (default HUD text)

    vke::Entity* camera_ = nullptr;
    glm::mat4 view_{1.0f}, proj_{1.0f};
    float screenW_ = 1, screenH_ = 1;
    vec3  camFocus_{0.0f}, cursor_{0.0f};

    std::unordered_map<int, bool> prevKeys_;
    bool lmbWas_ = false, rmbWas_ = false;
    bool dragging_ = false, dragFromCard_ = false;
    vec2 dragStart_{0.0f};

    std::mt19937 rng_{std::random_device{}()};
    Screen  screen_ = Screen::Menu;
    Pending pending_ = Pending::Practice;
    int     myPick_[2] = {REmber, RBloom};   // pick-screen selection (non-special)
    int     pickMap_ = MapForest;
    Layout  layout_;
    int     myTeam_ = 0;
    bool    online_ = false;
    bool    practice_ = false;
    int     gameOver_ = 0;           // 0 playing, 1 team0 wiped, 2 team1 wiped
    float   hintTimer_ = 0, recruitFlash_ = 0, time_ = 0;
    float   posTimer_ = 0, stateTimer_ = 0;
    float   hitFlash_ = 0;           // post-process damage pulse
    std::string notice_;             // menu banner ("Opponent left", ...)
    float   noticeTimer_ = 0;
    char    joinPin_[16] = {};
    proto::State lastState_{};       // client: previous packet, for diffs
    bool    haveState_ = false;
};
