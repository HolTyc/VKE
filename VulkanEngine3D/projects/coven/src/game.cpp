// Coven — world building, simulation, spells, AI and visuals.
// Multiplayer split: everything that changes hp/roots/recruits/deaths is
// gated on authority() (offline or hosting); clients simulate their own
// coven's movement, mirror casts as visuals and converge on host state.

#include "game.hpp"

#include <imgui.h>
#include <imgui_impl_vulkan.h>

#include <cstdlib>

#include <algorithm>
#include <cmath>
#include <cstdio>

// ---------------------------------------------------------------- helpers

static vec2 xz(const vec3& v) { return {v.x, v.z}; }
static float dist2D(const vec3& a, const vec3& b) { return glm::length(xz(a) - xz(b)); }

// shortest-arc angle lerp in degrees (facing smoothing)
static float lerpAngle(float a, float b, float k) {
    float d = std::fmod(b - a + 540.0f, 360.0f) - 180.0f;
    return a + d * std::min(1.0f, k);
}

bool CovenGame::authority() { return !online_ || network().isHost(); }

// RoleId and Sfx::Clip's Cast* entries are declared in the same order on
// purpose (see sound.hpp), but index through this table rather than casting
// so a future reordering of either enum fails loudly instead of misplaying.
static const Sfx::Clip kCastClip[kRoleCount] = {
    Sfx::Clip::CastEmber, Sfx::Clip::CastGale,   Sfx::Clip::CastBloom,  Sfx::Clip::CastWisp,
    Sfx::Clip::CastThorn, Sfx::Clip::CastFrost,  Sfx::Clip::CastAldous, Sfx::Clip::CastKamnous,
};

vke::Entity* CovenGame::makePart(const char* name, vke::Primitive prim, const vec4& color,
                                 const vec3& pos, const vec3& scale) {
    auto& e = scene().createEntity(name);
    e.transform().position = pos;
    e.transform().scale    = scale;
    auto& mr = e.add<vke::MeshRendererComponent>();
    mr.mesh              = renderer().primitive(prim);
    mr.material.albedo   = color;
    mr.material.shader   = "toon";
    mr.material.specular = 0.15f;
    return &e;
}

void CovenGame::setColor(vke::Entity* e, const vec4& c) {
    if (auto* mr = e->get<vke::MeshRendererComponent>()) mr->material.albedo = c;
}

void CovenGame::texify(vke::Entity* e, const std::shared_ptr<vke::Texture>& tex,
                       float tiling) {
    if (auto* mr = e->get<vke::MeshRendererComponent>()) {
        mr->material.shader  = "toontex";
        mr->material.texture = tex;
        mr->material.uvScale = tiling;
    }
}

// The ImGui atlas was already uploaded by the engine's GUI init, so add the
// fantasy fonts and upload it again (the vulkan backend supports rebuilding).
void CovenGame::loadFonts() {
    ImGuiIO& io = ImGui::GetIO();
    const std::string title = vke::assetPath("coven/fonts/CinzelDecorative-Bold.ttf");
    const std::string body  = vke::assetPath("coven/fonts/Almendra-Regular.ttf");
    fontBody_   = io.Fonts->AddFontFromFileTTF(body.c_str(), 19.0f);
    fontHeader_ = io.Fonts->AddFontFromFileTTF(title.c_str(), 24.0f);
    fontTitle_  = io.Fonts->AddFontFromFileTTF(title.c_str(), 64.0f);
    if (!fontBody_ || !fontHeader_ || !fontTitle_) {   // missing files: stay stock
        fontBody_ = fontHeader_ = fontTitle_ = nullptr;
        io.Fonts->Clear();
        io.Fonts->AddFontDefault();
    }
    io.Fonts->Build();
    ImGui_ImplVulkan_CreateFontsTexture();
    if (fontBody_) io.FontDefault = fontBody_;

    // Global fantasy skin for the ImGui windows (menus, picker, tooltips).
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding = 10.0f;
    st.FrameRounding  = 6.0f;
    st.PopupRounding  = 8.0f;
    st.WindowBorderSize = 1.0f;
    st.FramePadding = {10.0f, 6.0f};
    ImVec4* c = st.Colors;
    c[ImGuiCol_WindowBg]       = {0.070f, 0.055f, 0.115f, 0.94f};
    c[ImGuiCol_PopupBg]        = {0.070f, 0.055f, 0.115f, 0.96f};
    c[ImGuiCol_Border]         = {0.62f, 0.51f, 0.29f, 0.55f};
    c[ImGuiCol_Text]           = {0.91f, 0.87f, 0.75f, 1.0f};
    c[ImGuiCol_TextDisabled]   = {0.60f, 0.56f, 0.50f, 1.0f};
    c[ImGuiCol_Button]         = {0.170f, 0.135f, 0.255f, 1.0f};
    c[ImGuiCol_ButtonHovered]  = {0.255f, 0.205f, 0.375f, 1.0f};
    c[ImGuiCol_ButtonActive]   = {0.435f, 0.345f, 0.195f, 1.0f};
    c[ImGuiCol_FrameBg]        = {0.105f, 0.085f, 0.165f, 1.0f};
    c[ImGuiCol_FrameBgHovered] = {0.170f, 0.135f, 0.255f, 1.0f};
    c[ImGuiCol_FrameBgActive]  = {0.255f, 0.205f, 0.375f, 1.0f};
    c[ImGuiCol_CheckMark]      = {0.95f, 0.83f, 0.55f, 1.0f};
}

// Two KayKit looks (CC0): living mages for your coven and neutrals, skeleton
// mages for the enemy. Purely local dressing — each peer sees ITS wizards as
// the living ones, so the swap costs nothing in netcode.
void CovenGame::loadCharacters() {
    auto keep = [](const std::string& node) {   // keep the 2H staff, drop the rest
        static const char* drop[] = {"1H_Wand", "Spellbook", "Sword", "Shield", "Mug"};
        for (const char* d : drop)
            if (node.find(d) != std::string::npos) return false;
        return true;
    };
    const char* files[2] = {"coven/models/kaykit/Mage.glb",
                            "coven/models/kaykit/Skeleton_Mage.glb"};
    for (int i = 0; i < 2; ++i) {
        CharSet& cs = chars_[i];
        cs.model = renderer().loadSkinnedModel(files[i], keep);
        float height = cs.model->boundsMax().y;
        cs.scale = height > 0.1f ? 1.9f / height : 1.0f;
        cs.idle  = cs.model->clipIndex("Idle");
        cs.run   = cs.model->clipIndex("Running_A");
        cs.cast  = cs.model->clipIndex("Spellcast_Shoot");
        cs.death = cs.model->clipIndex("Death_A");
        cs.cheer = cs.model->clipIndex("Cheer");
        cs.castDur = std::max(0.3f, cs.model->clipDuration(cs.cast));
    }
}

void CovenGame::dressWizard(Wizard& w, int look) {
    w.dressedAs = look;
    const CharSet& cs = chars_[look];
    auto* smr = w.visual->get<vke::SkinnedMeshRendererComponent>();
    smr->model = cs.model;
    smr->material.albedo = glm::mix(vec4(1.0f), kRoles[w.role].body, 0.45f);
    smr->material.shader = "skinned";
    smr->loop = true;
    smr->speed = 1.0f;
    smr->play(cs.idle, /*restart=*/true);
    w.visual->transform().scale = vec3(cs.scale);
}

// ---------------------------------------------------------------- onStart

void CovenGame::onStart() {
    renderer().registerShader("toon", "shaders/toon.vert.spv", "shaders/toon.frag.spv");
    renderer().registerShader("toontex", "shaders/coven/toontex.vert.spv",
                              "shaders/coven/toontex.frag.spv");
    texMoss_  = renderer().loadTexture("coven/textures/moss.jpg");
    texDead_  = renderer().loadTexture("coven/textures/deadground.jpg");
    texStone_ = renderer().loadTexture("coven/textures/stone.jpg");
    texBark_  = renderer().loadTexture("coven/textures/bark.jpg");
    loadFonts();
    renderer().ambientLight = {0.10f, 0.11f, 0.16f};

    renderer().setPostProcessShader("shaders/coven/fx.vert.spv", "shaders/coven/fx.frag.spv");
    renderer().setPostProcessEnabled(true);

    sfx_.init();   // silently a no-op for the rest of the game if no audio device exists

    buildShared();
    buildForestSet();
    buildGraveyardSet();
    buildPools();

    auto& cam = scene().createEntity("Camera");
    cam.transform().rotation = {-58.0f, 0.0f, 0.0f};
    auto& cc   = cam.add<vke::CameraComponent>();
    cc.fov     = 42.0f;
    cc.primary = true;
    camera_    = &cam;

    loadCharacters();
    for (int i = 0; i < proto::kMaxWizards; ++i) {
        Wizard w;
        w.ring = makePart("wiz.ring", vke::Primitive::Sphere, {1, 1, 1, 1}, {0, -100, 0}, {1.5f, 0.06f, 1.5f});
        auto& v = scene().createEntity("wiz.visual");
        v.transform().position = {0, -100, 0};
        v.add<vke::SkinnedMeshRendererComponent>();
        w.visual = &v;
        wizards_.push_back(w);
    }

    // shrine visual sets, one per candidate spot; unused ones stay parked
    for (int i = 0; i < proto::kMaxShrines; ++i) {
        Shrine s;
        s.parts[0] = makePart("shrine", vke::Primitive::Sphere, {0.55f, 0.54f, 0.50f, 1}, {0, -100, 0}, {5.2f, 0.14f, 5.2f});
        texify(s.parts[0], texStone_, 0.45f);
        for (int k = 0; k < 3; ++k) {
            s.parts[1 + k] = makePart("stone", vke::Primitive::Cube, {0.55f, 0.54f, 0.52f, 1}, {0, -100, 0}, {0.5f, 1.2f, 0.5f});
            texify(s.parts[1 + k], texStone_, 0.9f);
        }
        auto& l = scene().createEntity("shrinelight");
        l.transform().position = {0, -100, 0};
        auto& lc = l.add<vke::LightComponent>();
        lc.type = vke::LightComponent::Type::Point;
        lc.color = {1.0f, 0.8f, 0.45f};
        lc.intensity = 2.0f;
        lc.range = 8.0f;
        s.parts[4] = &l;
        shrines_.push_back(s);
    }

    setupNetwork();

    layout_ = rollLayout();
    resetMatch(layout_);             // idle arena behind the menu
    screen_ = Screen::Menu;

    // Dev hook for scripted smoke tests / screenshots: start a practice
    // match immediately (COVEN_MAP=1 picks the graveyard).
    if (std::getenv("COVEN_PRACTICE")) {
        if (const char* m = std::getenv("COVEN_MAP")) pickMap_ = std::atoi(m) % kMapCount;
        pending_ = Pending::Practice;
        confirmPick();
    }
}

// world pieces shared by every map: recolored, never parked
void CovenGame::buildShared() {
    ground_ = makePart("ground", vke::Primitive::Plane, {0.10f, 0.22f, 0.14f, 1}, {0, 0, 0}, {44, 1, 44});
    texify(ground_, texMoss_, 0.26f);

    const vec4 hedge{0.06f, 0.13f, 0.09f, 1};
    walls_[0] = makePart("wall", vke::Primitive::Cube, hedge, {0, 0.9f, -20.6f}, {43, 1.8f, 1.2f});
    walls_[1] = makePart("wall", vke::Primitive::Cube, hedge, {0, 0.9f,  20.6f}, {43, 1.8f, 1.2f});
    walls_[2] = makePart("wall", vke::Primitive::Cube, hedge, {-20.6f, 0.9f, 0}, {1.2f, 1.8f, 43});
    walls_[3] = makePart("wall", vke::Primitive::Cube, hedge, { 20.6f, 0.9f, 0}, {1.2f, 1.8f, 43});
    for (auto* w : walls_) texify(w, texMoss_, 0.55f);

    auto& moon = scene().createEntity("moon");
    moon.transform().rotation = {-52.0f, 25.0f, 0.0f};
    auto& ml = moon.add<vke::LightComponent>();
    ml.type = vke::LightComponent::Type::Directional;
    ml.color = {0.55f, 0.62f, 0.95f};
    ml.intensity = 0.55f;
    moon_ = &moon;

    // two atmosphere point lights, moved & recolored per map (8-light budget:
    // this moon + these 2 + 5 shrines = exactly 8)
    for (int k = 0; k < 2; ++k) {
        auto& l = scene().createEntity("atmolight");
        l.transform().position = {0, -100, 0};
        auto& lc = l.add<vke::LightComponent>();
        lc.type = vke::LightComponent::Type::Point;
        lc.intensity = 2.2f;
        lc.range = 7.0f;
        atmoLights_[k] = &l;
    }

    // fireflies in the forest, ghostly wisps in the graveyard — same motes
    for (int i = 0; i < 10; ++i) {
        Firefly f;
        float a = glm::two_pi<float>() * float(i) / 10.0f;
        f.anchor = {std::cos(a) * (7.0f + (i % 3) * 4.0f), 1.3f, std::sin(a) * (7.0f + (i % 4) * 3.0f)};
        f.fa = 0.31f + 0.07f * float(i % 5);
        f.fb = 0.43f + 0.05f * float(i % 3);
        f.fc = 0.27f + 0.06f * float(i % 4);
        f.phase = a * 3.1f;
        f.e = makePart("mote", vke::Primitive::Sphere, {0.95f, 0.95f, 0.55f, 1}, f.anchor, {0.09f, 0.09f, 0.09f});
        fireflies_.push_back(f);
    }
}

// Both build*Set functions register every piece through this so applyMap()
// can later null/restore its mesh (see WorldPiece, game.hpp) instead of just
// moving it off-world — the renderer has no frustum culling, so a parked
// piece that still has a mesh is a fully wasted draw call every frame.
static void addWorldPiece(std::vector<WorldPiece>& set, vke::Entity* e) {
    auto* mr = e->get<vke::MeshRendererComponent>();
    set.push_back({e, e->transform().position, mr ? mr->mesh : nullptr});
}

void CovenGame::buildForestSet() {
    auto add = [&](vke::Entity* e) { addWorldPiece(forestSet_, e); };

    static const vec3 kTrees[] = {
        {6.0f, -3.0f, 1.00f}, {15.0f, 3.0f, 1.15f}, {3.0f, 9.0f, 0.90f},
        {16.0f, -11.0f, 1.10f}, {9.0f, -14.0f, 1.00f},
    };
    for (const auto& t : kTrees)
        for (float m : {1.0f, -1.0f}) {
            vec3 p{t.x * m, 0.0f, t.y * m};
            float s = t.z;
            forestObs_.push_back({p, kTreeR, true});
            vke::Entity* trunk = makePart("trunk", vke::Primitive::Cube, {0.75f, 0.62f, 0.50f, 1}, p + vec3(0, 1.2f, 0), {0.55f, 2.4f, 0.55f});
            texify(trunk, texBark_, 0.9f);
            add(trunk);
            add(makePart("canopy", vke::Primitive::Sphere, {0.10f, 0.30f, 0.22f, 1}, p + vec3(0, 2.9f, 0), vec3(2.4f, 2.0f, 2.4f) * s));
            add(makePart("canopy", vke::Primitive::Sphere, {0.13f, 0.36f, 0.24f, 1}, p + vec3(0.5f, 4.0f, 0.3f), vec3(1.5f, 1.3f, 1.5f) * s));
            add(makePart("canopy", vke::Primitive::Sphere, {0.08f, 0.26f, 0.19f, 1}, p + vec3(-0.6f, 3.4f, -0.4f), vec3(1.2f, 1.0f, 1.2f) * s));
        }

    static const vec4 kGrassSpots[] = {
        {3.5f, 4.0f, 1.8f, 0}, {-8.0f, 2.0f, 2.2f, 0}, {12.0f, -6.0f, 1.5f, 0},
        {-2.0f, 12.0f, 2.0f, 0}, {7.0f, 15.0f, 1.6f, 0}, {-14.0f, -13.0f, 2.4f, 0},
        {17.0f, 8.0f, 1.4f, 0},
    };
    for (const auto& g : kGrassSpots)
        for (float m : {1.0f, -1.0f})
            add(makePart("grass", vke::Primitive::Sphere, {0.07f, 0.17f, 0.10f, 1},
                         {g.x * m, 0.03f, g.y * m}, {g.z, 0.05f, g.z}));
    static const vec3 kRocks[] = {{5.0f, -8.5f, 0.8f}, {-12.0f, 7.0f, 0.6f}, {1.5f, -17.0f, 0.9f}};
    for (const auto& r : kRocks)
        for (float m : {1.0f, -1.0f})
            {
                vke::Entity* rock = makePart("rock", vke::Primitive::Sphere, {0.55f, 0.57f, 0.60f, 1},
                                             {r.x * m, 0.16f, r.y * m}, {r.z, r.z * 0.6f, r.z});
                texify(rock, texStone_, 0.6f);
                add(rock);
            }

    int k = 0;
    for (float m : {1.0f, -1.0f}) {
        vec3 p{-4.0f * m, 0.0f, 6.0f * m};
        atmoSpots_[MapForest][k++] = p;
        add(makePart("shroom", vke::Primitive::Sphere, {0.20f, 0.95f, 0.80f, 1}, p + vec3(0.0f, 0.20f, 0.0f), {0.42f, 0.40f, 0.42f}));
        add(makePart("shroom", vke::Primitive::Sphere, {0.25f, 0.85f, 0.90f, 1}, p + vec3(0.5f, 0.14f, 0.2f), {0.28f, 0.26f, 0.28f}));
        add(makePart("shroom", vke::Primitive::Sphere, {0.20f, 0.95f, 0.80f, 1}, p + vec3(-0.3f, 0.12f, 0.4f), {0.22f, 0.22f, 0.22f}));
    }
}

void CovenGame::buildGraveyardSet() {
    auto add = [&](vke::Entity* e) { addWorldPiece(graveSet_, e); };
    const vec4 stone{0.66f, 0.66f, 0.72f, 1}, darkStone{0.48f, 0.48f, 0.54f, 1};

    // crypts: big blockers with a little cross on the roof
    static const vec2 kCrypts[] = {{7.0f, -5.0f}, {13.0f, 8.0f}};
    for (const auto& c : kCrypts)
        for (float m : {1.0f, -1.0f}) {
            vec3 p{c.x * m, 0.0f, c.y * m};
            graveObs_.push_back({p, 2.0f, true});
            vke::Entity* parts[4] = {
                makePart("crypt", vke::Primitive::Cube, stone, p + vec3(0, 1.1f, 0), {3.0f, 2.2f, 2.4f}),
                makePart("crypt", vke::Primitive::Cube, darkStone, p + vec3(0, 2.45f, 0), {3.4f, 0.5f, 2.8f}),
                makePart("cross", vke::Primitive::Cube, darkStone, p + vec3(0, 3.3f, 0), {0.16f, 0.9f, 0.16f}),
                makePart("cross", vke::Primitive::Cube, darkStone, p + vec3(0, 3.5f, 0), {0.6f, 0.16f, 0.16f}),
            };
            for (auto* c : parts) { texify(c, texStone_, 0.35f); add(c); }
        }

    // bare dead trees: trunk + two crooked branches
    static const vec2 kDeadTrees[] = {{15.0f, -2.0f}, {4.0f, 12.0f}};
    const vec4 deadWood{0.15f, 0.12f, 0.10f, 1};
    for (const auto& t : kDeadTrees)
        for (float m : {1.0f, -1.0f}) {
            vec3 p{t.x * m, 0.0f, t.y * m};
            graveObs_.push_back({p, 0.8f, true});
            vke::Entity* dt = makePart("deadtree", vke::Primitive::Cube, {0.45f, 0.38f, 0.32f, 1}, p + vec3(0, 1.4f, 0), {0.4f, 2.8f, 0.4f});
            texify(dt, texBark_, 1.1f);
            add(dt);
            vke::Entity* b1 = makePart("branch", vke::Primitive::Cube, {0.45f, 0.38f, 0.32f, 1}, p + vec3(0.55f, 2.7f, 0), {1.3f, 0.16f, 0.16f});
            b1->transform().rotation = {0, 0, 35.0f};
            texify(b1, texBark_, 1.1f);
            add(b1);
            vke::Entity* b2 = makePart("branch", vke::Primitive::Cube, {0.45f, 0.38f, 0.32f, 1}, p + vec3(-0.45f, 2.2f, 0.1f), {1.1f, 0.14f, 0.14f});
            b2->transform().rotation = {0, 25.0f, -30.0f};
            texify(b2, texBark_, 1.1f);
            add(b2);
        }

    // gravestone rows: low cover — block movement but NOT bolts
    static const vec4 kGraveRows[] = {   // x, z, per-stone step x, step z
        {9.0f, 13.0f, 1.2f, 0.0f}, {3.0f, -8.0f, 0.0f, 1.2f}, {16.0f, 1.0f, 0.0f, 1.2f},
    };
    const vec4 graveStone{0.50f, 0.50f, 0.53f, 1};
    for (const auto& row : kGraveRows)
        for (float m : {1.0f, -1.0f})
            for (int i = -1; i <= 1; ++i) {
                vec3 p{(row.x + row.z * float(i)) * m, 0.0f, (row.y + row.w * float(i)) * m};
                graveObs_.push_back({p, 0.55f, false});
                vke::Entity* g = makePart("grave", vke::Primitive::Cube, graveStone, p + vec3(0, 0.45f, 0), {0.55f, 0.95f, 0.18f});
                g->transform().rotation = {0, float(i) * 9.0f + m * 5.0f, 0};
                texify(g, texStone_, 1.0f);
                add(g);
            }

    // fog patches, scattered bones, ghost flames
    static const vec2 kFog[] = {{5.0f, 5.0f}, {-10.0f, -3.0f}, {2.0f, -14.0f}, {14.0f, -8.0f}};
    for (const auto& f : kFog)
        for (float m : {1.0f, -1.0f})
            add(makePart("fog", vke::Primitive::Sphere, {0.14f, 0.15f, 0.17f, 1},
                         {f.x * m, 0.03f, f.y * m}, {2.1f, 0.05f, 2.1f}));
    static const vec2 kBones[] = {{8.4f, -3.6f}, {-12.2f, 6.4f}, {1.8f, 10.5f}};
    for (const auto& b : kBones)
        for (float m : {1.0f, -1.0f})
            add(makePart("bone", vke::Primitive::Sphere, {0.85f, 0.83f, 0.75f, 1},
                         {b.x * m, 0.12f, b.y * m}, {0.18f, 0.14f, 0.18f}));

    int k = 0;
    for (float m : {1.0f, -1.0f}) {
        vec3 p{5.0f * m, 0.0f, 6.0f * m};
        atmoSpots_[MapGraveyard][k++] = p;
        add(makePart("ghostflame", vke::Primitive::Sphere, {0.55f, 1.0f, 0.65f, 1}, p + vec3(0, 0.45f, 0), {0.30f, 0.42f, 0.30f}));
        add(makePart("ghostflame", vke::Primitive::Sphere, {0.75f, 1.0f, 0.85f, 1}, p + vec3(0, 0.80f, 0), {0.16f, 0.24f, 0.16f}));
    }
}

void CovenGame::applyMap(int map) {
    if (map == currentMap_) return;
    currentMap_ = map;
    // Both maps are always fully built; the inactive one is parked off-world
    // AND stripped of its mesh (renderer has no culling — an unparked mesh
    // still costs a full draw call even sitting 200 units under the arena).
    auto place = [](std::vector<WorldPiece>& set, bool active) {
        for (auto& piece : set) {
            piece.e->transform().position = active ? piece.home : piece.home + vec3(0, -200.0f, 0);
            if (auto* mr = piece.e->get<vke::MeshRendererComponent>())
                mr->mesh = active ? piece.mesh : nullptr;
        }
    };
    place(forestSet_, map == MapForest);
    place(graveSet_, map == MapGraveyard);
    obstacles_ = map == MapForest ? forestObs_ : graveObs_;
    sfx_.setMap(map);

    auto* moonLight = moon_->get<vke::LightComponent>();
    auto* groundMr = ground_->get<vke::MeshRendererComponent>();
    if (map == MapForest) {
        if (groundMr) groundMr->material.texture = texMoss_;
        setColor(ground_, {0.55f, 0.75f, 0.60f, 1});
        for (auto* w : walls_) setColor(w, {0.30f, 0.48f, 0.34f, 1});
        moonLight->color = {0.55f, 0.62f, 0.95f};
        moonLight->intensity = 0.55f;
        renderer().ambientLight = {0.10f, 0.11f, 0.16f};
        for (auto* l : atmoLights_) {
            auto* lc = l->get<vke::LightComponent>();
            lc->color = {0.25f, 0.9f, 0.75f};
            lc->intensity = 2.2f;
        }
    } else {
        if (groundMr) groundMr->material.texture = texDead_;
        setColor(ground_, {0.55f, 0.42f, 0.28f, 1});    // dead earth, fights the green moon
        for (auto* w : walls_) setColor(w, {0.30f, 0.30f, 0.24f, 1});
        moonLight->color = {0.52f, 0.74f, 0.60f};       // sickly green moon
        moonLight->intensity = 0.48f;
        renderer().ambientLight = {0.115f, 0.105f, 0.095f};
        for (auto* l : atmoLights_) {
            auto* lc = l->get<vke::LightComponent>();
            lc->color = {0.35f, 1.0f, 0.55f};
            lc->intensity = 2.0f;
        }
    }
    for (int k = 0; k < 2; ++k)
        atmoLights_[k]->transform().position = atmoSpots_[map][k] + vec3(0, 0.8f, 0);
}

void CovenGame::buildPools() {
    for (int i = 0; i < 24; ++i) {
        Projectile p;
        p.e = makePart("bolt", vke::Primitive::Sphere, {1.0f, 0.55f, 0.15f, 1}, {0, -100, 0}, {0.7f, 0.7f, 0.7f});
        bolts_.push_back(p);
    }
    for (int i = 0; i < 64; ++i) {
        Effect fx;
        fx.e = makePart("fx", vke::Primitive::Sphere, {1, 1, 1, 1}, {0, -100, 0}, {1, 0.05f, 1});
        effects_.push_back(fx);
    }
    blasts_.resize(12);
    dmgNumbers_.resize(24);
}

// ------------------------------------------------------------- match setup

Layout CovenGame::rollLayout() {
    Layout l;
    l.matchId = uint8_t(layout_.matchId + 1);
    std::uniform_int_distribution<int> coin(0, 99);
    bool pairA = coin(rng_) < 55, pairB = coin(rng_) < 55, center = coin(rng_) < 40;
    if (!pairA && !pairB) pairA = true;              // never fewer than 2 shrines
    std::uniform_int_distribution<int> anyRole(0, kRoleCount - 1);
    auto addPair = [&](int s0, int s1) {
        int role = anyRole(rng_);                    // symmetric pairs share a role — fair
        l.shrines[l.count++] = {uint8_t(s0), uint8_t(role)};
        l.shrines[l.count++] = {uint8_t(s1), uint8_t(role)};
    };
    if (pairA) addPair(0, 1);
    if (pairB) addPair(2, 3);
    if (center) l.shrines[l.count++] = {4, uint8_t(anyRole(rng_))};
    return l;
}

void CovenGame::initWizard(int i, int team, int role, const vec3& pos) {
    Wizard& w = wizards_[i];
    w.used = true;
    w.team = team; w.role = role; w.pos = pos; w.moveTarget = pos; w.netPos = pos;
    w.hp = kRoles[role].maxHp;
    w.cd = 0; w.root = 0; w.slow = 0; w.haste = 0; w.empower = 0; w.vel = {0, 0, 0};
    w.moving = false; w.netMoving = false; w.alive = true; w.selected = false;
    w.bobPhase = 0; w.bob = 0; w.castAnim = 0; w.aiThink = float(i) * 0.07f;
    w.faceYaw = glm::degrees(std::atan2(pos.x, pos.z));   // face the arena center
    w.dressedAs = -1;                // syncVisuals re-dresses (also revives corpses)
    // restore the ring's mesh unconditionally: harmless if it was already
    // set, required if this slot was parked (mesh cleared) by a past match
    if (auto* mr = w.ring->get<vke::MeshRendererComponent>())
        mr->mesh = renderer().primitive(vke::Primitive::Sphere);
}

void CovenGame::resetMatch(const Layout& layout) {
    layout_ = layout;
    applyMap(layout.map);
    initWizard(0, 0, layout.startRoles[0][0], {-1.4f, 0.0f,  15.0f});
    initWizard(1, 0, layout.startRoles[0][1], { 1.4f, 0.0f,  15.0f});
    initWizard(2, 1, layout.startRoles[1][0], { 1.4f, 0.0f, -15.0f});
    initWizard(3, 1, layout.startRoles[1][1], {-1.4f, 0.0f, -15.0f});
    roster_[0] = {0, 1};
    roster_[1] = {2, 3};

    for (int i = 0; i < proto::kMaxShrines; ++i) {
        Shrine& s = shrines_[i];
        s.progress = 0; s.capturingTeam = -1;
        s.used = i < layout.count;
        int slot = 4 + i;
        if (s.used) {
            s.spot = layout.shrines[i].spot;
            s.wizard = slot;
            vec3 p = kShrineSpots[s.spot];
            if (auto* mr = s.parts[0]->get<vke::MeshRendererComponent>())
                mr->mesh = renderer().primitive(vke::Primitive::Sphere);   // restore: may have
            s.parts[0]->transform().position = p + vec3(0, 0.04f, 0);     // been parked unused
            for (int k = 0; k < 3; ++k) {                                 // by a previous match
                if (auto* mr = s.parts[1 + k]->get<vke::MeshRendererComponent>())
                    mr->mesh = renderer().primitive(vke::Primitive::Cube);
                float a = glm::radians(90.0f + 120.0f * float(k));
                s.parts[1 + k]->transform().position = p + vec3(std::cos(a) * 2.2f, 0.55f, std::sin(a) * 2.2f);
            }
            s.parts[4]->transform().position = p + vec3(0, 1.2f, 0);
            initWizard(slot, -1, layout.shrines[i].role, p);
        } else {
            s.wizard = -1;
            for (auto* part : s.parts) {   // parts[4] is a light: no MeshRendererComponent,
                part->transform().position = {0, -100, 0};   // so the mesh clear below is a no-op
                if (auto* mr = part->get<vke::MeshRendererComponent>()) mr->mesh = nullptr;
            }
            Wizard& w = wizards_[slot];
            w.used = false; w.alive = false;
            w.ring->transform().position = {0, -100, 0};
            w.visual->transform().position = {0, -100, 0};
            if (auto* mr = w.ring->get<vke::MeshRendererComponent>()) mr->mesh = nullptr;
            if (auto* smr = w.visual->get<vke::SkinnedMeshRendererComponent>()) smr->model = nullptr;
        }
    }

    for (auto& b : bolts_)    deactivateBolt(b);
    for (auto& fx : effects_) deactivateEffect(fx);
    for (auto& bl : blasts_)  bl.active = false;
    for (auto& d : dmgNumbers_) d.active = false;
    killFeed_.clear();

    for (int i : roster_[myTeam_]) wizards_[i].selected = true;
    gameOver_ = 0;
    hintTimer_ = 9.0f;
    recruitFlash_ = 0.0f;
    hitFlash_ = 0.0f;
    haveState_ = false;
    posTimer_ = stateTimer_ = 0.0f;

    camera_->transform().rotation = {-58.0f, myTeam_ == 1 ? 180.0f : 0.0f, 0.0f};
    camFocus_ = {0.0f, 0.0f, myTeam_ == 1 ? -12.0f : 12.0f};
}

Layout CovenGame::rematchLayout() {          // fresh shrines, same picks & map
    Layout l = rollLayout();
    l.map = layout_.map;
    for (int t = 0; t < 2; ++t)
        for (int k = 0; k < 2; ++k) l.startRoles[t][k] = layout_.startRoles[t][k];
    return l;
}

void CovenGame::openPicker(Pending action) {
    pending_ = action;
    screen_ = Screen::Pick;
}

void CovenGame::confirmPick() {
    switch (pending_) {
    case Pending::Practice: {
        online_ = false; practice_ = true; myTeam_ = 0;
        Layout l = rollLayout();
        l.map = uint8_t(pickMap_);
        l.startRoles[0][0] = uint8_t(myPick_[0]);
        l.startRoles[0][1] = uint8_t(myPick_[1]);
        std::uniform_int_distribution<int> normie(0, RAldous - 1);   // AI drafts too,
        int a = normie(rng_), b = normie(rng_);                      // no specials
        while (b == a) b = normie(rng_);
        l.startRoles[1][0] = uint8_t(a);
        l.startRoles[1][1] = uint8_t(b);
        resetMatch(l);
        screen_ = Screen::Playing;
        break;
    }
    case Pending::Host: hostGame(); break;   // -> HostWait; match starts on the peer's Pick
    case Pending::Join: joinGame(joinPin_); break;
    }
}

void CovenGame::startPractice() { openPicker(Pending::Practice); }

// ------------------------------------------------------------------ spells

void CovenGame::spawnEffect(const vec3& pos, float r0, float r1, float dur, const vec4& color,
                            float y, bool sphere) {
    for (auto& fx : effects_) {
        if (fx.active) continue;
        fx.active = true; fx.sphere = sphere;
        fx.t = 0; fx.dur = dur; fx.r0 = r0; fx.r1 = r1;
        fx.pos = pos; fx.pos.y = y;
        if (auto* mr = fx.e->get<vke::MeshRendererComponent>())
            mr->mesh = renderer().primitive(vke::Primitive::Sphere);
        setColor(fx.e, color);
        return;
    }
}

void CovenGame::spawnDamageNumber(const vec3& pos, float amount, bool good) {
    for (auto& d : dmgNumbers_) {
        if (d.active) continue;
        d.active = true; d.t = 0; d.pos = pos; d.good = good;
        std::snprintf(d.text, sizeof d.text, "%s%d", good ? "+" : "-", int(std::abs(amount) + 0.5f));
        return;
    }
}

void CovenGame::deactivateBolt(Projectile& b) {
    b.active = false;
    b.e->transform().position = {0, -100, 0};
    if (auto* mr = b.e->get<vke::MeshRendererComponent>()) mr->mesh = nullptr;
}

void CovenGame::deactivateEffect(Effect& fx) {
    fx.active = false;
    fx.e->transform().position = {0, -100, 0};
    if (auto* mr = fx.e->get<vke::MeshRendererComponent>()) mr->mesh = nullptr;
}

void CovenGame::spawnBolts(const Wizard& w, const vec3& target) {
    const RoleDef& def = kRoles[w.role];
    vec2 d = xz(target) - xz(w.pos);
    float len = glm::length(d);
    if (len < 0.05f) return;
    d /= len;
    vec4 color = w.role == REmber ? vec4(1.0f, 0.55f, 0.15f, 1) : vec4(0.55f, 0.95f, 0.95f, 1);
    // War Chant: empowered casters shoot harder (snapshot at spawn; the host's
    // empower state is the one that matters since only the authority applies hits)
    float damage = def.boltDamage * (w.empower > 0.0f ? kEmpowerFactor : 1.0f);
    for (int k = 0; k < def.boltCount; ++k) {
        float spread = glm::radians(12.0f) * (float(k) - float(def.boltCount - 1) * 0.5f);
        float cs = std::cos(spread), sn = std::sin(spread);
        vec2 dir{d.x * cs - d.y * sn, d.x * sn + d.y * cs};
        for (auto& b : bolts_) {
            if (b.active) continue;
            b.active = true; b.team = w.team;
            b.damage = damage; b.life = def.boltLife; b.trailT = 0;
            b.pos = w.pos + vec3(dir.x, 0, dir.y) * 0.7f; b.pos.y = 1.05f;
            b.vel = vec3(dir.x, 0, dir.y) * def.boltSpeed;
            if (auto* mr = b.e->get<vke::MeshRendererComponent>())
                mr->mesh = renderer().primitive(vke::Primitive::Sphere);
            setColor(b.e, color);
            // comet look: stretch the bolt along its flight direction
            b.e->transform().rotation = {0, glm::degrees(std::atan2(-dir.x, -dir.y)), 0};
            b.e->transform().scale = {0.5f, 0.5f, 1.15f};
            break;
        }
    }
}

void CovenGame::castSpell(int wi, vec3 target, bool remoteVisualOnly) {
    Wizard& w = wizards_[wi];
    if (!w.used || !w.alive || gameOver_) return;
    if (!remoteVisualOnly && w.cd > 0.0f) return;
    target.y = 0.0f;
    const RoleDef& def = kRoles[w.role];

    vec2 face = xz(target) - xz(w.pos);              // snap to face the cast
    if (glm::length(face) > 0.05f)
        w.faceYaw = glm::degrees(std::atan2(-face.x, -face.y));

    if (def.cat != CatAttack) {                      // area spells are range-clamped
        vec3 d = target - w.pos;
        float len = glm::length(xz(d));
        if (len > kCastRange) target = w.pos + d * (kCastRange / len);
    }

    switch (w.role) {
    case REmber:
    case RGale:
        spawnBolts(w, target);
        break;
    case RBloom:
        if (authority())
            for (auto& a : wizards_)
                if (a.used && a.alive && a.team == w.team && dist2D(a.pos, target) <= def.areaR) {
                    float healed = std::min(kRoles[a.role].maxHp, a.hp + 30.0f) - a.hp;
                    a.hp += healed;
                    if (healed > 0.5f) spawnDamageNumber(a.pos, healed, true);
                }
        spawnEffect(target, 0.5f, def.areaR, 0.4f, {0.35f, 0.95f, 0.45f, 1});
        break;
    case RWisp:
        if (authority())
            for (auto& a : wizards_)
                if (a.used && a.alive && a.team == w.team && dist2D(a.pos, target) <= def.areaR)
                    a.haste = kHasteTime;
        spawnEffect(target, 0.5f, def.areaR, 0.4f, {1.0f, 0.9f, 0.4f, 1});
        break;
    case RThorn:
    case RFrost: {
        for (auto& bl : blasts_) {
            if (bl.active) continue;
            bl.active = true; bl.role = w.role; bl.team = w.team;
            bl.pos = target; bl.t = kBlastDelay;
            break;
        }
        // telegraph ring: your casts show in the spell color, hostile ones in red
        vec4 tele = w.team == myTeam_ ? def.body : vec4(1.0f, 0.30f, 0.18f, 1);
        spawnEffect(target, 0.3f, def.areaR, kBlastDelay, tele);
        break;
    }
    case RAldous:                                    // Time Stop: global, no dodge —
        for (auto& t : wizards_)                     // the counterplay is killing Aldous
            if (t.used && t.alive && t.team >= 0 && t.team != w.team) {
                if (authority()) t.root = kStopTime;
                spawnEffect(t.pos, 0.4f, 1.3f, 0.5f, {0.55f, 0.40f, 1.0f, 1});
            }
        spawnEffect(w.pos, 0.5f, 22.0f, 0.8f, {0.45f, 0.35f, 0.95f, 1});
        break;
    case RKamnous:                                   // War Chant: global ally buff
        for (auto& a : wizards_)
            if (a.used && a.alive && a.team == w.team) {
                if (authority()) a.empower = kEmpowerTime;
                spawnEffect(a.pos, 0.4f, 1.3f, 0.5f, {1.0f, 0.45f, 0.25f, 1});
            }
        spawnEffect(w.pos, 0.5f, 22.0f, 0.8f, {1.0f, 0.55f, 0.25f, 1});
        break;
    }

    spawnEffect(w.pos, 0.3f, 0.9f, 0.2f, {1, 1, 1, 1}, 0.09f);
    sfx_.play(kCastClip[w.role], w.pos, isSpecial(w.role) ? 1.1f : 0.85f);
    w.cd = def.cooldown;
    w.castAnim = chars_[w.dressedAs >= 0 ? w.dressedAs : 0].castDur * 0.8f;

    if (!remoteVisualOnly && online_) {
        proto::Cast msg{layout_.matchId, uint8_t(wi), target.x, target.z};
        network().send(proto::ChCast, proto::pack(msg), true);
    }
}

void CovenGame::updateBlasts(float dt) {
    for (auto& bl : blasts_) {
        if (!bl.active) continue;
        bl.t -= dt;
        if (bl.t > 0.0f) continue;
        bl.active = false;
        const RoleDef& def = kRoles[bl.role];
        vec4 burst = bl.role == RThorn ? vec4(0.55f, 0.25f, 0.85f, 1) : vec4(0.55f, 0.80f, 1.0f, 1);
        spawnEffect(bl.pos, def.areaR * 0.4f, def.areaR, 0.35f, burst);
        sfx_.play(Sfx::Clip::BlastResolve, bl.pos);
        if (!authority()) continue;
        for (auto& t : wizards_) {
            if (!t.used || !t.alive || t.team < 0 || t.team == bl.team) continue;
            if (dist2D(t.pos, bl.pos) > def.areaR) continue;
            if (bl.role == RThorn) t.root = kRootTime;
            else                   t.slow = kSlowTime;
        }
    }
}

// ------------------------------------------------------------- input

bool CovenGame::keyPressed(int key) {
    bool down = window().keyDown(key);
    bool was  = prevKeys_.count(key) ? prevKeys_[key] : false;
    prevKeys_[key] = down;
    return down && !was;
}

void CovenGame::handleInput() {
    cursor_ = cursorOnGround();
    bool lmb = window().mouseButtonDown(vke::Mouse::Left);
    bool rmb = window().mouseButtonDown(vke::Mouse::Right);
    bool shift = window().keyDown(vke::Key::LeftShift) || window().keyDown(vke::Key::RightShift);
    double mx, my; window().cursorPos(mx, my);
    vec2 mouse{float(mx), float(my)};

    if (keyPressed(vke::Key::F11)) setFullscreen(!isFullscreen());
    if (keyPressed(vke::Key::Escape)) { leaveToMenu(nullptr); return; }
    if (keyPressed(vke::Key::R) && gameOver_) {
        if (authority()) {
            resetMatch(rematchLayout());     // same picks & map, fresh shrines
            if (online_) sendSetup();
        }
        // clients wait for the host's Setup
    }
    if (gameOver_) { lmbWas_ = lmb; rmbWas_ = rmb; return; }

    if (keyPressed(vke::Key::A) || keyPressed(vke::Key::Space))
        for (int i : roster_[myTeam_]) wizards_[i].selected = wizards_[i].alive;

    for (int n = 0; n < int(roster_[myTeam_].size()); ++n)
        if (keyPressed(vke::Key::Num1 + n)) castSpell(roster_[myTeam_][n], cursor_, false);

    if (lmb && !lmbWas_) { dragStart_ = mouse; dragging_ = false; dragFromCard_ = cardClick(mouse); }
    if (lmb && !dragFromCard_ && glm::length(mouse - dragStart_) > 6.0f) dragging_ = true;
    if (!lmb && lmbWas_ && !dragFromCard_) {
        if (dragging_) {
            vec2 lo = glm::min(dragStart_, mouse), hi = glm::max(dragStart_, mouse);
            for (int i : roster_[myTeam_]) {
                Wizard& w = wizards_[i];
                if (!shift) w.selected = false;
                vec2 s;
                if (w.alive && worldToScreen(w.pos + vec3(0, 1, 0), s) &&
                    s.x >= lo.x && s.x <= hi.x && s.y >= lo.y && s.y <= hi.y)
                    w.selected = true;
            }
        } else {
            int best = -1; float bestD = 1.4f;
            for (int i : roster_[myTeam_]) {
                float d = dist2D(wizards_[i].pos, cursor_);
                if (wizards_[i].alive && d < bestD) { best = i; bestD = d; }
            }
            if (!shift) for (int i : roster_[myTeam_]) wizards_[i].selected = false;
            if (best >= 0) wizards_[best].selected = true;
        }
        dragging_ = false;
    }

    if (rmb && !rmbWas_) {
        std::vector<int> group;
        for (int i : roster_[myTeam_]) if (wizards_[i].selected && wizards_[i].alive) group.push_back(i);
        if (group.empty())
            for (int i : roster_[myTeam_]) if (wizards_[i].alive) group.push_back(i);
        for (size_t k = 0; k < group.size(); ++k) {
            vec3 off{0.0f};
            if (group.size() > 1) {
                float a = glm::two_pi<float>() * float(k) / float(group.size());
                off = {std::cos(a) * 1.1f, 0.0f, std::sin(a) * 1.1f};
            }
            wizards_[group[k]].moveTarget = cursor_ + off;
            wizards_[group[k]].moving = true;
        }
        spawnEffect(cursor_, 0.7f, 0.15f, 0.3f, {0.3f, 0.9f, 1.0f, 1});
        sfx_.play(Sfx::Clip::UiClick, cursor_, 0.30f);
    }

    lmbWas_ = lmb; rmbWas_ = rmb;
}

bool CovenGame::cardClick(const vec2& mouse) {
    for (int n = 0; n < int(roster_[myTeam_].size()); ++n) {
        vec2 lo, hi; cardRect(n, lo, hi);
        if (mouse.x >= lo.x && mouse.x <= hi.x && mouse.y >= lo.y && mouse.y <= hi.y) {
            for (int i : roster_[myTeam_]) wizards_[i].selected = false;
            if (wizards_[roster_[myTeam_][n]].alive) wizards_[roster_[myTeam_][n]].selected = true;
            return true;
        }
    }
    return false;
}

void CovenGame::cardRect(int n, vec2& lo, vec2& hi) {
    const float w = 74, h = 86, pad = 10;
    float total = float(roster_[myTeam_].size()) * (w + pad) - pad;
    lo = {(screenW_ - total) * 0.5f + float(n) * (w + pad), screenH_ - h - 14};
    hi = {lo.x + w, lo.y + h};
}

// ---------------------------------------------------------------------- AI

bool CovenGame::lineOfSight(const vec3& a, const vec3& b) {
    vec2 p = xz(a), q = xz(b);
    vec2 d = q - p;
    float len = glm::length(d);
    if (len < 1e-4f) return true;
    d /= len;
    for (const auto& o : obstacles_) {
        if (!o.blocksBolts) continue;            // gravestones are shoulder-high
        vec2 c = xz(o.pos) - p;
        float along = std::clamp(glm::dot(c, d), 0.0f, len);
        if (glm::length(c - d * along) < o.r + 0.35f) return false;
    }
    return true;
}

int CovenGame::nearestWizard(const vec3& from, int team, float maxD) {
    int best = -1; float bestD = maxD;
    for (int i = 0; i < int(wizards_.size()); ++i) {
        Wizard& w = wizards_[i];
        if (!w.used || !w.alive || w.team != team) continue;
        float d = dist2D(w.pos, from);
        if (d < bestD) { best = i; bestD = d; }
    }
    return best;
}

void CovenGame::updateAI(float dt) {
    for (int i : roster_[1]) {
        Wizard& w = wizards_[i];
        if (!w.alive) continue;
        w.aiThink -= dt;
        if (w.aiThink > 0.0f) continue;
        w.aiThink = 0.25f;
        const RoleDef& def = kRoles[w.role];

        int ti = nearestWizard(w.pos, 0);
        if (ti < 0) return;
        Wizard& target = wizards_[ti];
        float dist = dist2D(w.pos, target.pos);

        bool onShrineRun = false;
        for (auto& s : shrines_) {
            if (!s.used || s.wizard < 0 || int(roster_[1].size()) >= proto::kMaxCoven) continue;
            int p = nearestWizard(kShrineSpots[s.spot], 0, 8.0f);
            int mine = nearestWizard(kShrineSpots[s.spot], 1);
            if (p < 0 && mine == i) {
                w.moveTarget = kShrineSpots[s.spot]; w.moving = true;
                onShrineRun = true;
                break;
            }
        }
        if (onShrineRun) continue;

        switch (def.cat) {
        case CatAttack: {
            float maxShot = def.boltSpeed * def.boltLife * 0.85f;
            float hold = std::min(7.5f, maxShot - 1.5f);
            if (lineOfSight(w.pos, target.pos)) {
                vec3 stand = target.pos + (dist > 0.1f ? (w.pos - target.pos) * (hold / dist) : vec3(hold, 0, 0));
                w.moveTarget = stand; w.moving = dist2D(w.pos, stand) > 1.0f;
                if (w.cd <= 0.0f && dist < maxShot)
                    castSpell(i, target.pos + target.vel * (dist / def.boltSpeed) * 0.8f, false);
            } else { w.moveTarget = target.pos; w.moving = true; }
            break;
        }
        case CatSupport: {
            vec3 centroid{0.0f}; int n = 0;
            for (int j : roster_[1]) if (wizards_[j].alive) { centroid += wizards_[j].pos; ++n; }
            if (n > 0) centroid /= float(n);
            vec3 away = centroid - target.pos;
            float al = glm::length(xz(away));
            w.moveTarget = centroid + (al > 0.1f ? away * (3.0f / al) : vec3(0, 0, -3.0f));
            w.moving = dist2D(w.pos, w.moveTarget) > 1.0f;
            if (w.role == RBloom) {
                int hurt = -1; float worst = 0.72f;
                for (int j : roster_[1]) {
                    Wizard& a = wizards_[j];
                    float frac = a.hp / kRoles[a.role].maxHp;
                    if (a.alive && frac < worst && dist2D(a.pos, w.pos) < kCastRange) { hurt = j; worst = frac; }
                }
                if (hurt >= 0 && w.cd <= 0.0f) castSpell(i, wizards_[hurt].pos, false);
            } else if (w.cd <= 0.0f && dist < 9.0f) {
                castSpell(i, centroid, false);       // Wisp: quicken the squad when pressed
            }
            break;
        }
        case CatControl: {
            w.moveTarget = target.pos + (dist > 0.1f ? (w.pos - target.pos) * (6.5f / dist) : vec3(6.5f, 0, 0));
            w.moving = dist2D(w.pos, w.moveTarget) > 1.0f;
            float castDist = w.role == RAldous ? 12.0f : 8.5f;   // Time Stop is global
            if (w.cd <= 0.0f && dist < castDist)
                castSpell(i, target.pos + target.vel * (kBlastDelay + 0.25f), false);
            break;
        }
        }
    }
}

// -------------------------------------------------------------- simulation

void CovenGame::updateMovement(float dt) {
    for (auto& w : wizards_) {
        if (!w.used || !w.alive) continue;
        bool localSim = !online_ || w.team == myTeam_ || w.team < 0;
        vec3 before = w.pos;

        if (localSim) {
            if (w.moving && w.root <= 0.0f) {
                vec2 d = xz(w.moveTarget) - xz(w.pos);
                float len = glm::length(d);
                if (len < 0.2f) w.moving = false;
                else {
                    d /= len;
                    float speed = kRoles[w.role].speed
                                * (w.haste > 0.0f ? kHasteFactor : 1.0f)
                                * (w.slow > 0.0f ? kSlowFactor : 1.0f);
                    float step = std::min(speed * dt, len);
                    w.pos += vec3(d.x, 0, d.y) * step;
                    w.bobPhase += dt * speed * 1.8f;
                    w.bob = std::sin(w.bobPhase) * 0.07f;
                    w.faceYaw = lerpAngle(w.faceYaw, glm::degrees(std::atan2(-d.x, -d.y)), 12.0f * dt);
                }
            }
            if (!w.moving || w.root > 0.0f) w.bob *= std::max(0.0f, 1.0f - 10.0f * dt);

            for (const auto& o : obstacles_) {
                vec2 d = xz(w.pos) - xz(o.pos);
                float len = glm::length(d);
                float minD = o.r + kWizardR;
                if (len < minD && len > 1e-4f) { d *= (minD - len) / len; w.pos += vec3(d.x, 0, d.y); }
            }
            w.pos.x = std::clamp(w.pos.x, -kArenaHalf, kArenaHalf);
            w.pos.z = std::clamp(w.pos.z, -kArenaHalf, kArenaHalf);
        } else {
            // remote coven: lerp toward the latest snapshot
            if (dist2D(w.pos, w.netPos) > 8.0f) w.pos = w.netPos;
            else w.pos = glm::mix(w.pos, w.netPos, std::min(1.0f, 12.0f * dt));
            if (w.netMoving) {
                w.bobPhase += dt * kRoles[w.role].speed * 1.8f;
                w.bob = std::sin(w.bobPhase) * 0.07f;
            } else w.bob *= std::max(0.0f, 1.0f - 10.0f * dt);
            vec2 v = xz(w.vel);
            if (glm::length(v) > 0.6f)
                w.faceYaw = lerpAngle(w.faceYaw, glm::degrees(std::atan2(-v.x, -v.y)), 10.0f * dt);
        }

        if (dt > 0.0f) w.vel = glm::mix(w.vel, (w.pos - before) / dt, 0.2f);
    }

    // separation: push only wizards this peer simulates, never lerped replicas
    for (size_t i = 0; i < wizards_.size(); ++i)
        for (size_t j = i + 1; j < wizards_.size(); ++j) {
            Wizard &a = wizards_[i], &b = wizards_[j];
            if (!a.used || !b.used || !a.alive || !b.alive) continue;
            vec2 d = xz(b.pos) - xz(a.pos);
            float len = glm::length(d);
            const float minD = kWizardR * 2.1f;
            if (len >= minD || len <= 1e-4f) continue;
            vec3 push{d.x / len, 0, d.y / len};
            bool aLocal = !online_ || a.team == myTeam_ || a.team < 0;
            bool bLocal = !online_ || b.team == myTeam_ || b.team < 0;
            float overlap = (minD - len) * (aLocal && bLocal ? 0.5f : 1.0f);
            if (aLocal) a.pos -= push * overlap;
            if (bLocal) b.pos += push * overlap;
        }
}

void CovenGame::updateBolts(float dt) {
    for (auto& b : bolts_) {
        if (!b.active) continue;
        b.pos += b.vel * dt;
        b.life -= dt;
        b.trailT += dt;
        vec4 tint{1.0f, 0.75f, 0.35f, 1};
        if (auto* mr = b.e->get<vke::MeshRendererComponent>()) tint = mr->material.albedo;
        while (b.trailT > 0.05f) {
            b.trailT -= 0.05f;
            spawnEffect(b.pos, 0.16f, 0.02f, 0.3f, tint, b.pos.y, true);
        }
        bool dead = b.life <= 0.0f ||
                    std::abs(b.pos.x) > kArenaHalf + 0.5f || std::abs(b.pos.z) > kArenaHalf + 0.5f;
        for (const auto& o : obstacles_)
            if (o.blocksBolts && dist2D(b.pos, o.pos) < o.r + 0.35f) { dead = true; break; }
        if (!dead)
            for (auto& w : wizards_) {
                if (!w.used || !w.alive || w.team < 0 || w.team == b.team) continue;
                if (dist2D(b.pos, w.pos) < kWizardR + 0.35f) {
                    if (authority()) {
                        w.hp -= b.damage;
                        spawnDamageNumber(w.pos, b.damage, false);
                        if (w.team == myTeam_) hitFlash_ = 0.3f;
                    }
                    spawnEffect(w.pos, 0.3f, 1.1f, 0.25f, {1.0f, 0.5f, 0.2f, 1});
                    sfx_.play(Sfx::Clip::Impact, w.pos);
                    dead = true;
                    break;
                }
            }
        if (dead) { spawnEffect(b.pos, 0.25f, 0.6f, 0.2f, {1.0f, 0.7f, 0.3f, 1}); deactivateBolt(b); }
        else b.e->transform().position = b.pos;
    }
}

void CovenGame::updateEffects(float dt) {
    for (auto& fx : effects_) {
        if (!fx.active) continue;
        fx.t += dt;
        if (fx.t >= fx.dur) { deactivateEffect(fx); continue; }
        float k = 1.0f - std::pow(1.0f - fx.t / fx.dur, 3.0f);
        float r = glm::mix(fx.r0, fx.r1, k);
        fx.e->transform().position = fx.pos;
        fx.e->transform().scale = fx.sphere ? vec3(r * 2.0f) : vec3(r * 2.0f, 0.05f, r * 2.0f);
    }
}

void CovenGame::updateShrines(float dt) {
    for (int si = 0; si < int(shrines_.size()); ++si) {
        Shrine& s = shrines_[si];
        if (!s.used || s.wizard < 0) continue;
        vec3 spotPos = kShrineSpots[s.spot];
        bool near[2] = {false, false};
        for (auto& w : wizards_)
            if (w.used && w.alive && w.team >= 0 && dist2D(w.pos, spotPos) < kShrineR) near[w.team] = true;

        int team = near[0] == near[1] ? -1 : (near[0] ? 0 : 1);
        if (team >= 0 && int(roster_[team].size()) < proto::kMaxCoven) {
            if (s.capturingTeam != team) { s.capturingTeam = team; s.progress = 0.0f; }
            s.progress += dt;
            if (s.progress >= kCaptureTime) onRecruit(si, team, true);
        } else {
            s.capturingTeam = -1;
            s.progress = std::max(0.0f, s.progress - dt * 0.7f);
        }
    }
}

void CovenGame::onRecruit(int shrineIdx, int team, bool announceEffects) {
    Shrine& s = shrines_[shrineIdx];
    if (s.wizard < 0) return;
    Wizard& w = wizards_[s.wizard];
    w.team = team;
    roster_[team].push_back(s.wizard);
    if (announceEffects) {
        spawnEffect(kShrineSpots[s.spot], 0.5f, 3.2f, 0.6f, {1.0f, 0.85f, 0.4f, 1});
        sfx_.play(Sfx::Clip::Recruit, kShrineSpots[s.spot]);
        if (team == myTeam_) recruitFlash_ = 4.0f;
        killFeed_.emplace_back(std::string(kRoles[w.role].name) +
                               (team == myTeam_ ? " joins your coven" : " joins the enemy"), 4.0f);
    }
    s.wizard = -1;
    s.progress = 0.0f;
    s.capturingTeam = -1;
}

void CovenGame::addKillFeed(const Wizard& w) {
    killFeed_.emplace_back(std::string(kRoles[w.role].name) +
                           (w.team == myTeam_ ? " has fallen!" : " destroyed"), 4.0f);
    while (killFeed_.size() > 5) killFeed_.pop_front();
}

void CovenGame::onWizardDeath(Wizard& w) {
    w.selected = false;
    spawnEffect(w.pos, 0.4f, 1.6f, 0.5f, {0.4f, 0.4f, 0.45f, 1});
    sfx_.play(Sfx::Clip::Death, w.pos);
    if (w.team == myTeam_) hitFlash_ = 0.5f;
    addKillFeed(w);
    // the puppet plays its death animation and stays as the memorial; the
    // ring (selection/status disc) is done for the match, so park it AND
    // clear its mesh — it would otherwise sit as a free permanent draw call
    // under the map for the rest of the fight (the renderer has no culling).
    w.ring->transform().position = {0, -100, 0};
    if (auto* mr = w.ring->get<vke::MeshRendererComponent>()) mr->mesh = nullptr;
    if (w.dressedAs >= 0) {
        auto* smr = w.visual->get<vke::SkinnedMeshRendererComponent>();
        smr->loop = false;
        smr->speed = 1.0f;
        smr->play(chars_[w.dressedAs].death, /*restart=*/true);
    }
}

void CovenGame::updateDeaths() {
    for (auto& w : wizards_) {
        if (!w.used || !w.alive || w.hp > 0.0f) continue;
        w.alive = false;
        onWizardDeath(w);
    }
    auto aliveCount = [&](int team) {
        int n = 0;
        for (int i : roster_[team]) if (wizards_[i].alive) ++n;
        return n;
    };
    if (gameOver_ == 0) {
        if (aliveCount(0) == 0) gameOver_ = 1;
        else if (aliveCount(1) == 0) gameOver_ = 2;
        if (gameOver_ != 0) {   // this branch only ever runs on the transition frame
            bool won = gameOver_ == (myTeam_ == 0 ? 2 : 1);
            sfx_.playUi(won ? Sfx::Clip::Victory : Sfx::Clip::Defeat);
        }
    }
}

// ----------------------------------------------------------------- visuals

void CovenGame::syncVisuals(float dt) {
    time_ += dt;
    int winnerTeam = gameOver_ == 1 ? 1 : gameOver_ == 2 ? 0 : -1;
    for (auto& w : wizards_) {
        if (!w.used || !w.alive) continue;   // corpses keep their frozen death pose
        bool mine = w.team == myTeam_;

        // dress by relation: my coven & neutrals are living mages, the enemy
        // coven is skeletal (re-dressed on recruit or when Setup flips myTeam_)
        int look = (w.team < 0 || mine) ? 0 : 1;
        if (w.dressedAs != look) dressWizard(w, look);
        const CharSet& cs = chars_[look];
        auto* smr = w.visual->get<vke::SkinnedMeshRendererComponent>();

        w.visual->transform().position = w.pos;
        // KayKit models face +Z, the engine's forward is -Z, hence the +180
        w.visual->transform().rotation = {0, w.faceYaw + 180.0f, 0};

        w.castAnim = std::max(0.0f, w.castAnim - dt);
        if (winnerTeam == w.team) {
            smr->loop = true; smr->speed = 1.0f;
            smr->play(cs.cheer);
        } else if (w.castAnim > 0.0f) {
            smr->loop = false; smr->speed = 1.25f;
            smr->play(cs.cast);
        } else if (w.moving && w.root <= 0.0f) {
            smr->loop = true;
            smr->speed = (w.haste > 0.0f ? kHasteFactor : 1.0f)
                       * (w.slow > 0.0f ? kSlowFactor : 1.0f);
            smr->play(cs.run);
        } else {
            smr->loop = true; smr->speed = 1.0f;
            smr->play(cs.idle);
        }

        vec4 ring = w.team < 0 ? vec4(0.45f, 0.44f, 0.40f, 1)
                  : mine       ? (w.selected ? vec4(0.30f, 0.90f, 1.0f, 1) : vec4(0.10f, 0.30f, 0.70f, 1))
                               : vec4(0.80f, 0.16f, 0.12f, 1);
        if (w.haste > 0.0f)   ring = {1.0f, 0.85f, 0.35f, 1};
        if (w.empower > 0.0f) ring = {1.0f, 0.45f, 0.20f, 1};
        if (w.slow > 0.0f)    ring = {0.55f, 0.80f, 1.0f, 1};
        if (w.root > 0.0f)    ring = {0.60f, 0.25f, 0.85f, 1};
        w.ring->transform().position = w.pos + vec3(0, 0.05f, 0);
        setColor(w.ring, ring);
        float pulse = (mine && w.selected) ? 1.0f + 0.06f * std::sin(time_ * 6.0f) : 1.0f;
        w.ring->transform().scale = vec3(1.5f * pulse, 0.06f, 1.5f * pulse);
    }

    for (auto& f : fireflies_) {
        f.e->transform().position = f.anchor +
            vec3(std::sin(time_ * f.fa + f.phase) * 1.4f,
                 std::sin(time_ * f.fb + f.phase * 2.0f) * 0.5f,
                 std::cos(time_ * f.fc + f.phase) * 1.4f);
        float tw = 0.7f + 0.3f * std::sin(time_ * 2.3f + f.phase * 5.0f);
        vec4 mote = currentMap_ == MapGraveyard ? vec4(0.60f, 0.95f, 0.80f, 1)   // ghost wisps
                                                : vec4(0.95f, 0.95f, 0.55f, 1);  // fireflies
        setColor(f.e, {mote.r * tw, mote.g * tw, mote.b * tw, 1});
    }

    // camera: follow the coven in game, drift gently on menus
    if (screen_ == Screen::Playing) {
        vec3 focus{0.0f}; int n = 0;
        for (int i : roster_[myTeam_]) if (wizards_[i].alive) { focus += wizards_[i].pos; ++n; }
        if (n > 0) {
            focus /= float(n);
            focus.x = std::clamp(focus.x, -9.0f, 9.0f);
            focus.z = std::clamp(focus.z, -10.0f, 10.0f);
            camFocus_ = glm::mix(camFocus_, focus, std::min(1.0f, 4.0f * dt));
        }
    } else {
        vec3 drift{std::sin(time_ * 0.10f) * 4.0f, 0.0f, std::cos(time_ * 0.13f) * 4.0f};
        camFocus_ = glm::mix(camFocus_, drift, std::min(1.0f, 0.8f * dt));
    }
    camera_->transform().position = camFocus_ - camera_->transform().forward() * 26.0f;
}

void CovenGame::updateCameraMatrices() {
    // screenW_/H_ are in *window* coordinates — the space of cursorPos() and
    // ImGui. On Linux this equals the framebuffer; on macOS/Retina it doesn't,
    // so the projection aspect comes from the framebuffer (what the renderer
    // actually uses) while all cursor/HUD math stays in window space.
    VkExtent2D win = window().windowExtent();
    VkExtent2D fb  = window().framebufferExtent();
    screenW_ = std::max(1.0f, float(win.width));
    screenH_ = std::max(1.0f, float(win.height));
    float aspect = float(std::max(1u, fb.width)) / float(std::max(1u, fb.height));
    view_ = glm::inverse(camera_->transform().matrix());
    proj_ = glm::perspective(glm::radians(42.0f), aspect, 0.1f, 500.0f);
    proj_[1][1] *= -1.0f;
}

vec3 CovenGame::cursorOnGround() {
    double cx, cy;
    window().cursorPos(cx, cy);
    vec2 ndc{2.0f * float(cx) / screenW_ - 1.0f, 2.0f * float(cy) / screenH_ - 1.0f};
    glm::mat4 inv = glm::inverse(proj_ * view_);
    vec4 a = inv * vec4(ndc, 0.0f, 1.0f);
    vec4 b = inv * vec4(ndc, 1.0f, 1.0f);
    vec3 p0 = vec3(a) / a.w, p1 = vec3(b) / b.w;
    vec3 dir = p1 - p0;
    if (std::abs(dir.y) < 1e-5f) return {0, 0, 0};
    float t = -p0.y / dir.y;
    vec3 hit = p0 + dir * t;
    hit.x = std::clamp(hit.x, -kArenaHalf, kArenaHalf);
    hit.z = std::clamp(hit.z, -kArenaHalf, kArenaHalf);
    hit.y = 0.0f;
    return hit;
}

bool CovenGame::worldToScreen(const vec3& p, vec2& out) {
    vec4 clip = proj_ * view_ * vec4(p, 1.0f);
    if (clip.w <= 0.0f) return false;
    out = {(clip.x / clip.w + 1.0f) * 0.5f * screenW_,
           (clip.y / clip.w + 1.0f) * 0.5f * screenH_};
    return true;
}

// ------------------------------------------------------------------- frame

void CovenGame::onUpdate(float dt) {
    updateCameraMatrices();

    if (screen_ == Screen::Playing) {
        handleInput();
        if (screen_ == Screen::Playing && !gameOver_) {   // Esc may have left
            if (practice_) updateAI(dt);
            updateMovement(dt);
            updateBolts(dt);
            updateBlasts(dt);
            if (authority()) updateShrines(dt);
            for (auto& w : wizards_) {
                if (!w.used) continue;
                w.cd = std::max(0.0f, w.cd - dt);
                if (authority()) {
                    w.root = std::max(0.0f, w.root - dt);
                    w.slow = std::max(0.0f, w.slow - dt);
                    w.haste = std::max(0.0f, w.haste - dt);
                    w.empower = std::max(0.0f, w.empower - dt);
                }
            }
            if (authority()) updateDeaths();
        }
    } else if (keyPressed(vke::Key::F11)) {
        setFullscreen(!isFullscreen());
    }

    if (online_) netTick(dt);

    updateEffects(dt);
    syncVisuals(dt);
    sfx_.update(dt, camFocus_, camera_->transform().right(), kArenaHalf);

    for (auto& d : dmgNumbers_)
        if (d.active && (d.t += dt) > 1.0f) d.active = false;
    for (auto& k : killFeed_) k.second -= dt;
    while (!killFeed_.empty() && killFeed_.front().second <= 0.0f) killFeed_.pop_front();

    hintTimer_ = std::max(0.0f, hintTimer_ - dt);
    recruitFlash_ = std::max(0.0f, recruitFlash_ - dt);
    hitFlash_ = std::max(0.0f, hitFlash_ - dt * 2.0f);
    noticeTimer_ = std::max(0.0f, noticeTimer_ - dt);

    // post-process: time + damage pulse + end-of-match tint
    renderer().postProcessTime = time_;
    renderer().postProcessStrength = 1.0f;
    float end = gameOver_ ? (gameOver_ == (myTeam_ == 0 ? 2 : 1) ? 1.0f : -1.0f) : 0.0f;
    renderer().postProcessParams = {hitFlash_, end, float(currentMap_ == MapGraveyard), 0.0f};
}
