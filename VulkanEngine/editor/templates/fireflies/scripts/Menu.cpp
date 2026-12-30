#include <vke/Keys.hpp>
#include <vke/Network.hpp>
#include <vke/Script.hpp>

#include <cstdlib>

// Host, or type a PIN. Whoever joins ends up in the scene of the host.
class Menu : public vke::Script {
public:
    void onStart() override {
        ui("Host").focus();
        // To try the game with two windows: FIREFLIES=host and FIREFLIES=127.0.0.1
        static bool used = false;
        const char* start = std::getenv("FIREFLIES");
        if (!start || used) return;
        used = true;
        if (std::string(start) == "host") host();
        else network().join(start);
    }

    void onUpdate(float) override {
        const auto state = network().state();
        const bool busy = state == vke::NetState::Searching || state == vke::NetState::Connecting ||
                          state == vke::NetState::Connected;
        auto& hostButton = ui("Host");
        hostButton.enabled = !busy;
        if (!busy) {
            type();
            if (hostButton.clicked) host();
        }
        std::string digits = pin_;
        digits.resize(6, '_');
        for (size_t i = 5; i; --i) digits.insert(i, " ");
        ui("Pin").text = digits;
        ui("Status").text = busy ? "Looking for the pond..."
                          : state == vke::NetState::Failed ? "Not found: " + network().failReason()
                                                           : "or type the PIN of a friend";
    }

private:
    void host() {
        if (network().host()) loadScene("scenes/pond.scene");
    }

    void type() {
        for (int digit = 0; digit < 10; ++digit) {
            const bool down = keyDown(vke::Key::Num0 + digit);
            if (down && !down_[digit]) pin_ += char('0' + digit);
            down_[digit] = down;
        }
        const bool erase = keyDown(vke::Key::Backspace);
        if (erase && !erase_ && !pin_.empty()) pin_.pop_back();
        erase_ = erase;
        if (pin_.size() < 6) return;
        network().join(pin_);
        pin_.clear();
    }

    vke::UIComponent& ui(const std::string& name) { return *scene().findByName(name)->get<vke::UIComponent>(); }

    std::string pin_;
    bool down_[10] = {}, erase_ = false;
    VKE_SCRIPT(Menu)
};
