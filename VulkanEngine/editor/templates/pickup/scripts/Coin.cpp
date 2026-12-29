#include <vke/Script.hpp>

#include <cmath>

class Coin : public vke::Script {
public:
    void onStart() override { width = transform().scale.x; }

    void onUpdate(float dt) override {
        time += dt;
        transform().scale.x = width * std::cos(time * 3);
    }

    void onTriggerEnter(vke::Entity& other) override {
        if (other.name != "Player") return;
        audio().play("assets/coin.wav", 0.6f);
        scene().destroyEntity(entity().id());
    }

    VKE_SCRIPT(Coin)

private:
    float width = 1, time = 0;
};
