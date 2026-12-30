#include <vke/Script.hpp>

#include <algorithm>
#include <cmath>

class Courier : public vke::Script {
public:
    int route = 1;
    float speed = 5, jump = 9.5f;

    void onFixedUpdate(float dt) override {
        auto* runner = body();
        if (!runner) return;
        // Allow a press just before landing, or just after running off a roof.
        buffer_ = input().pressed("jump") ? .11f : buffer_ - dt;
        grace_ = runner->grounded ? .09f : grace_ - dt;
        if (buffer_ > 0 && grace_ > 0) {
            runner->velocity.y = jump;
            grace_ = buffer_ = 0;
            audio().play("assets/jump.wav", .55f);
        }
        runner->velocity.x = input().axis("move_x") * speed;
        if (transform().position.x < .55f && runner->velocity.x < 0) runner->velocity.x = 0;
    }

    void onTriggerEnter(vke::Entity& other) override {
        if (other.name == "Stamp") {
            stamped_ = true;
            audio().play("assets/coin.wav", .8f);
            scene().destroyEntity(other.id());
        } else if (other.name == "Postbox") {
            if (!loadScene(route == 3 ? "scenes/end.scene" : level(route + 1))) return;
            session().set("stamps", total());
            session().set("delivered", route);
            vke::log("Delivered route " + std::to_string(route));
        }
    }

    void onUpdate(float) override {
        if (transform().position.y < -5.8f || input().pressed("restart")) {
            if (loadScene(level(route))) vke::log("Retry route " + std::to_string(route));
            return;
        }
        if (auto* runner = body()) {
            const bool moving = std::abs(runner->velocity.x) > .05f;
            if (moving) transform().scale.x = std::copysign(transform().scale.x, runner->velocity.x);
            if (auto* sheet = entity().get<vke::SpriteAnimationComponent>())
                sheet->play(runner->grounded ? (moving ? "run" : "idle") : (runner->velocity.y > 0 ? "rise" : "fall"));
        }
        if (auto* count = ui("Count")) count->text = std::to_string(total()) + " / 3";
        auto* goal = scene().findByName("Postbox");
        auto* bar = ui("Journey");
        if (bar && goal) bar->value = std::clamp(transform().position.x / goal->worldPosition().x, 0.f, 1.f);
    }

private:
    static std::string level(int n) { return "scenes/route" + std::to_string(n) + ".scene"; }
    int total() const { return session().get("stamps", 0) + int(stamped_); }
    vke::UIComponent* ui(const char* name) {
        auto* e = scene().findByName(name);
        return e ? e->get<vke::UIComponent>() : nullptr;
    }

    bool stamped_ = false;
    float buffer_ = 0, grace_ = 0;
    VKE_SCRIPT(Courier, VKE_PROPERTY(route), VKE_PROPERTY(speed), VKE_PROPERTY(jump))
};
