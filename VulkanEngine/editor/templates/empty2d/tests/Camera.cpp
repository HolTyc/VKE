#include <vke/Test.hpp>

VKE_TEST(ReadyToPlay) {
    load();
    run(.1f);
    expect(scene().is2D, "The project is 2D");
    expect(scene().primaryCamera(), "The game has an active camera");
}
