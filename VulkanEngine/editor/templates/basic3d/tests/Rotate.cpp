#include <vke/Test.hpp>

VKE_TEST(RotatingCube) {
    load();
    const auto angle = entity("Spinning Cube").transform().rotation.y;
    run(1);
    expect(entity("Spinning Cube").transform().rotation.y > angle + 85, "Cube turns a quarter turn");
}
