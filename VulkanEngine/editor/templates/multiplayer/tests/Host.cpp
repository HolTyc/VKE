#include <vke/Test.hpp>

VKE_TEST(SpawnHost) {
    load();
    run(.1f);
    auto start = entity("Player 0").worldPosition();
    hold("D");
    run(.5f);
    expect(entity("Player 0").worldPosition().x > start.x, "Host can drive its player");
}
