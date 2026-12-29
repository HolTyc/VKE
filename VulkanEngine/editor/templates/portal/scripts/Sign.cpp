#include <vke/Script.hpp>

// Shows text on screen while the player is inside this trigger.
class Sign : public vke::Script {
public:
    std::string text = "Hello";
    float size = 26;
    float height = 0.85f; // 0 = top of the screen, 1 = bottom

    void onTriggerEnter(vke::Entity& other) override { inside |= other.name == "Player"; }
    void onTriggerExit(vke::Entity& other) override { inside &= other.name != "Player"; }
    void onUpdate(float) override {
        if (inside) drawText(text, {0.5f, height}, size);
    }

    VKE_SCRIPT(Sign, VKE_PROPERTY(text), VKE_PROPERTY(size), VKE_PROPERTY(height))

private:
    bool inside = false;
};
