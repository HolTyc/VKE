#include <vke/Script.hpp>

#include <string>

class Score : public vke::Script {
public:
    void onStart() override { total = coinsLeft(); }

    void onUpdate(float) override {
        const int left = coinsLeft();
        drawText("Coins " + std::to_string(total - left) + " / " + std::to_string(total), {0.02f, 0.02f}, 30);
        if (left == 0) drawText("You found them all!", {0.5f, 0.3f}, 48, {1.0f, 0.85f, 0.35f, 1.0f});
    }

    VKE_SCRIPT(Score)

private:
    int coinsLeft() const {
        int count = 0;
        for (const auto& e : scene().entities()) count += e->name == "Coin";
        return count;
    }
    int total = 0;
};
