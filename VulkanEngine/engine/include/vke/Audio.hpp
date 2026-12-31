#pragma once

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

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

    // Plays a file once. Use an AudioSourceComponent to stop, loop or move it.
    void play(const std::string& clip, float volume = 1, float pitch = 1);
    // A fixed world position, heard from the primary camera. In 2D ignore Z.
    void playAt(const std::string& clip, const glm::vec3& position, float volume = 1, float pitch = 1, float range = 20);

    // Set the listener before the first script hook, without opening a device.
    void updateListener(Scene& scene);
    // Once per frame while the game runs: starts, stops and moves the scene's
    // sources. Spatial ones are heard from the primary camera. Sources that
    // are switched off fall silent and start anew when they are on again.
    void update(Scene& scene);
    void stopAll(Scene& scene);
    // The same for the old scene of two, except that a persistent sound goes on
    // in the new scene's persistent source with the same clip.
    void changeScene(Scene& from, Scene& to);
    // The game's own pause: what plays now waits, apart from persistent
    // sources. Sounds that start later, such as those of a menu, are heard.
    void hold(Scene& scene, bool on);
    void invalidateAssets(Scene& scene); // drop decoded files when reloading an editor project
    void setPaused(bool paused); // sounds continue where they were

    // Mixes the next stretch of sound without a device and returns its loudest
    // sample, for tests.
    float render(float seconds);

private:
    struct Engine;
    std::shared_ptr<Engine> engine();
    std::shared_ptr<struct AudioVoice> start(const std::string& clip, float volume, float pitch, bool loop, bool spatial);
    void playOnce(const std::string& clip, float volume, float pitch, const glm::vec3* position, float range);

    std::function<std::string(const std::string&)> resolve_;
    glm::mat4 listener_{1.f};
    bool flat_ = false;
    std::shared_ptr<Engine> engine_;
    std::vector<std::shared_ptr<struct AudioVoice>> once_;
};

} // namespace vke
