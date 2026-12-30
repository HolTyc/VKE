#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace vke {

class Scene;

// Plays AudioSourceComponents and one-off sounds. The sound device opens with
// the first sound, so games that bring their own audio are not affected.
// Without a device (or with VKE_HEADLESS=1) everything still runs, silently.
class Audio {
public:
    // Turns a project-relative path into a file on disk.
    explicit Audio(std::function<std::string(const std::string&)> resolve);
    ~Audio();
    Audio(const Audio&) = delete;
    Audio& operator=(const Audio&) = delete;

    // Plays a file once. Use an AudioSourceComponent to stop, loop or place it.
    void play(const std::string& clip, float volume = 1, float pitch = 1);

    // Once per frame while the game runs: starts, stops and moves the scene's
    // sources. Spatial ones are heard from the primary camera.
    void update(Scene& scene);
    void stopAll(Scene& scene);
    void invalidateAssets(Scene& scene); // drop decoded files when reloading an editor project
    void setPaused(bool paused); // sounds continue where they were

    // Mixes the next stretch of sound without a device and returns its loudest
    // sample, for tests.
    float render(float seconds);

private:
    struct Engine;
    std::shared_ptr<Engine> engine();
    std::shared_ptr<struct AudioVoice> start(const std::string& clip, float volume, float pitch, bool loop, bool spatial);

    std::function<std::string(const std::string&)> resolve_;
    std::shared_ptr<Engine> engine_;
    std::vector<std::shared_ptr<struct AudioVoice>> once_;
};

} // namespace vke
