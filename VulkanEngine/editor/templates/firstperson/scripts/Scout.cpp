#include <vke/Script.hpp>

#include <algorithm>
#include <cmath>

// Navigation turns the body along its path. The head watches the player's camera.
class Scout : public vke::Script {
public:
    vke::EntityRef target;

    void onUpdate(float) override {
        auto* rig = entity().get<vke::SkinnedMeshRendererComponent>();
        if (!rig) return;
        const auto* agent = entity().get<vke::NavAgentComponent>();
        rig->setState(agent && agent->state == vke::NavAgentComponent::State::Moving ? "walk" : "idle");

        auto* eye = target.get(scene());
        if (!eye) {
            rig->setBoneRotation("Head", {});
            return;
        }
        const glm::vec3 local = glm::inverse(entity().worldPose()) * glm::vec4(eye->worldPosition(), 1);
        const auto to = local - glm::vec3(rig->joint("Head")[3]);
        const float yaw = glm::degrees(std::atan2(-to.x, -to.z));
        const float pitch = glm::degrees(std::atan2(to.y, std::hypot(to.x, to.z)));
        rig->setBoneRotation("Head", {std::clamp(pitch, -30.f, 30.f), std::clamp(yaw, -65.f, 65.f), 0});
    }

    VKE_SCRIPT(Scout, VKE_PROPERTY(target))
};
