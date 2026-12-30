#include <vke/Test.hpp>

VKE_TEST(WalkForward) {
    load();
    auto start = entity("Player Camera").worldPosition();
    hold("W");
    run(.5f);
    auto end = entity("Player Camera").worldPosition();
    expect(end.z < start.z - 1 && end.y == start.y, "W walks forward at eye height");
}
