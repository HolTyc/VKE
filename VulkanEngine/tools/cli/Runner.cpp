// Disposable process for all operations that load native project code.
#include "Lockstep.hpp"
#include "ProjectShaders.hpp"
#include "Pictures.hpp"
#include "SceneJson.hpp"
#include <vke/Application.hpp>
#include <vke/Art.hpp>
#include <vke/File.hpp>
#include <vke/GameProcess.hpp>
#include <vke/GameUI.hpp>
#include <vke/GameRuntime.hpp>
#include <vke/SceneSerializer.hpp>
#include <vke/ScriptHost.hpp>
#include <vke/ScriptSchema.hpp>
#include <vke/Senses.hpp>
#include <vke/Test.hpp>

#include <dlfcn.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <set>
#include <string>

namespace fs = std::filesystem;
using nlohmann::json;

namespace {
using namespace vke;

json vector(glm::vec3 v) { return json::array({v.x, v.y, v.z}); }

json identity(const Entity& e) {
    return {{"id", scenejson::idText(e.uuid())}, {"name", e.name}};
}

class TestLibrary {
public:
    explicit TestLibrary(const fs::path& path) {
        handle_ = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!handle_) throw std::runtime_error(dlerror());
        const auto fn = reinterpret_cast<const detail::TestDesc*(*)(size_t*)>(dlsym(handle_, "vkeGetTests"));
        if (!fn) throw std::runtime_error("tests/ has no VKE_TEST cases");
        size_t count = 0;
        const auto* tests = fn(&count);
        for (size_t i = 0; i < count; ++i) {
            if (tests[i].players < 1 || tests[i].players > 8)
                throw std::runtime_error("Tests must have 1 to 8 players");
            if (!cases.emplace(tests[i].name, &tests[i]).second)
                throw std::runtime_error("Duplicate test " + std::string(tests[i].name));
        }
    }
    ~TestLibrary() { dlclose(handle_); }
    std::map<std::string, const detail::TestDesc*> cases;
private:
    void* handle_ = nullptr;
};

class Game final : public Application, public detail::TestDriver {
public:
    Game(const AppConfig& config, const Project& project, const json& request)
        : Application(config), project_(project), request_(request) {
        // Players of a test are connected through the descriptor runPlayers passes on.
        auto transport = std::make_unique<net::LockstepTransport>(player(), players() > 1 ? 3 : -1);
        transport_ = transport.get();
        network().setTransport(std::move(transport));
    }
    ~Game() override {
        setTraceSink({});
        renderer().waitIdle();
        if (playing_) runtime_.stop();
        scripts_.unload(scene());
    }

    Application& app() override { return *this; }
    Scene& scene() override { return Application::scene(); }
    Input& input() override { return Application::input(); }
    Session& session() override { return Application::session(); }
    Network& network() override { return Application::network(); }
    int player() const override { return request_.value("player", 0); }
    int players() const { return request_.value("players", 1); }
    float time() const override { return ticks_ / 60.f; }
    void disconnect(bool announce) override {
        if (announce) network().disconnect();
        else transport_->cut();
    }

    void onStart() override {
        loadGameFont(assetPath("editor/Roboto-Medium.ttf"));
        renderer().setAssetRoot(project_.dir.string());
        input().setActions(project_.input);
        input().source = [&](const std::string& binding) {
            const auto it = held_.find(binding);
            return it == held_.end() ? 0.f : it->second;
        };
        physics().gravity = project_.gravity;
        const auto library = request_.value("library", "");
        std::string error;
        if (!library.empty() && !scripts_.loadLibrary(library, error)) throw std::runtime_error(error);
        setTraceSink([this](std::string_view kind, std::string_view message, const Entity* actor, const Entity* other) {
            if (actor && actor->name == "__CaptureCamera") return;
            if (kind == "error" && scriptError_.empty()) scriptError_ = message;
            if (events_.size() == 50000) {
                warnings_.push_back("Event limit reached (50000)");
                events_.push_back({{"kind", "truncated"}, {"time", time()}});
                return;
            }
            if (events_.size() > 50000) return;
            json event{{"kind", kind}, {"time", time()}};
            if (!message.empty()) event["message"] = message;
            if (actor) event["entity"] = identity(*actor);
            if (other) event["other"] = identity(*other);
            if (kind == "warning") warnings_.push_back(std::string(message));
            events_.push_back(std::move(event));
        });
        registerShaders(renderer(), project_, [](const std::string& message) { warn(message); });
    }

    void load(const std::string& file) override {
        const fs::path rel = file.empty() ? project_.mainScene : file;
        auto path = fs::weakly_canonical(project_.dir / rel);
        auto local = path.lexically_relative(fs::canonical(project_.dir));
        if (rel.is_absolute() || local.empty() || *local.begin() == ".." || path.extension() != ".scene")
            throw std::runtime_error("Expected a project-relative .scene path");
        if (playing_) {
            runtime_.stop();
            renderer().waitIdle();
            scene().clear();
            playing_ = false;
            nextCursor_ = {};
        }
        window().setVirtualCursor(0, 0);
        std::string error;
        scene().is2D = project_.is2D;
        SceneSerializer io(scene(), renderer());
        if (!io.loadFromFile(path, error)) throw std::runtime_error(error);
        for (const auto& message : io.warnings()) warn(message);
        scripts_.instantiate(scene());
        if (request_.at("mode") == "probe") {
            // Exercise constructors of classes without a scene attachment too.
            (void)scriptSchema(scripts_);
        }
        runtime_.start(local.generic_string());
        playing_ = true;
        checkScripts();
    }
    // An exception stops only one script in a game, but the whole playtest. The
    // editor's trial looks for what the editor would not survive.
    void checkScripts() const {
        if (!scriptError_.empty() && request_.at("mode") != "probe") throw std::runtime_error(scriptError_);
    }

    void set(const std::string& key, float value, bool pulse) override {
        if (!std::isfinite(value) || value < -1 || value > 1)
            throw std::runtime_error("Input value outside [-1,1] for " + key);
        for (const auto& action : input().actions()) {
            if (action.name != key) continue;
            const auto& side = value < 0 ? action.negative : action.positive;
            if (side.empty() && value != 0) throw std::runtime_error("No binding for " + key);
            auto clear = [&](const auto& keys) {
                if (!keys.empty()) held_.erase(keys.front());
            };
            clear(action.negative);
            clear(action.positive);
            if (value) held_[side.front()] = std::abs(value);
            if (pulse && value) pulses_.insert(side.front());
            return;
        }
        const auto& names = Input::bindings();
        if (std::find(names.begin(), names.end(), key) == names.end())
            throw std::runtime_error("Unknown input action or binding " + key);
        if (value < 0) throw std::runtime_error("Bindings require non-negative values");
        held_[key] = value;
        if (pulse) pulses_.insert(key);
    }

    void moveMouse(float dx, float dy) override {
        const auto next = nextCursor_ + glm::dvec2(dx, dy);
        if (!std::isfinite(float(next.x)) || !std::isfinite(float(next.y)))
            throw std::runtime_error("moveMouse requires finite pixel offsets [dx, dy]");
        nextCursor_ = next;
    }

    void onUpdate(float dt) override {
        runtime_.update(dt);
        renderer().postProcessTime += dt;
    }
    void onGui() override {
        if (request_.value("debug", false)) tools::overlay(*this);
    }
    static int tick(double t) {
        if (!std::isfinite(t) || t < 0 || t > 3600)
            throw std::runtime_error("Time must be between 0 and 3600 seconds");
        return int(std::llround(t * 60));
    }
    void run(float seconds) override {
        if (!playing_) load({});
        const int steps = tick(seconds);
        for (int i = 0; i < steps; ++i) advance(false);
    }
    // One step together with the other players. False once all of them are done.
    bool advance(bool ended) {
        const auto answer = transport_->step(ended);
        if (answer == net::Frame::Failed) throw std::runtime_error("Stopped because another player failed");
        if (answer == net::Frame::Done) return false;
        ++ticks_;
        detail::workerTime(time());
        window().setVirtualCursor(nextCursor_.x, nextCursor_.y);
        if (!step(GameRuntime::fixedStep, false)) throw std::runtime_error("Game closed during playtest");
        checkScripts();
        for (const auto& key : pulses_) held_.erase(key);
        pulses_.clear();
        return true;
    }
    // Goes on playing until the test has ended for everyone.
    void waitForOthers() {
        while (advance(true)) {}
    }
    void failed(const std::string& why) { transport_->fail(why); }
    void shot(const std::string& name) override {
        if (name.empty() || fs::path(name).has_parent_path() || name == "." || name == "..")
            throw std::runtime_error("Shot name should be a filename");
        auto stem = fs::path(name).stem().string();
        if (players() > 1) stem += "-player" + std::to_string(player());
        fs::path out = project_.dir / ".vke/shots" / (stem + ".png");
        if (request_.contains("out") && request_.at("mode") == "shot") out = request_.at("out").get<std::string>();
        const std::string view = request_.value("view", "");
        auto capture = [&](const fs::path& path, const std::string& angle) {
            json info = tools::picture(*this, path, {request_.value("entity", ""), angle, request_.value("cut", json()),
                                                     request_.value("ids", false)});
            info.update({{"time", time()}, {"file", path.string()}, {"view", angle}});
            shots_.push_back(std::move(info));
        };
        if (view == "all") {
            for (const std::string angle : {"front", "side", "top"})
                capture(out.parent_path() / (out.stem().string() + "-" + angle + ".png"), angle);
        } else capture(out, view);
    }

    void play() {
        load(request_.value("scene", ""));
        auto timeline = request_.value("events", json::array());
        if (!timeline.is_array()) throw std::runtime_error("events must be an array");
        std::vector<json> order(timeline.begin(), timeline.end());
        std::stable_sort(order.begin(), order.end(), [](const json& a, const json& b) { return a.at("at").get<double>() < b.at("at").get<double>(); });
        timeline = order;
        for (const auto& e : timeline) {
            int target = tick(e.at("at").get<double>());
            run(float(target - ticks_) / 60);
            int count = 0;
            if (e.contains("moveMouse")) {
                const auto& delta = e.at("moveMouse");
                if (!delta.is_array() || delta.size() != 2 || !delta[0].is_number() || !delta[1].is_number())
                    throw std::runtime_error("moveMouse requires two pixel offsets [dx, dy]");
                moveMouse(delta[0].get<float>(), delta[1].get<float>());
                ++count;
            }
            for (const std::string field : {"press", "hold", "release", "shot"}) {
                if (!e.contains(field)) continue;
                ++count;
                auto key = e.at(field).get<std::string>();
                if (field == "shot") shot(key);
                else set(key, field == "release" ? 0.f : e.value("value", 1.f), field == "press");
            }
            if (count != 1) throw std::runtime_error("Each event requires exactly one of press, hold, release, moveMouse, shot");
            for (auto& [k, _] : e.items())
                if (k != "at" && k != "hold" && k != "press" && k != "release" && k != "moveMouse" && k != "shot" && k != "value")
                    throw std::runtime_error("Unknown timeline field " + k);
        }
        const auto duration = tick(request_.value("duration", timeline.empty() ? 0. : time() + 1.));
        if (duration < ticks_) throw std::runtime_error("An event occurs after duration");
        run(float(duration - ticks_) / 60);
        if (request_.at("mode") == "shot") shot("scene");
    }

    json ask() {
        load(request_.value("scene", ""));
        run(request_.at("duration").get<float>());
        scene().forEach<MeshRendererComponent>([](Entity&, MeshRendererComponent& mr) {
            if (mr.mesh) mr.meshSource = mr.mesh->source; // scripts may have changed it
        });
        scene().forEach<ScriptComponent>([&](Entity&, ScriptComponent& sc) {
            for (auto& slot : sc.slots) scripts_.captureProps(slot);
        });
        json question = request_.at("question");
        question["gravity"] = glm::length(physics().gravity);
        json answer = vke::ask(scene(), question);
        if (!answer.contains("ok")) answer["ok"] = true;
        answer["time"] = time();
        return answer;
    }

    json report(const std::string& error) {
        json state = json::array();
        for (const auto& e : scene().entities()) {
            json item = identity(*e);
            item["position"] = vector(e->worldPosition());
            item["rotation"] = vector(e->transform().rotation);
            if (auto* b = e->get<RigidBodyComponent>()) {
                item["velocity"] = vector(b->velocity);
                item["grounded"] = b->grounded;
                if (auto* ground = scene().findByUuid(b->ground)) item["ground"] = ground->name;
            }
            if (auto* agent = e->get<NavAgentComponent>()) {
                constexpr const char* states[]{"idle", "moving", "arrived", "no path"};
                item["navigation"] = {{"state", states[int(agent->state)]}, {"problem", agent->problem}};
            }
            if (auto* c = e->get<ScriptComponent>())
                for (auto& slot : c->slots) {
                    scripts_.captureProps(slot);
                    item["scripts"].push_back({{"type", slot.type}, {"props", scriptValues(slot)}});
                }
            state.push_back(std::move(item));
        }
        json report{{"ok", error.empty()}, {"time", time()}, {"ticks", ticks_}, {"entities", state},
                    {"events", events_}, {"warnings", warnings_}, {"pictures", shots_}, {"player", player()}};
        if (!error.empty()) report["error"] = error;
        return report;
    }
private:
    const Project& project_;
    const json& request_;
    ScriptHost scripts_{this};
    GameRuntime runtime_{*this, scripts_};
    int ticks_ = 0;
    glm::dvec2 nextCursor_{0};
    bool playing_ = false;
    net::LockstepTransport* transport_ = nullptr; // owned by the network
    std::map<std::string, float> held_;
    std::set<std::string> pulses_;
    std::string scriptError_;
    json events_ = json::array(), shots_ = json::array(), warnings_ = json::array();
};

json execute(const json& request) {
    const fs::path root = request.at("project").get<std::string>();
    const auto mode = request.at("mode").get<std::string>();
    // Players need their own ids and random numbers.
    setSeed(request.value("seed", 1u) + (uint64_t(request.value("player", 0)) << 32));
    std::string error;
    if (mode == "schema") {
        ScriptHost host;
        if (!host.loadLibrary(request.at("library").get<std::string>(), error))
            throw std::runtime_error(error);
        return {{"ok", true}, {"scripts", scriptSchema(host)}};
    }
    if (mode == "art") return checkArt(root);
    std::unique_ptr<TestLibrary> tests;
    if (mode == "tests" || mode == "test") {
        tests = std::make_unique<TestLibrary>(root / ".vke/tests.so");
        if (mode == "tests") {
            json names = json::array();
            for (const auto& [name, desc] : tests->cases)
                names.push_back({{"name", name}, {"players", desc->players}});
            return {{"ok", true}, {"tests", names}};
        }
    }
    Project settings;
    if (!Project::load(root, settings, error)) throw std::runtime_error(error);
    AppConfig config;
    config.editor = false;
    config.gui = true;
    config.width = std::clamp(request.value("width", 960), 64, 4096);
    config.height = std::clamp(request.value("height", 540), 64, 4096);
    Game game(config, settings, request);
    game.start();
    if (mode == "ask") return game.ask();
    try {
        if (mode == "probe") {
            game.load({});
            game.run(.05f);
        } else if (mode == "test") {
            auto* test = tests->cases.at(request.at("name").get<std::string>());
            detail::ScriptCall context(test->name, "test", nullptr, test->file, test->line);
            test->invoke(game);
            game.waitForOthers();
        } else if (mode == "play" || mode == "shot") game.play();
        else throw std::runtime_error("Unknown game operation");
    } catch (const std::exception& e) {
        error = e.what();
        game.failed(error);
        if (mode == "test") {
            try { game.shot("failure-" + request.at("name").get<std::string>()); }
            catch (const std::exception& shot) { error += std::string(" (capture failed: ") + shot.what() + ")"; }
        }
    }
    game.finish();
    return game.report(error);
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const fs::path scratch = argv[1];
    ::setenv("VKE_HEADLESS", "1", 1);
    ::unsetenv("VKE_SCREENSHOT");
    json result;
    try {
        auto request = vke::detail::openRun(scratch);
        result = execute(request);
    } catch (const std::exception& e) {
        result = {{"ok", false}, {"error", e.what()}};
    }
    std::string error;
    return vke::writeFileAtomic(scratch / "result.json", result.dump(-1, ' ', false, json::error_handler_t::replace), error) ? 0 : 1;
}
