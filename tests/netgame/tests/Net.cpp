#include <vke/ScriptHost.hpp>
#include <vke/Test.hpp>

#include <algorithm>
#include <cmath>

namespace {

template <class T>
T value(vke::Entity& e, const std::string& name) {
    for (auto& slot : e.get<vke::ScriptComponent>()->slots) {
        vke::ScriptHost::captureProps(slot);
        for (const auto& [key, v] : slot.props)
            if (key == name) return std::get<T>(v);
    }
    throw std::runtime_error("No value " + name);
}

int count(vke::Scene& scene, const std::string& name) {
    return int(std::count_if(scene.entities().begin(), scene.entities().end(), [&](auto& e) { return e->name == name; }));
}

vke::Entity& robotOf(vke::Test& test, int player) {
    for (auto& e : test.scene().entities())
        if (e->name == "Robot" && e->get<vke::NetworkComponent>()->owner == player) return *e;
    throw std::runtime_error("No robot of player " + std::to_string(player));
}

void together(vke::Test& test) {
    test.load();
    if (test.player() == 0) test.network().host();
    test.run(.1f);
    if (test.player()) test.network().join("123456");
    test.run(3);
    test.expect(test.network().inSession(), "in a session");
}

} // namespace

VKE_TEST(Everything, players = 2) {
    together(*this);
    press("robot");
    run(.1f);
    if (player() == 0) press("cube");
    run(2);
    expect(count(scene(), "Robot") == 2 && count(scene(), "Head") == 2, "a robot with its head for each player");
    auto &own = robotOf(*this, player()), &other = robotOf(*this, 1 - player());
    expect(value<bool>(own, "own") && value<int>(own, "owner") == player(), "a script knows its owner in onStart");
    expect(!value<bool>(other, "own") && value<int>(other, "owner") == 1 - player(), "and knows that it is a copy");
    expect(!own.get<vke::RigidBodyComponent>()->kinematic && other.get<vke::RigidBodyComponent>()->kinematic,
           "the body of a copy stands still by itself");
    expect(own.worldPosition().x > 1 && other.worldPosition().x > 1, "both move");
    vke::Entity* heads[] = {own.children().at(0), other.children().at(0)};
    expect(value<float>(*heads[1], "angle") > 45, "values of a script on a part of the prefab");
    expect(!heads[1]->get<vke::CameraComponent>()->primary, "a copy does not take over the view");

    const auto& cube = entity("Cube");
    expect(cube.get<vke::MeshRendererComponent>()->mesh && cube.worldPosition() == glm::vec3(1, 2, 3) &&
               cube.get<vke::MeshRendererComponent>()->material.albedo.b == .6f, "an entity made in code has its mesh");

    // The guest asks the host, the host asks the guest.
    press(player() ? "ask" : "poke");
    run(2);
    auto& door = entity("Door");
    expect(value<bool>(door, "open") && value<int>(door, "visits") == 2 && value<float>(door, "width") == 2.5f &&
               value<glm::vec3>(door, "color") == glm::vec3(.25f, .5f, .75f), "numbers");
    const auto story = value<std::string>(door, "story");
    expect(story.size() >= 5000 && story.starts_with("0 2 4 ") && story.ends_with(std::to_string(5000 - 5) + " "),
           "a text of " + std::to_string(story.size()) + " bytes");
    auto* guest = value<vke::EntityRef>(door, "guest").get(scene());
    expect(guest && guest->name == "Robot" && guest->get<vke::NetworkComponent>()->owner == 0, "a reference to an entity");
    expect(value<int>(door, "secret") == (player() ? 0 : 7), "other properties stay where they are");
    expect(value<int>(robotOf(*this, 1), "mood") == 10, "the host asked the robot of the guest");
    expect(glm::distance(door.worldPosition(), glm::vec3(5, 2, 0)) < .001f, "an entity below another one stays in place");

    // Only the host changes the scene, and everyone follows.
    if (player() == 1) press("level");
    run(1);
    expect(count(scene(), "Door") == 1, "a guest cannot change the scene");
    if (player() == 0) press("level");
    run(2);
    expect(count(scene(), "Exit") == 1 && count(scene(), "Door") == 0 && count(scene(), "Robot") == 0, "the second scene");
    press("robot");
    run(1);
    expect(count(scene(), "Robot") == 2, "and the game goes on there");
}

VKE_TEST(Collected, players = 2) {
    load();
    if (player() == 0) {
        network().host();
        press("collect");
        press("robot");
        press("ask"); // the door opens before anyone sees it
        run(.1f);
        press("hide"); // and is switched off
    }
    run(2 - time());
    expect(count(scene(), "Gem") == (player() ? 2 : 1), "not connected yet");
    if (player() == 1) network().join("192.168.1.20");
    run(3);
    expect(!entity("Door").active(), "what was switched off is off for those who join later");
    if (player() == 0) press("hide");
    press("behead");
    run(1);
    expect(entity("Door").active(), "and on again for everyone");
    int heads = 0;
    for (auto& e : scene().entities()) heads += e->name == "Head" && e->active();
    expect(heads == 0, "a part of a prefab");
    expect(count(scene(), "Gem") == 1, "what is gone is gone for those who join later");
    expect(value<bool>(entity("Door"), "open"), "and what has changed has changed");
    if (player() == 1) press("robot");
    run(1);

    if (player() == 0) disconnect();
    run(1);
    expect(!network().inSession(), "the host has closed the session");
    expect(count(scene(), "Robot") == 1 && robotOf(*this, player()).get<vke::NetworkComponent>()->netId == 0,
           "everyone keeps what they own");
    expect(count(scene(), "Gem") == 1 && count(scene(), "Door") == 1, "and the scene");
}

VKE_TEST(Uneven, players = 3) {
    together(*this);
    run(float(player()));
}

VKE_TEST(Crash, players = 2) {
    together(*this);
    if (player() == 1) *static_cast<volatile int*>(nullptr) = 1;
    run(1000);
}

VKE_TEST(Hang, players = 2) {
    together(*this);
    for (volatile int i = 0; player() == 1;) i = i + 1;
    run(1000);
}

VKE_TEST(Expect, players = 2) {
    together(*this);
    expect(player() == 0, "this is not the host");
    run(1000);
}

VKE_TEST(Throw, players = 2) {
    together(*this);
    if (player() == 1) press("break");
    run(1000);
}
