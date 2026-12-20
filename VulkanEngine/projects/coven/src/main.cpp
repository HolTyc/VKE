// Coven — entry point. The game lives in game.cpp / net.cpp / hud.cpp.

#include "game.hpp"

int main() {
    vke::AppConfig cfg;
    cfg.title  = "Coven — wizard duel";
    cfg.width  = 1600;
    cfg.height = 900;
    cfg.mode   = vke::RenderMode::Continuous;   // required for smooth play + networking
    cfg.editor = false;
    cfg.gui    = true;                          // ImGui HUD without editor panels
    CovenGame app(cfg);
    app.run();
    return 0;
}
