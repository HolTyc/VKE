#include "Crypt.hpp"
#include <cstdio>
using candle::state;

/// Walks its round, hunts what moves, and cannot come near a candle that is held still.
class Skeleton : public vke::Script {
public:
    std::string round;            // places on the floor: "x,y,z; x,y,z; ..."
    float speed = 1.35f, runSpeed = 3.7f;
    float sight = 13;             // how far it sees a moving light
    float pause = 1.6f;           // seconds it stands at each place
    bool asleep = false;          // lies on the floor until something wakes it
    std::string wakes;            // the value in session() that does, such as "key"

    void onStart() override {
        const char* p = round.c_str();
        glm::vec3 v; int n = 0;
        while (std::sscanf(p, " %f , %f , %f%n", &v.x, &v.y, &v.z, &n) == 3) { places_.push_back(v); p += n; while (*p == ';' || *p == ' ') ++p; }
        yaw_ = transform().rotation.y;
        enter(asleep ? Mood::Sleep : Mood::Round);
    }

    void onFixedUpdate(float dt) override {
        auto* b = body();
        auto* agent = entity().get<vke::NavAgentComponent>();
        if (!b || !agent) return;
        const bool frozen = state.paused || state.leaving >= 0 || (state.caught && mood_ != Mood::Grab);
        const bool startled = mood_ == Mood::Hunt && time_ < Startle;
        agent->speed = frozen || startled ? 0 : mood_ == Mood::Hunt ? runSpeed : mood_ == Mood::Search || blind_ > 0 ? speed * 1.6f : speed;
        if (frozen) { b->velocity.x = b->velocity.z = 0; return; }
        time_ += dt;
        blind_ = std::max(0.f, blind_ - dt);

        const glm::vec3 me = transform().position;
        const glm::vec3 way = state.eye - glm::vec3(0, .25f, 0) - (me + glm::vec3(0, .6f, 0));
        const float d = glm::length(way), flat = glm::length(glm::vec2(way.x, way.z));
        const bool sees = blind_ <= 0 && mood_ != Mood::Sleep && notices(way, d);

        switch (mood_) {
        case Mood::Sleep:
            if (!wakes.empty() && session().get(wakes, false)) enter(Mood::Wake);
            break;
        case Mood::Wake:
            if (time_ > 2.6f) { last_ = state.feet; enter(Mood::Search); }
            break;
        case Mood::Round:
            if (suspect(sees, d, dt)) break;
            if (places_.empty()) { stand(*b); break; }
            if (waiting_ > 0) {
                waiting_ -= dt; stand(*b);
                if (waiting_ <= 0) { next_ = (next_ + 1) % places_.size(); agent->go(places_[next_]); }
            } else if (agent->state == vke::NavAgentComponent::State::Arrived || agent->state == vke::NavAgentComponent::State::NoPath) {
                agent->stop(); waiting_ = pause + vke::random();
            }
            // it wanders into a still light: it cannot pass and turns back
            if (blind_ <= 0 && state.steady() && flat < Ring && std::abs(way.y) < 2 && open(way, d)) { last_ = state.feet; enter(Mood::Hold); }
            break;
        case Mood::Hunt:
            if (sees) { lost_ = 0; last_ = state.feet; } else lost_ += dt;
            if (startled) { stand(*b); face(way, dt); }
            if (state.outOfReach() && !(sees && flat < 1.2f && !state.wet)) { if (time_ > .3f) enter(Mood::Hold); break; }
            if (state.steady() && flat < Ring && std::abs(way.y) < 2 && open(way, d)) { enter(Mood::Hold); break; }
            if (lost_ < Memory) { if (!following_) { if (auto* p = scene().findByName("Player")) agent->follow(p->uuid()); following_ = true; } last_ = state.feet; }
            else { enter(Mood::Search); break; }
            if (!startled && flat < .95f && std::abs(way.y) < 1.1f && open(way, d)) grab();
            break;
        case Mood::Hold: {                  // stands at the edge of the light and hates it
            agent->stop();
            const glm::vec3 away = flat > .01f ? -glm::vec3(way.x, 0, way.z) / flat : glm::vec3(0, 0, 1);
            const float back = state.steady() && flat < Ring - .5f ? 1.1f : 0;
            if (b->grounded) b->velocity = away * back;
            face(way, dt);
            if (!state.outOfReach() && !state.steady() && sees && time_ > .25f) { enter(Mood::Hunt); time_ = Startle - .35f; break; }
            if (time_ > Patience) { ++gaveUp_; turnAway(); }
            break;
        }
        case Mood::Search:
            if (suspect(sees, d, dt * 2)) break;
            if (agent->state == vke::NavAgentComponent::State::Arrived || agent->state == vke::NavAgentComponent::State::NoPath) { if (looking_ <= 0) looking_ = 3.2f; agent->stop(); }
            if (looking_ > 0) {
                stand(*b); looking_ -= dt;
                transform().rotation.y += std::sin(looking_ * 2) * 90 * dt;
                if (looking_ <= 0) enter(Mood::Round);
            } else if (time_ > 14) enter(Mood::Round);
            break;
        case Mood::Grab:
            stand(*b); face(way, dt);              // at arm's length, so that the player sees its face
            if (b->grounded && flat > .01f && flat < 1.35f) b->velocity = -glm::vec3(way.x, 0, way.z) / flat * 2.f;
            break;
        }

        // steps of bones
        const float pace = glm::length(glm::vec2(b->velocity.x, b->velocity.z));
        walked_ += pace * dt;
        if (walked_ > (mood_ == Mood::Hunt ? 1.3f : .85f)) {
            walked_ = 0;
            const float v = std::clamp(1 - d / 15, 0.f, 1.f);
            if (v > .02f) audio().play("assets/sounds/bones" + std::to_string(1 + int(vke::random() * 2.99f)) + ".wav", v * v * .7f, .85f + vke::random() * .3f);
        }
        pace_ = pace;
        const bool hunting = mood_ == Mood::Hunt || mood_ == Mood::Grab;
        if (hunting) danger(std::clamp(1.15f - d / 14, .25f, 1.f));
        session().set(entity().name + " mood", std::string(names()[int(mood_)]));
        session().set(entity().name + " gave up", gaveUp_);
    }

    void onUpdate(float dt) override {
        vke::SkinnedMeshRendererComponent* look = nullptr;
        for (auto* c : entity().children()) if (auto* s = c->get<vke::SkinnedMeshRendererComponent>()) look = s;
        if (!look) return;
        look->playing = !state.paused;
        shown_ += (pace_ - shown_) * std::min(1.f, dt * 10);
        look->speed = 1;
        switch (mood_) {
        case Mood::Sleep: look->setState("sleep"); break;
        case Mood::Wake: look->setState("wake"); break;
        case Mood::Grab: look->setState("grab"); break;
        case Mood::Hold: look->setState(state.steady() ? "shield" : "alert"); break;
        default:
            if (shown_ > 2.4f) { look->setState("run"); look->speed = shown_ / 3.7f; }
            else if (shown_ > .15f) { look->setState("walk"); look->speed = std::max(.6f, shown_ / 1.35f); }
            else look->setState(mood_ == Mood::Search || mood_ == Mood::Hunt ? "alert" : "idle");
        }
        (void)dt;
    }

private:
    enum class Mood { Sleep, Wake, Round, Hunt, Hold, Search, Grab };
    static const char* const* names() { static const char* const n[] = {"sleep", "wake", "round", "hunt", "hold", "search", "grab"}; return n; }
    static constexpr float Ring = 2.7f, Patience = 4, Startle = .9f, Memory = 4;

    bool open(glm::vec3 way, float d) {
        const auto hit = vke::Physics::raycast(scene(), transform().position + glm::vec3(0, .6f, 0), way, d, &entity());
        return !hit || hit.entity->name == "Player" || hit.distance > d - .4f;
    }

    /// A moving light is seen from far, a dark figure only from close by, a still candle not at all.
    bool notices(glm::vec3 way, float d) {
        const bool moves = state.still < .7f;
        const bool hunting = mood_ == Mood::Hunt || mood_ == Mood::Hold || (mood_ == Mood::Search && alarmed_);
        float range = state.lit ? (moves ? sight : hunting ? sight : 0) : moves ? 4.5f : 1.6f;
        if (hunting) range = std::max(range * 1.3f, 5.f);
        if (d > range || !open(way, d)) return false;
        const float y = glm::radians(transform().rotation.y);
        const float ahead = glm::dot(glm::normalize(glm::vec2(way.x, way.z) + 1e-5f), glm::vec2(-std::sin(y), -std::cos(y)));
        return hunting || ahead > .25f || (d < 2.2f && moves);
    }

    /// Fills up while it sees the player. True when it has started to hunt or to look for a noise.
    bool suspect(bool sees, float d, float dt) {
        if (sees && !state.outOfReach()) aware_ += dt / (.25f + d * .055f); else aware_ = std::max(0.f, aware_ - dt * .5f);
        if (aware_ >= 1) { audio().play("assets/sounds/shriek.wav", .75f, .9f + vke::random() * .2f); enter(Mood::Hunt); return true; }
        if (blind_ <= 0 && state.heard > d && mood_ == Mood::Round && !state.outOfReach()) {
            last_ = state.feet; audio().play("assets/sounds/growl.wav", .5f); enter(Mood::Search); return true;
        }
        return false;
    }

    void enter(Mood m) {
        auto* agent = entity().get<vke::NavAgentComponent>();
        alarmed_ = m == Mood::Search && mood_ != Mood::Round;      // it has just seen the player, so even a still light tells it enough
        mood_ = m; time_ = 0; aware_ = 0; lost_ = 0; looking_ = 0; following_ = false;
        if (m == Mood::Round) { waiting_ = 0; if (!places_.empty()) agent->go(places_[next_]); else agent->stop(); }
        if (m == Mood::Search) agent->go(last_);
        if (m == Mood::Hold || m == Mood::Grab || m == Mood::Sleep || m == Mood::Wake) agent->stop();
        if (m == Mood::Wake) audio().play("assets/sounds/growl.wav", .9f, .8f);
        vke::log(entity().name + ": " + names()[int(m)]);
    }

    /// It has had enough of the light and goes to the place of its round that is farthest from the player.
    void turnAway() {
        blind_ = 6;
        for (size_t i = 0; i < places_.size(); ++i)
            if (glm::length(places_[i] - state.feet) > glm::length(places_[next_] - state.feet)) next_ = i;
        enter(Mood::Round);
    }

    void grab() {
        enter(Mood::Grab);
        state.caught = true; state.grabbedBy = transform().position;
        session().set("caught", true);
        audio().play("assets/sounds/grab.wav", 1);
    }

    static void stand(vke::RigidBodyComponent& b) { if (b.grounded) b.velocity = {0, 0, 0}; }
    static void danger(float v) { state.danger = std::max(state.danger, v); state.hunters = 3; }

    void face(glm::vec3 way, float dt) {
        const float want = glm::degrees(std::atan2(-way.x, -way.z));
        transform().rotation.y += std::clamp(std::remainder(want - transform().rotation.y, 360.f), -400 * dt, 400 * dt);
    }

    std::vector<glm::vec3> places_;
    Mood mood_ = Mood::Round;
    size_t next_ = 0;
    glm::vec3 last_{0};
    float yaw_ = 0, time_ = 0, waiting_ = 0, aware_ = 0, lost_ = 0, looking_ = 0, blind_ = 0, walked_ = 0, pace_ = 0, shown_ = 0;
    int gaveUp_ = 0;
    bool following_ = false, alarmed_ = false;
    VKE_SCRIPT(Skeleton, VKE_PROPERTY(round), VKE_PROPERTY(speed), VKE_PROPERTY(runSpeed), VKE_PROPERTY(sight), VKE_PROPERTY(pause),
               VKE_PROPERTY(asleep), VKE_PROPERTY(wakes))
};
