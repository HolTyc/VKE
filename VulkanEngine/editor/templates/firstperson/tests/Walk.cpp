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

VKE_TEST(RideTheLift) {
    load();
    entity("Player").setWorldPosition({7.25f, 1.1f, 6});
    run(4.6f); // it waits, goes up and waits again
    const auto& body = *entity("Player").get<vke::RigidBodyComponent>();
    expect(body.grounded && entity("Player").worldPosition().y > 4.3f, "The lift carries the player up");
    hold("move_x");
    run(.7f);
    release("move_x");
    run(4);
    expect(entity("Player").worldPosition().x > 9 && entity("Player").worldPosition().y > 4.3f, "The lookout stays, the lift goes down again");
    shot("lookout");
}

VKE_TEST(Pause) {
    load();
    run(.3f);
    expect(!entity("Resume").active(), "The menu is switched off");
    hold("move_y");
    run(.3f);
    press("pause");
    run(.1f);
    expect(entity("Resume").active() && entity("Resume").get<vke::UIComponent>()->focused, "The menu is there and has the focus");
    shot("paused");
    const auto player = entity("Player").worldMatrix(), scout = entity("Follower").worldMatrix(), lift = entity("Lift").worldMatrix();
    moveMouse(300, 80);
    run(1);
    expect(entity("Player").worldMatrix() == player && entity("Follower").worldMatrix() == scout && entity("Lift").worldMatrix() == lift,
           "Nothing moves and nobody looks around");
    press("Down");
    run(.1f);
    expect(entity("Quit").get<vke::UIComponent>()->focused, "but the menu responds");
    press("Up");
    run(.1f);
    press("PadA"); // confirms in menus, and jumps in the game
    run(.4f);
    expect(!entity("Resume").active(), "Resume closes the menu");
    const auto& now = entity("Player");
    expect(now.worldPosition().z < player[3].z - 1 && std::abs(now.worldPosition().y - player[3].y) < .02f, "and the player walks on without a jump");
}

VKE_TEST(FollowerComes) {
    load();
    const auto* rig = entity("Follower").get<vke::SkinnedMeshRendererComponent>();
    const auto inHand = [&] { // at its own offset from the arm
        const glm::mat4 arm = entity("Follower").worldMatrix() * rig->joint("Arm.R");
        const glm::vec3 offset = glm::inverse(arm) * glm::vec4(entity("Lantern").worldPosition(), 1);
        return glm::distance(offset, entity("Lantern").transform().position) < .001f;
    };
    expect(rig && inHand(), "The scout starts with the lantern in its hand");
    run(.1f);
    expect(rig->current == "walk" && !rig->fading.empty(), "The scout blends into its walk");
    const glm::vec3 leg = rig->joint("Leg.L")[2];
    expect(rig->bones.contains("Head") && std::abs(rig->joint("Head")[2].x) > .05f, "The head turns during the blend");
    expect(inHand(), "The lantern stays there during the blend");
    const auto arm = rig->joint("Arm.R");
    run(.25f);
    expect(rig->joint("Arm.R") != arm && inHand(), "and swings with the arm");
    expect(glm::distance(glm::vec3(rig->joint("Leg.L")[2]), leg) > .1f && rig->time > .2f, "Aiming leaves the walk cycle running");
    run(8.65f);
    const float gap = glm::distance(entity("Follower").worldPosition(), entity("Player").worldPosition());
    expect(gap < 2.6f, "The follower comes down to the player, and is " + std::to_string(gap) + " away");
    expect(entity("Follower").get<vke::NavAgentComponent>()->state == vke::NavAgentComponent::State::Arrived, "It has arrived");
    expect(rig->current == "idle" && rig->joint("Head")[2].y < 0, "The resting scout looks up at the player");
    moveMouse(-225, 210);
    run(1.f / 60);
    shot("scout");
}
