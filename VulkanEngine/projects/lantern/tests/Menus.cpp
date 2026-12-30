#include <vke/Test.hpp>

namespace {
bool inGarden(vke::Test& t) { return t.scene().findByName("Garden") != nullptr; }
bool onTitle(vke::Test& t) { return t.scene().findByName("Lettering") && !t.scene().findByName("Time 1"); }
bool onEnd(vke::Test& t) { return t.scene().findByName("Time 1") != nullptr; }
}

VKE_TEST(TitleStartsWithKeyboard) {
    load();
    run(1.2f);
    shot("title");
    press("Enter");
    run(1.5f);
    expect(inGarden(*this), "Enter starts the first garden");
}

VKE_TEST(TitleStartsWithGamepad) {
    load();
    run(1.2f);
    press("PadA");
    run(1.5f);
    expect(inGarden(*this), "A starts the first garden");
}

VKE_TEST(EndScreenWithKeyboard) {
    load("scenes/end.scene");
    run(1.2f);
    press("Right");
    run(0.1f);
    shot("end-second-button");
    press("Enter");
    run(1.5f);
    expect(onTitle(*this), "right and Enter lead to the title");
    load("scenes/end.scene");
    run(1.2f);
    press("Enter");
    run(1.5f);
    expect(inGarden(*this), "Enter plays again");
}

VKE_TEST(EndScreenWithGamepad) {
    load("scenes/end.scene");
    run(1.2f);
    expect(onEnd(*this), "the end is open");
    press("PadRight");
    run(0.1f);
    press("PadA");
    run(1.5f);
    expect(onTitle(*this), "right and A lead to the title");
    load("scenes/end.scene");
    run(1.2f);
    press("PadA");
    run(1.5f);
    expect(inGarden(*this), "A plays again");
}

VKE_TEST(BackToTitleAndRestart) {
    load("scenes/garden1.scene");
    run(1);
    hold("Up", 1);
    run(1);
    release("Up");
    press("PadY");
    run(1.2f);
    expect(entity("Moth").worldPosition().y < -5.5f, "restart brings the moth back");
    press("M");
    run(1.5f);
    expect(onTitle(*this), "M leads to the title");
}
