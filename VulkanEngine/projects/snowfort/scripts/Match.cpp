// The rules of the match. The host decides, everybody else reads.
#include "Game.hpp"
#include <cstdio>

using namespace game;

class Match : public vke::Script {
public:
    int phase = Waiting, round = 0, slots = 0xffff, playing = 0, wins = 0, winner = -1, seconds = 0;
    bool cold = false;
    float countdown = 3, coldAfter = 90, drawAfter = 150, pause = 3.5f;

    void onStart() override {
        heroes.clear(), walls.clear(), puffs.clear(), newBalls.clear(), newWalls.clear();
        match = {};
        wasInSession_ = network().inSession();
        if (mine()) slots = session().get("slots", 0xffff);
        publish();
    }

    void onFixedUpdate(float dt) override {
        if (wasInSession_ && !network().inSession()) { // the host is gone, or the cable
            session().set("message", std::string("The game ended: the host is gone."));
            loadScene("scenes/main.scene");
            return;
        }
        if (mine()) referee(dt);
        publish();
        enterSquare();
    }

    void onRequest(uint8_t player, const std::string& what) override {
        if (what == "again" && phase == MatchOver && timer_ > 2) newMatch();
        float x, y;
        int tall;
        if (std::sscanf(what.c_str(), "wall %f %f %d", &x, &y, &tall) == 3) build(player, {x, y}, tall != 0);
    }

private:
    float timer_ = 0;
    bool wasInSession_ = false;
    unsigned hero_ = 0;
    std::deque<unsigned> order_; // walls, oldest first

    void publish() { match = {phase, round, slots, playing, wins, winner, seconds, cold}; }

    int seated() const {
        int n = 0;
        for (int s = 0; s < kSlots; ++s) n += nibble(slots, s) != kNobody;
        return n;
    }
    int everybody() const {
        int mask = 0;
        for (int s = 0; s < kSlots; ++s)
            if (nibble(slots, s) != kNobody) mask |= 1 << s;
        return mask;
    }
    void go(int next) { phase = next, timer_ = 0; }

    void startRound() {
        ++round;
        playing = everybody();
        cold = false;
        winner = -1;
        for (auto& [id, w] : walls) scene().destroyEntity(id);
        order_.clear();
        go(Countdown);
    }
    void newMatch() {
        wins = 0;
        if (seated() >= 2) startRound();
        else go(Waiting);
    }

    void referee(float dt) {
        timer_ += dt;
        const int before = slots;
        slots = seat(slots, present(network()));
        for (int s = 0; s < kSlots; ++s)
            if (nibble(slots, s) != nibble(before, s)) { // a new player starts with nothing
                wins = withNibble(wins, s, 0);
                playing &= ~(1 << s);
            }
        session().set("slots", slots);

        switch (phase) {
        case Waiting:
            playing = everybody(); // practice until a second player comes
            if (seated() >= 2 && timer_ > 2) newMatch();
            break;
        case Countdown:
            seconds = int(std::ceil(countdown - timer_));
            if (seated() < 2) go(Waiting); // no round to win when everybody else has left
            else if (timer_ >= countdown) go(Fight);
            break;
        case Fight: {
            seconds = int(timer_);
            cold = timer_ > coldAfter;
            int standing = 0, last = -1;
            for (int s = 0; s < kSlots; ++s) {
                if (!match.plays(s) || !(playing >> s & 1)) continue;
                const HeroInfo* h = heroOf(s);
                // Somebody whose character has not arrived yet gets five seconds.
                if (h ? h->round == round && h->frozen : timer_ > 5) continue;
                ++standing, last = s;
            }
            if (standing <= 1 || timer_ > drawAfter) {
                winner = standing == 1 ? last : -1;
                if (winner >= 0) wins = withNibble(wins, winner, nibble(wins, winner) + 1);
                go(winner >= 0 && nibble(wins, winner) >= kRoundsToWin ? MatchOver : RoundOver);
            }
            break;
        }
        case RoundOver:
            if (timer_ < pause) break;
            if (seated() >= 2) startRound();
            else go(Waiting);
            break;
        case MatchOver: break; // until somebody wants a rematch
        }
    }

    void build(int player, glm::vec2 at, bool tall) {
        const int slot = match.slotOf(player);
        if (!match.plays(slot) || (phase != Fight && phase != Waiting)) return;
        if (!roomFor(scene(), at, tall)) {
            unsigned id = 0;
            if (heroOf(slot, &id))
                if (auto* h = scene().find(id)) request(*h, "refund");
            return;
        }
        int own = 0;
        for (auto& [id, w] : walls) own += w.builder == slot;
        if (own >= kWallsEach)
            for (unsigned id : order_)
                if (auto w = walls.find(id); w != walls.end() && w->second.builder == slot) {
                    scene().destroyEntity(id);
                    break;
                }
        newWalls.push_back(slot);
        if (auto* w = spawn(tall ? "prefabs/WallTall.prefab" : "prefabs/WallFlat.prefab", {at.x, at.y, 0})) order_.push_back(w->id());
    }

    void enterSquare() { // every computer makes its own character
        const int slot = match.slotOf(network().peerId());
        if (!match.plays(slot) || scene().find(hero_)) return;
        if (auto* h = spawn("prefabs/Hero.prefab", {kSpawns[slot].x, kSpawns[slot].y, 0})) hero_ = h->id();
    }

    VKE_SCRIPT(Match, VKE_SYNC(phase), VKE_SYNC(round), VKE_SYNC(slots), VKE_SYNC(playing), VKE_SYNC(wins), VKE_SYNC(winner),
               VKE_SYNC(seconds), VKE_SYNC(cold), VKE_PROPERTY(countdown), VKE_PROPERTY(coldAfter), VKE_PROPERTY(drawAfter), VKE_PROPERTY(pause))
};
