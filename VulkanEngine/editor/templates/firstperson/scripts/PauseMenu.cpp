#include <vke/Application.hpp>
#include <vke/Script.hpp>

// P, Escape or Start on a pad stops the game and shows the menu. That is an
// entity with everything on it below, and is switched off until then.
class PauseMenu : public vke::Script {
public:
    vke::EntityRef menu;

    bool realTime() const override { return true; } // goes on while the game stands still

    void onUpdate(float) override {
        if (input().pressed("pause") || clicked("Resume")) show(!paused());
        else if (clicked("Quit")) app().close();
    }

private:
    void show(bool on) {
        setPaused(on);
        setCursorCaptured(!on);
        if (auto* e = menu.get(scene())) e->setActive(on);
        if (on) button("Resume").focus();
    }
    vke::UIComponent& button(const char* name) { return *scene().findByName(name)->get<vke::UIComponent>(); }
    bool clicked(const char* name) { return button(name).clicked; }

    VKE_SCRIPT(PauseMenu, VKE_PROPERTY(menu))
};
