#include <vke/Test.hpp>

VKE_TEST(ReadyToPlay) {
    load();
    run(.1f);
    expect(scene().primaryCamera(), "The game has an active camera");
}
