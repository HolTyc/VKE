#include <vke/Test.hpp>

VKE_TEST(FirstJump) {
    load();
    run(1);
    auto floor = entity("Player").worldPosition().y;
    press("jump");
    run(.25f);
    expect(entity("Player").worldPosition().y > floor + .3f, "Jump clears the floor");
}
