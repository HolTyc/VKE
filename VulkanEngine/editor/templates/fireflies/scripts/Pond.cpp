#include "Firefly.hpp"
#include "Players.hpp"

#include <vke/Network.hpp>
#include <vke/Script.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

// The rules. It is part of the scene, so it belongs to the host: he counts and
// everyone else receives the result.
class Pond : public vke::Script {
public:
    float length = 60;  // seconds of a round
    int fireflies = 6;
    float left = 0;
    bool started = false;
    int score0 = 0, score1 = 0, score2 = 0, score3 = 0;

    void onStart() override {
        left = length;
        const int me = network().peerId();
        if (me < kSeats) spawn("prefabs/Frog.prefab", kPlayers[me].seat);
    }

    void onUpdate(float dt) override {
        const bool online = network().inSession();
        if (online_ && !online) { // the host has left
            loadScene("scenes/main.scene");
            return;
        }
        online_ = online;
        if (mine()) play(dt);
        if (input().pressed("again") && left <= 0) request(entity(), "again");
        show();
    }

    // Runs only for the host.
    void onRequest(uint8_t player, const std::string& what) override {
        int catcher = 0;
        if (what == "again" && left <= 0) loadScene("scenes/pond.scene");
        else if (player == network().peerId() && std::sscanf(what.c_str(), "caught %d", &catcher) == 1 && left > 0)
            ++score(catcher);
    }

private:
    int& score(int player) {
        int* all[] = {&score0, &score1, &score2, &score3};
        return *all[player % kSeats];
    }

    void play(float dt) {
        if (!started && !network().peers().empty()) { // until then it is practice
            started = true;
            for (int i = 0; i < kSeats; ++i) score(i) = 0;
        }
        if (started) left = std::max(left - dt, 0.f);
        std::vector<vke::Entity*> flying;
        for (auto& e : scene().entities())
            if (e->name == "Firefly") flying.push_back(e.get());
        if (left <= 0)
            for (auto* e : flying) scene().destroyEntity(e->id());
        else if (int(flying.size()) < fireflies) {
            const glm::vec3 at{(vke::random() * 2 - 1) * 7.2f, (vke::random() * 2 - 1) * 3.3f, 0};
            if (auto* fly = spawn("prefabs/Firefly.prefab", at))
                if (auto* script = fly->script<Firefly>()) script->pond = entity();
        }
    }

    void show() {
        int total = 0, best = 0, winners = 0;
        const int me = network().peerId();
        for (int i = 0; i < kSeats; ++i) {
            bool here = i == me;
            for (int peer : network().peers()) here |= peer == i;
            const std::string number = std::to_string(i);
            ui("Chip " + number).visible = ui("Score " + number).visible = here;
            ui("Score " + number).text = std::string(i == me ? "YOU" : kPlayers[i].name) + "  " + std::to_string(score(i));
            total += score(i);
            if (score(i) > score(best)) best = i;
        }
        for (int i = 0; i < kSeats; ++i) winners += score(i) == score(best);
        if (total > shown_) audio().play("assets/catch.wav", .5f);
        shown_ = total;

        const int seconds = int(std::ceil(left));
        char clock[8];
        std::snprintf(clock, sizeof(clock), "%d:%02d", seconds / 60 % 10, seconds % 60);
        ui("Clock").text = clock;
        ui("Hint").text = started ? "" : network().isHost() ? "Friends join with PIN " + network().pin() : "Practice";
        scene().findByName("Result")->setActive(left <= 0); // the panel with everything on it
        const bool draw = winners > 1;
        ui("Winner").text = draw ? "A DRAW" : best == me ? "YOU WIN" : std::string(kPlayers[best].name) + " WINS";
        ui("Winner").color = draw ? glm::vec4(1) : kPlayers[best].color;
    }

    vke::UIComponent& ui(const std::string& name) { return *scene().findByName(name)->get<vke::UIComponent>(); }

    int shown_ = 0;
    bool online_ = false;
    VKE_SCRIPT(Pond, VKE_PROPERTY(length), VKE_PROPERTY(fireflies), VKE_SYNC(left), VKE_SYNC(started),
               VKE_SYNC(score0), VKE_SYNC(score1), VKE_SYNC(score2), VKE_SYNC(score3))
};
