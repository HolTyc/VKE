#include <vke/Network.hpp>
#include <vke/Renderer3D.hpp>
#include <vke/Script.hpp>

#include <stdexcept>

// Belongs to the host. One value of every type goes through the network.
class Door : public vke::Script {
public:
    bool open = false;
    int visits = 0;
    float width = 1;
    glm::vec3 color{0};
    std::string story;
    vke::EntityRef guest;
    int secret = 0; // not synced

    void onRequest(uint8_t player, const std::string& what) override {
        if (what != "open") return;
        open = true;
        visits += 1 + player;
        width = 2.5f;
        color = {.25f, .5f, .75f};
        secret = 7;
        // Longer than a packet.
        while (story.size() < 5000) story += std::to_string(story.size()) + " ";
        if (auto* robot = scene().findByName("Robot")) guest = *robot;
    }

    VKE_SCRIPT(Door, VKE_SYNC(open), VKE_SYNC(visits), VKE_SYNC(width), VKE_SYNC(color), VKE_SYNC(story),
               VKE_SYNC(guest), VKE_PROPERTY(secret))
};

class Robot : public vke::Script {
public:
    int mood = 0, owner = -1;
    bool own = false;

    void onStart() override {
        own = mine();
        owner = entity().get<vke::NetworkComponent>()->owner;
    }
    void onFixedUpdate(float) override {
        if (mine()) body()->velocity.x = 1;
    }
    void onRequest(uint8_t player, const std::string&) override { mood = 10 + player; }

    VKE_SCRIPT(Robot, VKE_SYNC(mood), VKE_PROPERTY(owner), VKE_PROPERTY(own))
};

class Head : public vke::Script {
public:
    float angle = 0;
    void onUpdate(float dt) override {
        if (mine()) angle += 90 * dt;
    }
    VKE_SCRIPT(Head, VKE_SYNC(angle))
};

class Keys : public vke::Script {
public:
    void onUpdate(float) override {
        if (input().pressed("robot")) spawn("prefabs/Robot.prefab", {0, float(network().peerId()) * 3, 0});
        if (input().pressed("cube")) {
            auto& cube = scene().createEntity("Cube");
            cube.transform().position = {1, 2, 3};
            auto& mesh = cube.add<vke::MeshRendererComponent>();
            mesh.mesh = renderer().primitive(vke::Primitive::Cube);
            mesh.material.albedo = {.2f, .4f, .6f, 1};
            cube.add<vke::NetworkComponent>();
        }
        if (input().pressed("ask")) request(*scene().findByName("Door"), "open");
        if (input().pressed("poke"))
            for (auto& e : scene().entities())
                if (e->name == "Robot" && e->get<vke::NetworkComponent>()->remote) request(*e, "poke");
        if (input().pressed("level")) loadScene("scenes/second.scene");
        if (input().pressed("collect")) scene().destroyEntity(scene().findByName("Gem")->id());
        if (input().pressed("hide")) {
            auto& door = *scene().findByName("Door");
            door.setActive(!door.activeSelf());
        }
        if (input().pressed("behead"))
            for (auto& e : scene().entities())
                if (e->name == "Head" && !e->parent()->get<vke::NetworkComponent>()->remote) e->setActive(false);
        if (input().pressed("break")) throw std::runtime_error("the key broke off");
    }
    VKE_SCRIPT(Keys)
};
