#include <vke/Test.hpp>

VKE_TEST(MoveAndSpin) {
    load();
    const float start = entity("Player").worldPosition().x;
    const float angle = entity("Spinner").transform().rotation.z;
    hold("move_x");
    run(.5f);
    release("move_x");
    expect(entity("Player").worldPosition().x > start + 1, "The player moves right");
    expect(entity("Spinner").transform().rotation.z > angle, "The spinner turns");
}
