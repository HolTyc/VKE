// Coven — menus and in-game HUD (ImGui, drawn over the toon scene).
// Fantasy skin: night-violet panels with gold trim and corner brackets,
// Cinzel Decorative for titles/names over Almendra body text (game.cpp
// loads the fonts; everything falls back to the stock font if they are
// missing). All gameplay behavior is identical to the plain HUD.

#include "game.hpp"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>

static const ImU32 kCatColors[3] = {
    IM_COL32(235, 105, 70, 255),   // attack
    IM_COL32(90, 205, 125, 255),   // support
    IM_COL32(155, 115, 235, 255),  // control
};

// ---- palette ---------------------------------------------------------------
static inline ImU32 night(int a = 235)  { return IM_COL32(17, 13, 28, a); }
static inline ImU32 gold(int a = 255)   { return IM_COL32(198, 162, 92, a); }
static inline ImU32 goldHi(int a = 255) { return IM_COL32(244, 214, 140, a); }
static inline ImU32 parch(int a = 255)  { return IM_COL32(233, 221, 191, a); }
static inline ImU32 faded(int a = 255)  { return IM_COL32(158, 148, 138, a); }
static inline ImU32 blood(int a = 255)  { return IM_COL32(196, 58, 44, a); }
static inline ImU32 arcane(int a = 255) { return IM_COL32(148, 108, 236, a); }

static ImFont* F(ImFont* f) { return f ? f : ImGui::GetFont(); }

static void textShadow(ImDrawList* dl, ImFont* font, float size, ImVec2 pos,
                       ImU32 col, const char* text, float off = 2.0f) {
    dl->AddText(font, size, {pos.x + off, pos.y + off}, IM_COL32(6, 4, 12, 190), text);
    dl->AddText(font, size, pos, col, text);
}

// A night-violet panel with a gold hairline and little corner brackets.
static void fantasyFrame(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 border,
                         int bgAlpha = 235, float rounding = 7.0f) {
    dl->AddRectFilled(a, b, night(bgAlpha), rounding);
    dl->AddRect({a.x + 2.5f, a.y + 2.5f}, {b.x - 2.5f, b.y - 2.5f}, border,
                std::max(rounding - 3.0f, 0.0f), 0, 1.0f);
    const float t = 7.0f; // corner bracket arm length
    const ImU32 c = border;
    dl->AddLine({a.x, a.y + t}, {a.x, a.y}, c, 2.0f);
    dl->AddLine({a.x, a.y}, {a.x + t, a.y}, c, 2.0f);
    dl->AddLine({b.x - t, a.y}, {b.x, a.y}, c, 2.0f);
    dl->AddLine({b.x, a.y}, {b.x, a.y + t}, c, 2.0f);
    dl->AddLine({a.x, b.y - t}, {a.x, b.y}, c, 2.0f);
    dl->AddLine({a.x, b.y}, {a.x + t, b.y}, c, 2.0f);
    dl->AddLine({b.x - t, b.y}, {b.x, b.y}, c, 2.0f);
    dl->AddLine({b.x, b.y - t}, {b.x, b.y}, c, 2.0f);
}

// A gold horizontal rule with a diamond at its middle and dots at the ends.
static void ornateRule(ImDrawList* dl, float cx, float y, float halfW, ImU32 col) {
    dl->AddLine({cx - halfW, y}, {cx - 8, y}, col, 1.5f);
    dl->AddLine({cx + 8, y}, {cx + halfW, y}, col, 1.5f);
    dl->AddQuadFilled({cx, y - 5}, {cx + 5, y}, {cx, y + 5}, {cx - 5, y}, col);
    dl->AddCircleFilled({cx - halfW, y}, 2.2f, col);
    dl->AddCircleFilled({cx + halfW, y}, 2.2f, col);
}

// A small gem: filled diamond + a light spark, used for categories/markers.
static void gem(ImDrawList* dl, ImVec2 p, float r, ImU32 col, bool hollow = false) {
    if (hollow) {
        dl->AddQuad({p.x, p.y - r}, {p.x + r, p.y}, {p.x, p.y + r}, {p.x - r, p.y},
                    col, 1.6f);
        return;
    }
    dl->AddQuadFilled({p.x, p.y - r}, {p.x + r, p.y}, {p.x, p.y + r}, {p.x - r, p.y}, col);
    dl->AddQuad({p.x, p.y - r}, {p.x + r, p.y}, {p.x, p.y + r}, {p.x - r, p.y},
                gold(170), 1.0f);
    dl->AddCircleFilled({p.x - r * 0.25f, p.y - r * 0.3f}, r * 0.22f,
                        IM_COL32(255, 255, 255, 150));
}

void CovenGame::onGui() {
    if (screen_ == Screen::Playing) drawGameHud();
    else drawMenus();
}

// -------------------------------------------------------------------- menus

void CovenGame::drawMenus() {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    float base = ImGui::GetFontSize();
    auto centered = [&](float y, ImFont* font, float size, ImU32 col, const char* text) {
        ImVec2 ts = F(font)->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
        textShadow(dl, F(font), size, {(screenW_ - ts.x) * 0.5f, y}, col, text, 3.0f);
    };

    // Title: arcane glow behind gold-parchment Cinzel capitals.
    {
        const char* title = "COVEN";
        const float size = 84.0f;
        ImVec2 ts = F(fontTitle_)->CalcTextSizeA(size, FLT_MAX, 0.0f, title);
        ImVec2 p{(screenW_ - ts.x) * 0.5f, screenH_ * 0.14f};
        for (float off : {3.0f, 2.0f})
            for (ImVec2 d : {ImVec2{off, 0}, ImVec2{-off, 0}, ImVec2{0, off}, ImVec2{0, -off}})
                dl->AddText(F(fontTitle_), size, {p.x + d.x, p.y + d.y}, arcane(38), title);
        textShadow(dl, F(fontTitle_), size, p, parch(), title, 4.0f);
        ornateRule(dl, screenW_ * 0.5f, p.y + size + 14, ts.x * 0.55f, gold(210));
        centered(p.y + size + 26, fontBody_, base * 1.15f, faded(220),
                 "a 1v1 wizard duel in the enchanted forest");
    }

    ImGui::SetNextWindowPos({screenW_ * 0.5f, screenH_ * 0.54f}, ImGuiCond_Always, {0.5f, 0.5f});
    ImGui::SetNextWindowBgAlpha(0.93f);
    ImGui::Begin("##menu", nullptr,
                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDecoration |
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    const float bw = 250.0f;
    switch (screen_) {
    case Screen::Menu:
        if (ImGui::Button("Practice vs AI", {bw, 42})) { sfx_.playUi(Sfx::Clip::UiConfirm); openPicker(Pending::Practice); }
        ImGui::Dummy({0, 6});
        if (ImGui::Button("Host an online duel", {bw, 42})) { sfx_.playUi(Sfx::Clip::UiConfirm); openPicker(Pending::Host); }
        ImGui::Dummy({0, 6});
        ImGui::SetNextItemWidth(bw - 82);
        ImGui::InputTextWithHint("##pin", "PIN or host:port", joinPin_, sizeof joinPin_);
        ImGui::SameLine();
        if (ImGui::Button("Join", {74, 0})) {
            if (joinPin_[0]) { sfx_.playUi(Sfx::Clip::UiConfirm); openPicker(Pending::Join); }
            else { notice_ = "Enter the host's PIN first."; noticeTimer_ = 4.0f; }
        }
        ImGui::Dummy({0, 4});
        ImGui::TextDisabled("F11 fullscreen");
        ImGui::Dummy({0, 8});
        ImGui::SetNextItemWidth(bw);
        {
            float volPct = sfx_.masterVolume() * 100.0f;
            if (ImGui::SliderFloat("##volume", &volPct, 0.0f, 100.0f, "Volume %.0f%%"))
                sfx_.setMasterVolume(volPct / 100.0f);
        }
        break;

    case Screen::Pick:
        drawPicker();
        break;

    case Screen::HostWait: {
        ImGui::Text("Share this PIN with your opponent:");
        ImGui::Dummy({0, 4});
        if (fontHeader_) ImGui::PushFont(fontHeader_);
        ImGui::SetWindowFontScale(1.7f);
        ImGui::TextColored({0.96f, 0.84f, 0.55f, 1.0f}, "  %s", network().pin().c_str());
        ImGui::SetWindowFontScale(1.0f);
        if (fontHeader_) ImGui::PopFont();
        ImGui::Dummy({0, 4});
        if (!network().peers().empty())
            ImGui::TextColored({0.72f, 0.58f, 0.95f, 1.0f}, "Opponent connected — waiting for their coven...");
        else {
            ImGui::TextDisabled("Same LAN: it just works. Internet: both sides");
            ImGui::TextDisabled("need $VKE_RENDEZVOUS pointed at a rendezvous server.");
        }
        ImGui::Dummy({0, 8});
        if (ImGui::Button("Cancel", {bw, 34}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            sfx_.playUi(Sfx::Clip::UiClick);
            leaveToMenu(nullptr);
        }
        break;
    }

    case Screen::JoinWait:
        ImGui::Text(network().state() == vke::NetState::Searching
                        ? "Searching for the host..." : "Connecting...");
        ImGui::Dummy({0, 8});
        if (ImGui::Button("Cancel", {bw, 34}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            sfx_.playUi(Sfx::Clip::UiClick);
            leaveToMenu(nullptr);
        }
        break;

    case Screen::Playing: break;
    }
    ImGui::End();

    if (noticeTimer_ > 0.0f && !notice_.empty())
        centered(screenH_ * 0.54f + 150, fontBody_, base * 1.1f, goldHi(230), notice_.c_str());
}

// the pre-fight coven picker (drawn inside the centered menu window)
void CovenGame::drawPicker() {
    if (fontHeader_) ImGui::PushFont(fontHeader_);
    ImGui::TextColored({0.93f, 0.84f, 0.62f, 1.0f}, "Choose your coven");
    if (fontHeader_) ImGui::PopFont();
    ImGui::TextDisabled("two wizards walk into the duel with you");
    ImGui::Dummy({0, 6});

    for (int r = 0; r < RAldous; ++r) {              // specials are shrine-only
        const RoleDef& def = kRoles[r];
        bool picked = r == myPick_[0] || r == myPick_[1];
        ImVec4 col{def.body.r, def.body.g, def.body.b, 1.0f};
        if (picked) {
            ImGui::PushStyleColor(ImGuiCol_Button, {col.x * 0.45f, col.y * 0.45f, col.z * 0.45f, 1.0f});
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, {col.x * 0.60f, col.y * 0.60f, col.z * 0.60f, 1.0f});
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, {col.x * 0.75f, col.y * 0.75f, col.z * 0.75f, 1.0f});
        }
        char label[96];
        std::snprintf(label, sizeof label, "%s%s\n%s", picked ? "> " : "", def.name, def.spell);
        if (ImGui::Button(label, {162, 54}) && !picked) {
            sfx_.playUi(Sfx::Clip::UiClick);
            myPick_[0] = myPick_[1];                 // clicking replaces the older pick
            myPick_[1] = r;
        }
        if (picked) ImGui::PopStyleColor(3);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\nHP %d   speed %.1f   cooldown %.1fs",
                                                      def.desc, int(def.maxHp),
                                                      double(def.speed), double(def.cooldown));
        if (r % 3 != 2) ImGui::SameLine();
    }

    ImGui::Dummy({0, 4});
    ImGui::TextDisabled("* Aldous & Kamnous are shrine-only — recruit them mid-match.");
    ImGui::Dummy({0, 6});

    if (pending_ != Pending::Join) {                 // the host picks the battleground
        ImGui::Text("Battleground:");
        ImGui::SameLine();
        ImGui::RadioButton(kMapNames[MapForest], &pickMap_, MapForest);
        ImGui::SameLine();
        ImGui::RadioButton(kMapNames[MapGraveyard], &pickMap_, MapGraveyard);
    } else {
        ImGui::TextDisabled("Battleground: the host chooses the map.");
    }
    ImGui::Dummy({0, 8});

    if (ImGui::Button("Back", {112, 38}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        sfx_.playUi(Sfx::Clip::UiClick);
        screen_ = Screen::Menu;
    }
    ImGui::SameLine();
    const char* go = pending_ == Pending::Practice ? "Fight!"
                   : pending_ == Pending::Host     ? "Host duel" : "Connect";
    if (ImGui::Button(go, {370 - 112, 38})) { sfx_.playUi(Sfx::Clip::UiConfirm); confirmPick(); }
}

// ------------------------------------------------------------------ in-game

void CovenGame::drawGameHud() {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    float base = ImGui::GetFontSize();
    double mxd, myd; window().cursorPos(mxd, myd);
    vec2 mouse{float(mxd), float(myd)};

    // ---- health bars + identity badges over every wizard
    // hotkeyOf[slot] = that wizard's 1-5 cast key if it's in my roster, else -1
    // (mirrors the spell-bar's own numbering, cardRect()/keyPressed(Key::Num1+n)).
    int hotkeyOf[proto::kMaxWizards];
    std::fill(std::begin(hotkeyOf), std::end(hotkeyOf), -1);
    for (int n = 0; n < int(roster_[myTeam_].size()); ++n) hotkeyOf[roster_[myTeam_][n]] = n;

    for (int wi = 0; wi < int(wizards_.size()); ++wi) {
        Wizard& w = wizards_[wi];
        if (!w.used || !w.alive) continue;
        vec2 s;
        if (!worldToScreen(w.pos + vec3(0, 2.4f, 0), s)) continue;
        const RoleDef& def = kRoles[w.role];
        float frac = std::max(0.0f, w.hp / def.maxHp);
        ImVec2 lo{s.x - 24, s.y - 3}, hi{s.x + 24, s.y + 3};
        ImU32 border = w.team < 0        ? faded(255)
                     : w.team == myTeam_ ? gold(255)
                                         : blood(255);
        dl->AddRectFilled({lo.x - 1.5f, lo.y - 1.5f}, {hi.x + 1.5f, hi.y + 1.5f},
                          night(210), 2.0f);
        dl->AddRectFilled(lo, {lo.x + 48.0f * frac, hi.y},
                          ImColor(1.0f - frac * 0.7f, 0.2f + frac * 0.7f, 0.25f, 1.0f), 1.5f);
        dl->AddRect({lo.x - 1.5f, lo.y - 1.5f}, {hi.x + 1.5f, hi.y + 1.5f}, border, 2.0f);

        // identity badge, docked to the bar's left: category-colored coin
        // (same red/green/purple attack/support/control read as the spell-bar
        // gems) holding either your hotkey digit or the role's initial —
        // wizards are otherwise hard to tell apart at a glance mid-fight.
        {
            ImVec2 bp{lo.x - 15.0f, s.y};
            char tag[2] = {(w.team == myTeam_ && hotkeyOf[wi] >= 0) ? char('1' + hotkeyOf[wi])
                                                                     : def.name[0], 0};
            dl->AddCircleFilled({bp.x + 1.5f, bp.y + 1.5f}, 10.0f, IM_COL32(6, 4, 12, 140));
            dl->AddCircleFilled(bp, 10.0f, kCatColors[def.cat]);
            dl->AddCircle(bp, 10.0f, gold(200), 0, 1.3f);
            ImVec2 ts = F(fontHeader_)->CalcTextSizeA(14.0f, FLT_MAX, 0.0f, tag);
            dl->AddText(F(fontHeader_), 14.0f, {bp.x - ts.x * 0.5f, bp.y - ts.y * 0.5f},
                       IM_COL32(20, 14, 10, 255), tag);
        }

        if (w.team < 0) {
            char label[48];
            std::snprintf(label, sizeof label, "%s%s — %s", isSpecial(w.role) ? "* " : "",
                          kRoles[w.role].name, kRoles[w.role].spell);
            ImU32 col = isSpecial(w.role) ? goldHi() : parch(225);
            ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(base, FLT_MAX, 0.0f, label);
            textShadow(dl, ImGui::GetFont(), base, {s.x - ts.x * 0.5f, s.y - 22}, col, label);
        }
    }

    // ---- shrine capture bars
    for (auto& s : shrines_) {
        if (!s.used || s.wizard < 0 || s.progress <= 0.01f) continue;
        vec2 p;
        if (!worldToScreen(kShrineSpots[s.spot] + vec3(0, 2.8f, 0), p)) continue;
        float frac = s.progress / kCaptureTime;
        ImU32 fill = s.capturingTeam == myTeam_ ? goldHi(235)
                   : s.capturingTeam >= 0       ? blood(235)
                                                : faded(235);
        fantasyFrame(dl, {p.x - 33, p.y - 7}, {p.x + 33, p.y + 7}, gold(160), 225, 3.0f);
        dl->AddRectFilled({p.x - 29, p.y - 3}, {p.x - 29 + 58 * frac, p.y + 3}, fill, 2.0f);
        textShadow(dl, F(fontHeader_), 15.0f, {p.x - 36, p.y - 27}, goldHi(),
                   "Recruiting...");
    }

    // ---- floating damage / heal numbers
    for (auto& d : dmgNumbers_) {
        if (!d.active) continue;
        vec2 p;
        if (!worldToScreen(d.pos + vec3(0, 2.0f + d.t * 1.4f, 0), p)) continue;
        float a = 1.0f - d.t;
        ImU32 col = d.good ? ImColor(0.55f, 0.95f, 0.50f, a) : ImColor(1.0f, 0.42f, 0.30f, a);
        float size = base * (d.good ? 1.1f : 1.25f);
        ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, d.text);
        dl->AddText(ImGui::GetFont(), size, {p.x - ts.x * 0.5f + 1, p.y + 1},
                    ImColor(0.0f, 0.0f, 0.0f, a * 0.8f), d.text);
        dl->AddText(ImGui::GetFont(), size, {p.x - ts.x * 0.5f, p.y}, col, d.text);
    }

    // ---- spell bar: one ornate card per coven member
    int hoverCard = -1;
    for (int n = 0; n < int(roster_[myTeam_].size()); ++n) {
        Wizard& w = wizards_[roster_[myTeam_][n]];
        const RoleDef& def = kRoles[w.role];
        vec2 lo, hi; cardRect(n, lo, hi);
        ImVec2 a{lo.x, lo.y}, b{hi.x, hi.y};
        bool hover = mouse.x >= lo.x && mouse.x <= hi.x && mouse.y >= lo.y && mouse.y <= hi.y;
        if (hover) hoverCard = n;

        if (w.selected && w.alive)   // selection glow rings
            for (int g = 0; g < 3; ++g)
                dl->AddRect({a.x - 2.0f - g, a.y - 2.0f - g}, {b.x + 2.0f + g, b.y + 2.0f + g},
                            goldHi(90 - g * 26), 8.0f, 0, 1.5f);

        ImU32 border = !w.alive   ? IM_COL32(80, 74, 70, 255)
                     : w.selected ? goldHi()
                                  : gold(hover ? 235 : 165);
        fantasyFrame(dl, a, b, border, hover ? 245 : 232);

        // category gem, top-right
        gem(dl, {b.x - 13, a.y + 13}, 6.5f, w.alive ? kCatColors[def.cat] : faded(160));

        // hotkey numeral (Cinzel)
        char num[4]; std::snprintf(num, sizeof num, "%d", n + 1);
        textShadow(dl, F(fontHeader_), 24.0f, {a.x + 7, a.y + 5},
                   w.alive ? parch() : faded(200), num);

        // name + spell
        textShadow(dl, F(fontHeader_), 14.0f, {a.x + 7, b.y - 39},
                   !w.alive ? faded(200) : isSpecial(w.role) ? goldHi() : parch(), def.name);
        dl->AddText(ImGui::GetFont(), 13.0f, {a.x + 7, b.y - 23}, faded(230), def.spell);

        // cooldown veil + big countdown
        if (w.alive && w.cd > 0.0f) {
            float frac = w.cd / def.cooldown;
            dl->AddRectFilled({a.x + 2, a.y + 2 + (b.y - a.y - 4) * (1.0f - frac)},
                              {b.x - 2, b.y - 2}, IM_COL32(10, 8, 20, 185), 5.0f);
            char cdTxt[8]; std::snprintf(cdTxt, sizeof cdTxt, "%.1f", w.cd);
            ImVec2 ts = F(fontHeader_)->CalcTextSizeA(20.0f, FLT_MAX, 0.0f, cdTxt);
            textShadow(dl, F(fontHeader_), 20.0f,
                       {(a.x + b.x - ts.x) * 0.5f, (a.y + b.y) * 0.5f - 12}, goldHi(), cdTxt);
        }
        if (!w.alive) {
            dl->AddRectFilled({a.x + 2, a.y + 2}, {b.x - 2, b.y - 2}, night(150), 5.0f);
            ImVec2 ts = F(fontHeader_)->CalcTextSizeA(30.0f, FLT_MAX, 0.0f, "X");
            textShadow(dl, F(fontHeader_), 30.0f,
                       {(a.x + b.x - ts.x) * 0.5f, (a.y + b.y) * 0.5f - 18}, blood(), "X");
        }

        // hp strip
        float frac = std::max(0.0f, w.hp / def.maxHp);
        dl->AddRectFilled({a.x + 4, b.y - 8}, {b.x - 4, b.y - 4}, night(255), 2.0f);
        dl->AddRectFilled({a.x + 4, b.y - 8}, {a.x + 4 + (b.x - a.x - 8) * frac, b.y - 4},
                          ImColor(1.0f - frac * 0.7f, 0.2f + frac * 0.7f, 0.25f, 1.0f), 2.0f);
        dl->AddRect({a.x + 4, b.y - 8}, {b.x - 4, b.y - 4}, gold(120), 2.0f);
    }

    // ---- tooltip for the hovered card
    if (hoverCard >= 0) {
        Wizard& w = wizards_[roster_[myTeam_][hoverCard]];
        const RoleDef& def = kRoles[w.role];
        vec2 lo, hi; cardRect(hoverCard, lo, hi);
        char line2[96];
        std::snprintf(line2, sizeof line2, "HP %d   speed %.1f   cooldown %.1fs",
                      int(def.maxHp), double(def.speed), double(def.cooldown));
        ImVec2 t1 = ImGui::GetFont()->CalcTextSizeA(base, FLT_MAX, 0.0f, def.desc);
        ImVec2 t2 = ImGui::GetFont()->CalcTextSizeA(base, FLT_MAX, 0.0f, line2);
        float tw = std::max(t1.x, t2.x) + 22;
        ImVec2 ta{(lo.x + hi.x - tw) * 0.5f, lo.y - 66};
        if (ta.x < 8) ta.x = 8;
        if (ta.x + tw > screenW_ - 8) ta.x = screenW_ - 8 - tw;
        fantasyFrame(dl, ta, {ta.x + tw, ta.y + 54}, kCatColors[def.cat], 242, 6.0f);
        dl->AddText({ta.x + 11, ta.y + 9}, parch(), def.desc);
        dl->AddText({ta.x + 11, ta.y + 29}, faded(235), line2);
    }

    // ---- enemy coven gems (top center)
    {
        const auto& foes = roster_[1 - myTeam_];
        float cx = screenW_ * 0.5f - float(foes.size() - 1) * 14.0f;
        dl->AddText({cx - 92, 15}, faded(210), "the rival coven:");
        for (size_t k = 0; k < foes.size(); ++k) {
            const Wizard& w = wizards_[foes[k]];
            const vec4& c = kRoles[w.role].body;
            ImVec2 p{cx + float(k) * 28.0f, 23.0f};
            if (w.alive) gem(dl, p, 8.0f, ImColor(c.r, c.g, c.b, 1.0f));
            else         gem(dl, p, 8.0f, faded(190), /*hollow=*/true);
        }
    }

    // ---- status line & kill feed (top right)
    {
        char status[96];
        if (online_) {
            float rtt = 0.0f;
            auto peers = network().peers();
            if (!peers.empty()) rtt = network().rttMs(peers[0]);
            if (network().isHost())
                std::snprintf(status, sizeof status, "online · PIN %s · %.0f ms", network().pin().c_str(), double(rtt));
            else
                std::snprintf(status, sizeof status, "online · %.0f ms", double(rtt));
        } else {
            std::snprintf(status, sizeof status, "practice");
        }
        ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(base, FLT_MAX, 0.0f, status);
        dl->AddText({screenW_ - ts.x - 14, 14}, faded(215), status);

        float y = 36;
        for (auto& k : killFeed_) {
            float a = std::min(1.0f, k.second);
            ImVec2 fs = ImGui::GetFont()->CalcTextSizeA(base, FLT_MAX, 0.0f, k.first.c_str());
            dl->AddText({screenW_ - fs.x - 14, y}, ImColor(0.91f, 0.87f, 0.75f, a * 0.9f), k.first.c_str());
            y += 18;
        }
    }

    // ---- drag-select box
    if (dragging_) {
        ImVec2 a{std::min(dragStart_.x, mouse.x), std::min(dragStart_.y, mouse.y)};
        ImVec2 b{std::max(dragStart_.x, mouse.x), std::max(dragStart_.y, mouse.y)};
        dl->AddRectFilled(a, b, IM_COL32(244, 214, 140, 26));
        dl->AddRect(a, b, goldHi(180));
    }

    // ---- banners
    auto centered = [&](float y, ImFont* font, float size, ImU32 col, const char* text) {
        ImVec2 ts = F(font)->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
        textShadow(dl, F(font), size, {(screenW_ - ts.x) * 0.5f, y}, col, text);
    };
    if (hintTimer_ > 0.0f && !gameOver_) {
        centered(46, fontBody_, base * 1.35f, parch(235),
                 "Recruit neutral wizards at the glowing shrines — destroy the enemy coven!");
        centered(74, fontBody_, base, faded(210),
                 "LMB select (drag = box)   RMB move   1-5 cast at cursor   A select all   Esc menu");
    }
    if (recruitFlash_ > 0.0f)
        centered(100, fontHeader_, 22.0f, goldHi(235),
                 "A wizard joins your coven!");

    if (gameOver_) {
        bool won = gameOver_ == (myTeam_ == 0 ? 2 : 1);
        dl->AddRectFilled({0, 0}, {screenW_, screenH_}, IM_COL32(8, 5, 16, 165));
        const char* head = won ? "VICTORY" : "DEFEAT";
        const float size = 76.0f;
        ImVec2 ts = F(fontTitle_)->CalcTextSizeA(size, FLT_MAX, 0.0f, head);
        ImVec2 p{(screenW_ - ts.x) * 0.5f, screenH_ * 0.36f};
        for (float off : {3.0f, 2.0f})
            for (ImVec2 d : {ImVec2{off, 0}, ImVec2{-off, 0}, ImVec2{0, off}, ImVec2{0, -off}})
                dl->AddText(F(fontTitle_), size, {p.x + d.x, p.y + d.y},
                            won ? gold(45) : blood(45), head);
        textShadow(dl, F(fontTitle_), size, p, won ? goldHi() : blood(), head, 4.0f);
        ornateRule(dl, screenW_ * 0.5f, p.y + size + 12, ts.x * 0.55f,
                   won ? gold(220) : blood(200));
        centered(p.y + size + 24, fontBody_, base * 1.2f, parch(230),
                 authority() ? "Press R for a rematch — Esc for the menu"
                             : "Waiting for the host to rematch (R) — Esc for the menu");
    }
}
