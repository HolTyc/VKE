// Coven — multiplayer on vke::Network (P2P, PIN host/join, message channels).
// See proto.hpp for the sync model. The host is the gameplay authority;
// each peer owns its coven's movement. 1v1 only: the first client to join
// becomes the opponent, later joiners are ignored.

#include "game.hpp"

#include <algorithm>

void CovenGame::setupNetwork() {
    network().onMessage = [this](uint8_t from, uint8_t channel, const std::string& data) {
        onNetMessage(from, channel, data);
    };

    // host: a peer connected, but the match starts only when its Pick arrives
    network().onPeerJoined = [this](uint8_t) {};

    // client: handshake done — send my coven pick; the host answers with Setup
    network().onConnected = [this] {
        proto::Pick p{proto::kVersion, {uint8_t(myPick_[0]), uint8_t(myPick_[1])}};
        network().send(proto::ChPick, proto::pack(p), true);
    };

    network().onPeerLeft = [this](uint8_t) {
        if (online_) leaveToMenu("Your opponent left the duel.");
    };

    network().onDisconnected = [this] {
        if (screen_ != Screen::Menu) leaveToMenu("Connection lost.");
    };
}

void CovenGame::hostGame() {
    practice_ = false;
    if (network().host()) {
        screen_ = Screen::HostWait;
    } else {
        notice_ = "Could not open a network port.";
        noticeTimer_ = 5.0f;
    }
}

void CovenGame::joinGame(const std::string& pin) {
    if (pin.empty()) { notice_ = "Enter the host's PIN first."; noticeTimer_ = 4.0f; return; }
    practice_ = false;
    network().join(pin);
    screen_ = Screen::JoinWait;
}

void CovenGame::leaveToMenu(const char* notice) {
    // flip the state BEFORE disconnect(): its onDisconnected callback checks
    // screen_ and must not re-enter this function
    online_ = false;
    practice_ = false;
    myTeam_ = 0;
    screen_ = Screen::Menu;
    if (notice) { notice_ = notice; noticeTimer_ = 5.0f; }
    network().disconnect();
    resetMatch(layout_);                             // tidy idle arena behind the menu
    gameOver_ = 0;
}

void CovenGame::sendSetup() {
    proto::Setup s{};
    s.version = proto::kVersion;
    s.matchId = layout_.matchId;
    s.map = layout_.map;
    for (int t = 0; t < 2; ++t)
        for (int k = 0; k < 2; ++k) s.startRoles[t][k] = layout_.startRoles[t][k];
    s.shrineCount = uint8_t(layout_.count);
    for (int i = 0; i < layout_.count; ++i) s.shrines[i] = layout_.shrines[i];
    network().send(proto::ChSetup, proto::pack(s), true);
}

void CovenGame::netTick(float dt) {
    // a failed join resolves here (join() is non-blocking)
    if (screen_ == Screen::JoinWait && network().state() == vke::NetState::Failed) {
        leaveToMenu(("Join failed: " + network().failReason()).c_str());
        return;
    }
    if (screen_ != Screen::Playing) return;

    posTimer_ += dt;
    if (posTimer_ >= 1.0f / kPosSendHz) {
        posTimer_ = 0.0f;
        proto::Pos p{};
        p.matchId = layout_.matchId;
        for (int i : roster_[myTeam_]) {
            if (!wizards_[i].alive || p.count >= proto::kMaxCoven) continue;
            p.e[p.count++] = {uint8_t(i), wizards_[i].pos.x, wizards_[i].pos.z,
                              uint8_t(wizards_[i].moving ? 1 : 0)};
        }
        network().send(proto::ChPos, proto::pack(p), false);
    }

    if (network().isHost()) {
        stateTimer_ += dt;
        if (stateTimer_ >= 1.0f / kStateSendHz) {
            stateTimer_ = 0.0f;
            proto::State st{};
            st.matchId = layout_.matchId;
            st.gameOver = uint8_t(gameOver_);
            st.wizardCount = proto::kMaxWizards;
            st.shrineCount = uint8_t(shrines_.size());
            for (int i = 0; i < proto::kMaxWizards; ++i) {
                const Wizard& w = wizards_[i];
                st.w[i] = {int8_t(w.team), uint8_t(w.alive && w.used ? 1 : 0),
                           uint16_t(std::max(0.0f, w.hp) * 10.0f),
                           uint8_t(std::min(25.5f, w.root) * 10.0f),
                           uint8_t(std::min(25.5f, w.slow) * 10.0f),
                           uint8_t(std::min(25.5f, w.haste) * 10.0f),
                           uint8_t(std::min(25.5f, w.empower) * 10.0f)};
            }
            for (int i = 0; i < int(shrines_.size()); ++i) {
                const Shrine& s = shrines_[i];
                st.s[i] = {uint8_t(std::min(1.0f, s.progress / kCaptureTime) * 100.0f),
                           int8_t(s.capturingTeam), int8_t(s.wizard)};
            }
            network().send(proto::ChState, proto::pack(st), false);
        }
    }
}

void CovenGame::onNetMessage(uint8_t from, uint8_t channel, const std::string& data) {
    (void)from;
    switch (channel) {
    case proto::ChSetup: {
        proto::Setup s;
        if (!proto::unpack(data, s)) return;
        if (s.version != proto::kVersion) { leaveToMenu("Version mismatch — update one side."); return; }
        applySetup(s);
        break;
    }
    case proto::ChPick: {                    // host only: opponent chose a coven
        proto::Pick p;
        if (!proto::unpack(data, p) || !network().isHost()) return;
        if (p.version != proto::kVersion) { leaveToMenu("Version mismatch — update one side."); return; }
        if (screen_ != Screen::HostWait) return;
        online_ = true; practice_ = false; myTeam_ = 0;
        Layout l = rollLayout();
        l.map = uint8_t(pickMap_);
        l.startRoles[0][0] = uint8_t(myPick_[0]);
        l.startRoles[0][1] = uint8_t(myPick_[1]);
        for (int k = 0; k < 2; ++k)          // sanity: only real, non-special roles
            l.startRoles[1][k] = p.roles[k] < RAldous ? p.roles[k] : uint8_t(k ? RBloom : REmber);
        resetMatch(l);
        sendSetup();
        screen_ = Screen::Playing;
        break;
    }
    case proto::ChCast: {
        proto::Cast c;
        if (!proto::unpack(data, c) || c.matchId != layout_.matchId) return;
        if (c.wizard >= proto::kMaxWizards) return;
        castSpell(c.wizard, {c.tx, 0.0f, c.tz}, true);
        break;
    }
    case proto::ChPos: {
        proto::Pos p;
        if (!proto::unpack(data, p) || p.matchId != layout_.matchId) return;
        for (int k = 0; k < p.count && k < proto::kMaxCoven; ++k) {
            const proto::PosEntry& e = p.e[k];
            if (e.wizard >= proto::kMaxWizards) continue;
            Wizard& w = wizards_[e.wizard];
            if (w.team != 1 - myTeam_) continue;     // only the opponent moves its coven
            w.netPos = {e.x, 0.0f, e.z};
            w.netMoving = e.moving != 0;
        }
        break;
    }
    case proto::ChState: {
        proto::State st;
        if (!proto::unpack(data, st) || st.matchId != layout_.matchId) return;
        if (!network().isHost()) applyState(st);
        break;
    }
    }
}

void CovenGame::applySetup(const proto::Setup& s) {
    Layout l;
    l.matchId = s.matchId;
    l.map = s.map < kMapCount ? s.map : uint8_t(MapForest);
    for (int t = 0; t < 2; ++t)
        for (int k = 0; k < 2; ++k)
            l.startRoles[t][k] = s.startRoles[t][k] < kRoleCount ? s.startRoles[t][k]
                                                                 : uint8_t(REmber);
    l.count = std::min<int>(s.shrineCount, proto::kMaxShrines);
    for (int i = 0; i < l.count; ++i) l.shrines[i] = s.shrines[i];
    online_ = true; practice_ = false; myTeam_ = 1;
    resetMatch(l);
    screen_ = Screen::Playing;
}

// Client: converge on the host's authoritative state and derive one-shot
// feedback (damage numbers, deaths, recruits) from what changed.
void CovenGame::applyState(const proto::State& st) {
    for (int i = 0; i < proto::kMaxWizards && i < int(st.wizardCount); ++i) {
        Wizard& w = wizards_[i];
        if (!w.used) continue;
        const proto::WizardState& ws = st.w[i];

        // recruit: a neutral gained a team — find which shrine it came from
        if (w.team < 0 && ws.team >= 0) {
            for (int j = 0; j < int(shrines_.size()); ++j)
                if (shrines_[j].wizard == i) { onRecruit(j, ws.team, true); break; }
            w.team = ws.team;                         // in case the shrine was missed
        }

        float hp = float(ws.hp10) / 10.0f;
        if (haveState_ && w.alive && ws.alive) {
            float delta = hp - float(lastState_.w[i].hp10) / 10.0f;
            if (delta <= -0.5f) {
                spawnDamageNumber(w.pos, -delta, false);
                if (w.team == myTeam_) hitFlash_ = 0.3f;
            }
            // heals already get numbers from the mirrored cast visuals on the
            // host; on the client this diff is the only source
            else if (delta >= 0.5f) spawnDamageNumber(w.pos, delta, true);
        }
        w.hp = hp;
        w.root    = float(ws.root10) / 10.0f;
        w.slow    = float(ws.slow10) / 10.0f;
        w.haste   = float(ws.haste10) / 10.0f;
        w.empower = float(ws.empower10) / 10.0f;

        if (w.alive && !ws.alive) { w.alive = false; onWizardDeath(w); }
    }

    for (int i = 0; i < int(shrines_.size()) && i < int(st.shrineCount); ++i) {
        shrines_[i].progress = float(st.s[i].progress100) / 100.0f * kCaptureTime;
        shrines_[i].capturingTeam = st.s[i].capturing;
    }

    if (gameOver_ == 0 && st.gameOver != 0) {   // edge-detect: this packet arrives at ~12 Hz
        bool won = st.gameOver == (myTeam_ == 0 ? 2 : 1);
        sfx_.playUi(won ? Sfx::Clip::Victory : Sfx::Clip::Defeat);
    }
    gameOver_ = st.gameOver;
    lastState_ = st;
    haveState_ = true;
}
