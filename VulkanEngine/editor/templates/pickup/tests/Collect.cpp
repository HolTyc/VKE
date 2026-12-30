#include <vke/Test.hpp>
#include <cmath>

VKE_TEST(CollectEveryCoin) {
    load();
    // Head back from the ground coin to jump onto the leftmost platform.
    // Wait for the lift at the last gap, then ride it to the final coin.
    struct Goal { glm::vec2 coin; float takeOff; };
    for (const Goal& goal : {Goal{{-2,-2.4f}, 0}, {{-4.5f,-.5f}, -2.2f}, {{-.5f,1.1f}, -3.4f},
                             {{3.2f,-.5f}, 0}, {{5,-2.4f}, 0}, {{7,2.4f}, 5.1f}}) {
        auto remaining = [&] {
            for (const auto& e : scene().entities())
                if (e->name == "Coin" && glm::length(glm::vec2(e->worldPosition()) - goal.coin) < .1f)
                    return true;
            return false;
        };
        while (remaining() && time() < 30) {
            auto& avatar = entity("Player");
            const auto p = avatar.worldPosition();
            const auto lift = entity("Lift").worldPosition();
            const bool riding = goal.coin.x == 7 && p.y > lift.y;
            float target = goal.coin.x;
            if (avatar.get<vke::RigidBodyComponent>()->grounded && !riding && goal.coin.y >= p.y + .6f) {
                if (std::abs(p.x - goal.takeOff) > .15f) target = goal.takeOff;
                else if (goal.coin.x == 7 && lift.y > -1.5f) target = p.x;
                else press("jump");
            }
            hold("move_x", target > p.x + .1f ? 1 : target < p.x - .1f ? -1 : 0);
            run(1.f / 60);
        }
        expect(!remaining(), "Coin at x=" + std::to_string(goal.coin.x) +
               " was out of reach. Player height=" + std::to_string(entity("Player").worldPosition().y));
    }
    expect(!scene().findByName("Coin"), "Every coin was collected");
    shot("pickup-won");
}
