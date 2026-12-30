// Everything on top of the square: panels, names, messages. Also publishes values for the playtests.
#include "Game.hpp"

using namespace game;

class Hud : public vke::Script {
public:
    void onStart() override {
        hint.clear(), hintTime = 0;
        known_ = match.slots, shownPhase_ = -1, shownSecond_ = -1;
        onUpdate(0);
    }

    void onUpdate(float dt) override {
        time_ += dt;
        me_ = match.slotOf(network().peerId());
        for (int s = 0; s < kSlots; ++s) panel(s), tag(s);
        news(dt);
        banner();
        bottom(dt);
        leaving(dt);
        sounds();
        publish();
    }

private:
    int me_ = -1, known_ = 0xffff, shownPhase_ = -1, shownSecond_ = -1;
    float time_ = 0, newsTime_ = 0, leave_ = 0;
    bool shownCold_ = false;

    vke::UIComponent* ui(const std::string& name) {
        auto* e = scene().findByName(name);
        return e ? e->get<vke::UIComponent>() : nullptr;
    }
    void show(const std::string& name, bool on) {
        if (auto* u = ui(name)) u->visible = on;
    }
    void text(const std::string& name, const std::string& t, bool on = true) {
        if (auto* u = ui(name)) u->text = t, u->visible = on && !t.empty();
    }
    void play(const char* sound, float volume = .8f) { audio().play(std::string("assets/sounds/") + sound + ".wav", volume, 1); }

    void panel(int s) {
        const std::string k = std::to_string(s);
        const bool taken = nibble(match.slots, s) != kNobody, in = match.plays(s);
        const HeroInfo* h = heroOf(s);
        const bool frozen = in && h && h->frozen && h->round == match.round;
        for (const char* part : {"Panel", "Edge", "Portrait", "Name"}) show(part + k, taken);
        if (auto* e = ui("Edge" + k)) e->color = frozen ? glm::vec4(.6f, .85f, 1, 1) : kColors[s];
        if (auto* p = ui("Portrait" + k)) p->color = frozen ? glm::vec4(.5f, .75f, 1, 1) : in ? glm::vec4(1) : glm::vec4(1, 1, 1, .4f);
        if (auto* n = ui("Name" + k)) n->text = s == me_ ? std::string(kNames[s]) + " (you)" : kNames[s], n->color = kColors[s];
        for (int i = 0; i < kLives; ++i) {
            const std::string j = k + std::to_string(i);
            if (auto* u = ui("Heart" + j)) {
                u->visible = taken && in && !frozen;
                u->color = h && i < kLives - h->hits ? glm::vec4(1, .42f, .42f, 1) : glm::vec4(.25f, .22f, .42f, 1);
            }
            if (auto* u = ui("Star" + j)) {
                u->visible = taken;
                u->color = i < nibble(match.wins, s) ? glm::vec4(1, .82f, .3f, 1) : glm::vec4(.25f, .22f, .42f, 1);
            }
        }
        text("State" + k, frozen ? "frozen" : in ? "" : "next round", taken);
        show("Ball" + k, taken && in && !frozen);
        text("Snow" + k, h ? "x " + std::to_string(h->snow) : "", taken && in && !frozen);
    }

    void tag(int s) { // names above the heads
        const HeroInfo* h = heroOf(s);
        auto* t = ui("Tag" + std::to_string(s));
        if (!t) return;
        auto* b = ui("TagBack" + std::to_string(s));
        t->visible = b->visible = h && match.plays(s) && s != me_;
        if (!h) return;
        t->text = kNames[s];
        t->color = kColors[s];
        t->offset = {h->pos.x * 48, -(h->pos.y + (h->frozen ? 2.5f : 2.32f)) * 48};
        b->offset = t->offset;
    }

    void news(float dt) {
        if (match.slots != known_) {
            for (int s = 0; s < kSlots; ++s) {
                const int a = nibble(known_, s), b = nibble(match.slots, s);
                if (a == b || known_ == 0xffff) continue;
                text("News", std::string(kNames[s]) + (b == kNobody ? " went home" : " is here"));
                newsTime_ = 3;
                play(b == kNobody ? "leave" : "join");
            }
            known_ = match.slots;
        }
        newsTime_ -= dt;
        show("News", newsTime_ > 0);
        show("NewsBack", newsTime_ > 0);
    }

    void banner() {
        std::string big, small, count;
        glm::vec4 color{1, 1, 1, 1};
        const std::string winner = match.winner >= 0 ? kNames[match.winner] : "";
        const bool watching = !match.plays(me_);
        switch (match.phase) {
        case Waiting:
            break;
        case Countdown:
            count = std::to_string(std::max(1, match.seconds));
            break;
        case RoundOver:
            big = winner.empty() ? "Nobody wins this round" : winner + " wins the round";
            small = "The next one starts in a moment";
            break;
        case MatchOver:
            big = winner + " wins the match!";
            small = "Enter / A: play again        Esc / View: leave";
            break;
        default: break;
        }
        if (match.winner >= 0 && match.phase >= RoundOver) color = kColors[match.winner];
        text("Big", big), text("Small", small), text("Count", count);
        if (auto* b = ui("Big")) b->color = color;
        show("Banner", !big.empty());
        std::string note = match.phase != Waiting ? "" : network().inSession() ? "Practice until a second player comes" : "Practice: run, scoop, build and throw";
        if (match.phase == Countdown) note = "Round " + std::to_string(shownRound()) + "    Three hits and you are frozen. Last one standing wins.";
        if (match.phase == Fight) {
            const HeroInfo* h = heroOf(me_);
            if (watching) note = me_ < 0 ? "The square is full, you are watching" : "You are watching. You play from the next round.";
            else if (h && h->frozen) note = "Frozen! You thaw in the next round.";
            else if (match.cold) note = "Bitter cold: the next hit freezes";
        }
        text("Note", note), show("NoteBack", !note.empty());
        if (match.phase == MatchOver && input().pressed("accept"))
            if (auto* m = scene().findByName("Match")) request(*m, "again");
    }
    int shownRound() const {
        int won = 1;
        for (int s = 0; s < kSlots; ++s) won += nibble(match.wins, s);
        return won;
    }

    void bottom(float dt) {
        const HeroInfo* h = heroOf(me_);
        const bool on = h && match.plays(me_) && !h->frozen;
        show("SnowBar", on);
        for (int i = 0; i < kMaxSnow; ++i)
            if (auto* u = ui("Pocket" + std::to_string(i))) {
                u->visible = on;
                u->color = h && i < h->snow ? glm::vec4(1) : glm::vec4(.32f, .28f, .52f, .8f);
            }
        hintTime -= dt;
        text("Hint", hintTime > 0 ? hint : "");
        show("HintBack", hintTime > 0);
        if (auto *t = ui("Hint"), *b = ui("HintBack"); t && b && h) {
            t->offset = {std::clamp(h->pos.x * 48, -490.f, 490.f), -(h->pos.y - .6f) * 48};
            b->offset = t->offset;
        }
        text("Pin", network().inSession() && network().isHost() ? "PIN " + network().pin() : "");
    }

    void leaving(float dt) { // twice, so that nobody leaves by accident
        leave_ -= dt;
        if (input().pressed("leave")) {
            if (leave_ > 0) {
                network().disconnect();
                loadScene("scenes/main.scene");
                return;
            }
            leave_ = 2.5f;
        }
        text("Leave", leave_ > 0 ? "Once more to leave the game" : ""), show("LeaveBack", leave_ > 0);
    }

    void sounds() {
        if (match.phase == Countdown && match.seconds != shownSecond_ && match.seconds > 0) play("tick"), shownSecond_ = match.seconds;
        if (match.phase != shownPhase_) {
            if (match.phase == Fight && shownPhase_ == Countdown) play("go");
            if (match.phase == RoundOver) play("round");
            if (match.phase == MatchOver) play("match", 1);
            shownPhase_ = match.phase, shownSecond_ = -1;
        }
        if (match.cold && !shownCold_) play("cold", 1);
        shownCold_ = match.cold;
    }

    void publish() {
        auto& s = session();
        s.set("phase", match.phase), s.set("round", match.round), s.set("winner", match.winner), s.set("me", me_);
        s.set("walls", int(walls.size())), s.set("watching", !match.plays(me_)), s.set("cold", match.cold);
        for (int i = 0; i < kSlots; ++i) {
            const std::string k = std::to_string(i);
            const HeroInfo* h = heroOf(i);
            s.set("taken" + k, int(nibble(match.slots, i) != kNobody)), s.set("wins" + k, nibble(match.wins, i));
            s.set("here" + k, int(h != nullptr));
            s.set("x" + k, h ? h->pos.x : 0.f), s.set("y" + k, h ? h->pos.y : 0.f);
            s.set("hits" + k, h ? h->hits : 0), s.set("snow" + k, h ? h->snow : 0);
        }
    }
    VKE_SCRIPT(Hud)
};
