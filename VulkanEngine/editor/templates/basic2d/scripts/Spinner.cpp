#include <vke/Script.hpp>

class Spinner : public vke::Script {
public:
    float speed = 90.0f;

    void onUpdate(float dt) override { transform().rotation.z += speed * dt; }

    VKE_SCRIPT(Spinner, VKE_PROPERTY(speed))
};
