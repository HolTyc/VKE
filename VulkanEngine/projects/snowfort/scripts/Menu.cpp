// Title screen: host, join with a PIN, and the lobby.
#include "Game.hpp"
#include <vke/Application.hpp>

using namespace game;

// Who has which color. Belongs to the host.
class Lobby : public vke::Script {
public:
    int slots = 0xffff;
    void onStart() override { session().set("slots", 0xffff); }
    void onFixedUpdate(float) override {
        if (mine()) slots = network().inSession() ? seat(slots, present(network())) : 0xffff;
        session().set("slots", slots);
    }
    void onRequest(uint8_t player, const std::string& what) override {
        if (what == "start" && player == network().peerId() && seated() >= 2) loadScene("scenes/square.scene");
    }
    int seated() const {
        int n = 0;
        for (int s = 0; s < kSlots; ++s) n += nibble(slots, s) != kNobody;
        return n;
    }
    VKE_SCRIPT(Lobby, VKE_SYNC(slots))
};

class Menu : public vke::Script {
public:
    void onStart() override {
        message_ = session().get("message", std::string());
        session().set("message", std::string());
        go(network().inSession() ? Room : Home);
        draw();
    }

    void onUpdate(float dt) override {
        time_ += dt;
        switch (page_) {
        case Home: home(); break;
        case Enter: enter(dt); break;
        case Search: search(); break;
        case Room: room(); break;
        }
        draw();
    }

private:
    enum Page { Home, Enter, Search, Room };
    int page_ = Home, cursor_ = 0, digits_[6] = {-1, -1, -1, -1, -1, -1}, seen_ = 0;
    float time_ = 0, held_ = 0;
    std::string message_, pin_;

    vke::UIComponent* ui(const char* name) {
        auto* e = scene().findByName(name);
        return e ? e->get<vke::UIComponent>() : nullptr;
    }
    bool clicked(const char* name) {
        auto* b = ui(name);
        if (!b || !b->visible || !b->enabled || !b->clicked || time_ < .15f) return false;
        play("click");
        return true;
    }
    void play(const char* sound) { audio().play(std::string("assets/sounds/") + sound + ".wav", .8f, 1); }
    void go(int page) { page_ = page, time_ = 0, seen_ = 0; }

    void home() {
        if (clicked("HostButton")) {
            message_.clear();
            if (network().host()) go(Room);
            else message_ = "Could not host: " + network().failReason();
        } else if (clicked("JoinButton")) {
            message_.clear();
            go(Enter);
        } else if (clicked("QuitButton")) app().close();
    }

    void enter(float dt) {
        if (time_ < .15f) return;
        if (input().pressed("back")) {
            int last = 5;
            while (last >= 0 && digits_[last] < 0) --last;
            play("click");
            if (last < 0 || input().pressed("cancel")) {
                std::fill(digits_, digits_ + 6, -1);
                cursor_ = 0, message_.clear();
                return go(Home);
            }
            digits_[last] = -1, cursor_ = last;
        }
        bool typed = false;
        for (int d = 0; d < 10; ++d)
            if (input().pressed("digit_" + std::to_string(d))) {
                digits_[cursor_] = d;
                cursor_ = std::min(5, cursor_ + 1);
                typed = true;
                play("click");
            }
        // Without number keys: up and down change a digit, left and right move on.
        const float x = input().axis("move_x"), y = input().axis("move_y");
        held_ = std::abs(x) > .5f || std::abs(y) > .5f ? held_ + dt : 0;
        if (held_ > 0 && (held_ == dt || held_ > .45f)) {
            if (held_ > .45f) held_ -= .12f;
            if (std::abs(x) > std::abs(y)) cursor_ = std::clamp(cursor_ + (x > 0 ? 1 : -1), 0, 5);
            else digits_[cursor_] = digits_[cursor_] < 0 ? (y > 0 ? 1 : 9) : (digits_[cursor_] + (y > 0 ? 1 : 9)) % 10;
            play("click");
        }
        const bool full = std::all_of(digits_, digits_ + 6, [](int d) { return d >= 0; });
        if (full && (typed || input().pressed("accept"))) {
            pin_.clear();
            for (int d : digits_) pin_ += char('0' + d);
            message_.clear();
            network().join(pin_);
            go(Search);
        }
    }

    void search() {
        const bool failed = network().state() == vke::NetState::Failed;
        if (network().inSession()) {
            play("join");
            go(Room);
        } else if (failed || time_ > 8 || (time_ > .2f && input().pressed("back"))) {
            message_ = failed && !network().failReason().empty() ? "Could not join: " + network().failReason()
                       : time_ > 8                               ? "No game answered with this PIN"
                                                                 : "";
            network().disconnect();
            std::fill(digits_, digits_ + 6, -1);
            cursor_ = 0;
            go(Enter);
        }
    }

    void room() {
        if (!network().inSession()) {
            message_ = "The game ended: the host is gone.";
            return go(Home);
        }
        const int slots = session().get("slots", 0xffff);
        int n = 0;
        for (int s = 0; s < kSlots; ++s) n += nibble(slots, s) != kNobody;
        if (seen_ && n > seen_) play("join");
        if (seen_ && n < seen_) play("leave");
        seen_ = n;
        if (clicked("StartButton")) {
            if (n < 2) play("empty");
            else if (auto* l = scene().findByName("Lobby")) request(*l, "start");
        }
        if (clicked("LeaveButton") || (time_ > .2f && input().pressed("back"))) {
            network().disconnect();
            message_.clear();
            go(Home);
        }
    }

    void draw() {
        const int slots = session().get("slots", 0xffff), me = network().peerId();
        const bool host = network().isHost();
        int n = 0;
        for (int s = 0; s < kSlots; ++s) n += nibble(slots, s) != kNobody;
        auto show = [&](const std::string& name, bool on) {
            if (auto* u = ui(name.c_str())) u->visible = on;
        };
        auto text = [&](const std::string& name, const std::string& t) {
            if (auto* u = ui(name.c_str())) u->text = t;
        };
        show("HostButton", page_ == Home), show("JoinButton", page_ == Home), show("QuitButton", page_ == Home);
        show("Message", !message_.empty() && page_ != Search), show("MessageBack", !message_.empty() && page_ != Search);
        text("Message", message_);
        show("Card", page_ != Home);
        show("CardTitle", page_ != Home);
        text("CardTitle", page_ == Enter ? "Enter the PIN of the host" : page_ == Search ? "Looking for the game..." : host ? "Tell your friends this PIN" : "You are in!");
        show("Pin", page_ == Room), text("Pin", host ? spaced(network().pin()) : spaced(pin_));
        show("CardHint", page_ != Home);
        text("CardHint", page_ == Enter    ? "Number keys, or arrows / stick and Enter / A.    Esc / B: back"
                         : page_ == Search ? "Both computers must be in the same network.    Esc / B: cancel"
                         : host            ? (n < 2 ? "Waiting for at least one more player..." : "Everybody here? Then start!")
                                           : "Waiting for the host to start...    Esc / B: leave");
        for (int i = 0; i < 6; ++i) {
            const std::string k = std::to_string(i);
            const bool on = page_ == Enter || page_ == Search;
            show("Box" + k, on), show("Digit" + k, on);
            const bool here = page_ == Enter && i == cursor_;
            if (auto* b = ui(("Box" + k).c_str())) b->color = here ? glm::vec4(1, .86f, .55f, 1) : glm::vec4(.85f, .87f, .97f, 1);
            text("Digit" + k, digits_[i] >= 0 ? std::to_string(digits_[i]) : here && std::fmod(time_, 1.f) < .5f ? "_" : "");
        }
        for (int s = 0; s < kSlots; ++s) {
            const std::string k = std::to_string(s);
            const int who = nibble(slots, s);
            const bool on = page_ == Room, taken = who != kNobody;
            show("Seat" + k, on), show("Face" + k, on), show("SeatName" + k, on), show("SeatNote" + k, on);
            if (auto* f = ui(("Face" + k).c_str())) f->color = taken ? glm::vec4(1) : glm::vec4(.12f, .1f, .25f, .45f);
            if (auto* t = ui(("SeatName" + k).c_str())) t->text = taken ? kNames[s] : "free", t->color = taken ? kColors[s] : glm::vec4(.6f, .58f, .75f, 1);
            text("SeatNote" + k, !taken ? "" : who == me ? "you" : who == 0 ? "host" : "");
        }
        show("StartButton", page_ == Room && host), show("LeaveButton", page_ == Room && host);
        if (auto* b = ui("StartButton")) { // never disabled: the focus would move to "Leave" and stay there
            b->background = n >= 2 ? glm::vec4(.85f, .42f, .2f, 1) : glm::vec4(.3f, .28f, .42f, 1);
        }
        session().set("page", page_);
        session().set("cursor", cursor_);
        session().set("notice", message_);
    }
    static std::string spaced(const std::string& pin) { return pin.size() == 6 ? pin.substr(0, 3) + " " + pin.substr(3) : pin; }

    VKE_SCRIPT(Menu)
};
