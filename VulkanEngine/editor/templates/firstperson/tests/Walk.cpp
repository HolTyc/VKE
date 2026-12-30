#include <vke/Test.hpp>

VKE_TEST(MouseLook) {
    load();
    moveMouse(80, -25);
    moveMouse(20, -25);
    run(1.f / 60);
    expect(std::abs(entity("Player").transform().rotation.y + 12) < .001f, "Mouse turns right");
    expect(std::abs(entity("Player Camera").transform().rotation.x - 6) < .001f, "Mouse looks up");
    run(.1f);
    expect(std::abs(entity("Player").transform().rotation.y + 12) < .001f, "No drift after one move");
}

VKE_TEST(WalkForward) {
    load();
    run(.2f);
    const auto start = entity("Player").worldPosition();
    hold("W");
    run(.5f);
    const auto end = entity("Player").worldPosition();
    expect(end.z < start.z - 1.5f && std::abs(end.y - start.y) < .02f, "W walks forward on the ground");
    run(2);
    expect(std::abs(entity("Player").worldPosition().x) > .5f, "Slides along the block that is in the way");
}

VKE_TEST(ClimbToTheTerrace) {
    load();
    entity("Player").setWorldPosition({-9, .9f, 0});
    hold("move_y");
    run(2.5f);
    release("move_y");
    run(.2f);
    const auto& body = *entity("Player").get<vke::RigidBodyComponent>();
    expect(entity("Player").worldPosition().y > 2.3f && body.grounded, "The stairs lead up to the terrace");
    shot("terrace");
}

VKE_TEST(FollowerComes) {
    load();
    run(9);
    const float gap = glm::distance(entity("Follower").worldPosition(), entity("Player").worldPosition());
    expect(gap < 2.6f, "The follower comes down to the player, and is " + std::to_string(gap) + " away");
    expect(entity("Follower").get<vke::NavAgentComponent>()->state == vke::NavAgentComponent::State::Arrived, "It has arrived");
}
