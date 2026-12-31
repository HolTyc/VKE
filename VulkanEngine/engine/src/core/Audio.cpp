#include "vke/Audio.hpp"

#include "vke/Scene.hpp"
#include "vke/Trace.hpp"

// Private to this file: projects may bring their own copy of miniaudio.
#define MA_API static
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#ifdef __GNUC__
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include <miniaudio.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <utility>

namespace vke {

struct Audio::Engine {
    ma_engine engine{};
    bool ready = false, silent = false;

    Engine() {
        const char* headless = std::getenv("VKE_HEADLESS");
        silent = headless && *headless == '1';
        ready = !silent && ma_engine_init(nullptr, &engine) == MA_SUCCESS;
        if (ready) return;
        if (!silent) std::fprintf(stderr, "[vke] No sound device, playing silently\n");
        silent = true;
        ma_engine_config config = ma_engine_config_init();
        config.noDevice = MA_TRUE;
        config.channels = 2;
        config.sampleRate = 48000;
        ready = ma_engine_init(&config, &engine) == MA_SUCCESS;
    }
    ~Engine() {
        if (ready) ma_engine_uninit(&engine);
    }

    void listen(const glm::mat4& pose) {
        if (!ready) return;
        const glm::vec3 p(pose[3]), forward = -glm::vec3(pose[2]), up(pose[1]);
        ma_engine_listener_set_position(&engine, 0, p.x, p.y, p.z);
        ma_engine_listener_set_direction(&engine, 0, forward.x, forward.y, forward.z);
        ma_engine_listener_set_world_up(&engine, 0, up.x, up.y, up.z);
    }
};

struct AudioVoice {
    std::shared_ptr<void> engine; // outlives the sound
    ma_sound sound{};
    bool ready = false, held = false; // held: waits for the end of a pause

    ~AudioVoice() {
        if (ready) ma_sound_uninit(&sound);
    }
    bool playing() const { return ready && (held || ma_sound_is_playing(&sound)) && !ma_sound_at_end(&sound); }

    void place(const glm::vec3& p, bool flat, float range) {
        ma_sound_set_position(&sound, p.x, p.y, flat ? 0 : p.z);
        ma_sound_set_attenuation_model(&sound, ma_attenuation_model_linear);
        ma_sound_set_min_distance(&sound, range * .05f);
        ma_sound_set_max_distance(&sound, range);
    }
};

bool AudioSourceComponent::playing() const { return voice && voice->playing(); }

Audio::Audio(std::function<std::string(const std::string&)> resolve) : resolve_(std::move(resolve)) {}
Audio::~Audio() = default;

std::shared_ptr<Audio::Engine> Audio::engine() {
    if (!engine_) {
        engine_ = std::make_shared<Engine>();
        engine_->listen(listener_);
    }
    return engine_;
}

std::shared_ptr<AudioVoice> Audio::start(const std::string& clip, float volume, float pitch, bool loop, bool spatial) {
    auto owner = engine();
    if (!owner->ready || clip.empty()) return nullptr;
    auto voice = std::make_shared<AudioVoice>();
    voice->engine = owner;
    // Effects are decoded up front, music is read while it plays.
    const std::string file = resolve_(clip);
    std::error_code ec;
    const bool large = std::filesystem::file_size(file, ec) > 1024 * 1024 && !ec;
    const ma_uint32 flags = (large ? MA_SOUND_FLAG_STREAM : MA_SOUND_FLAG_DECODE) |
                            (spatial ? 0 : MA_SOUND_FLAG_NO_SPATIALIZATION);
    // miniaudio 0.11.21 reads freed memory when a sound cannot be decoded, so
    // only give it files that open as audio.
    ma_decoder probe;
    const bool readable = ma_decoder_init_file(file.c_str(), nullptr, &probe) == MA_SUCCESS;
    if (readable) ma_decoder_uninit(&probe);
    voice->ready = readable && ma_sound_init_from_file(&owner->engine, file.c_str(), flags, nullptr, nullptr, &voice->sound) ==
                   MA_SUCCESS;
    if (!voice->ready) {
        warn("Cannot play " + clip);
        return voice; // remembered, so a looping source does not retry every frame
    }
    trace("sound", clip);
    ma_sound_set_volume(&voice->sound, std::max(volume, 0.f));
    ma_sound_set_pitch(&voice->sound, std::max(pitch, .01f));
    ma_sound_set_looping(&voice->sound, loop);
    return voice;
}

void Audio::play(const std::string& clip, float volume, float pitch) {
    playOnce(clip, volume, pitch, nullptr, 0);
}

void Audio::playAt(const std::string& clip, const glm::vec3& position, float volume, float pitch, float range) {
    if (!std::isfinite(range) || range <= 0) {
        warn("Cannot play " + clip + ": playAt range must be a positive distance");
        return;
    }
    playOnce(clip, volume, pitch, &position, range);
}

void Audio::playOnce(const std::string& clip, float volume, float pitch, const glm::vec3* position, float range) {
    std::erase_if(once_, [](const auto& voice) { return !voice->playing(); });
    if (auto voice = start(clip, volume, pitch, false, position != nullptr); voice && voice->ready) {
        if (position) voice->place(*position, flat_, range);
        ma_sound_start(&voice->sound);
        once_.push_back(std::move(voice));
    }
}

void Audio::updateListener(Scene& scene) {
    const Entity* camera = scene.primaryCamera();
    listener_ = camera ? camera->worldPose() : glm::mat4(1.f);
    flat_ = scene.is2D;
    if (flat_) listener_[3].z = 0;
    if (engine_) engine_->listen(listener_);
}

void Audio::update(Scene& scene) {
    updateListener(scene);
    scene.forAll<AudioSourceComponent>([&](Entity& e, AudioSourceComponent& source) {
        using Command = AudioSourceComponent::Command;
        if (!e.active()) {
            source.voice.reset();
            source.command = Command::Start;
            return;
        }
        Command command = std::exchange(source.command, Command::None);
        if (command == Command::Start && source.playOnStart) command = Command::Play;
        if (command == Command::Play || command == Command::Stop) source.voice.reset();
        const bool begin = command == Command::Play;
        if (begin) source.voice = start(source.clip, source.volume, source.pitch, source.loop, source.spatial);
        if (!source.voice || !source.voice->ready) return;

        ma_sound& sound = source.voice->sound;
        ma_sound_set_volume(&sound, std::max(source.volume, 0.f));
        ma_sound_set_pitch(&sound, std::max(source.pitch, .01f));
        ma_sound_set_looping(&sound, source.loop);
        if (source.spatial) source.voice->place(e.worldPosition(), flat_, std::max(source.range, .01f));
        if (begin) ma_sound_start(&sound);
    });
    std::erase_if(once_, [](const auto& voice) { return !voice->playing(); });
}

void Audio::stopAll(Scene& scene) {
    once_.clear();
    scene.forAll<AudioSourceComponent>([](Entity&, AudioSourceComponent& source) {
        source.voice.reset();
        source.command = AudioSourceComponent::Command::Start;
    });
}

void Audio::changeScene(Scene& from, Scene& to) {
    const auto file = [](const AudioSourceComponent& source) { return std::filesystem::path(source.clip).lexically_normal(); };
    to.forEach<AudioSourceComponent>([&](Entity&, AudioSourceComponent& next) {
        if (!next.persistent || next.voice) return;
        from.forAll<AudioSourceComponent>([&](Entity&, AudioSourceComponent& source) {
            if (next.voice || !source.persistent || !source.playing() || file(source) != file(next)) return;
            next.voice = std::move(source.voice);
            next.command = AudioSourceComponent::Command::None;
        });
    });
    stopAll(from);
}

void Audio::hold(Scene& scene, bool on) {
    const auto wait = [on](AudioVoice& voice) {
        if (on && voice.playing()) ma_sound_stop(&voice.sound), voice.held = true;
        else if (!on && std::exchange(voice.held, false)) ma_sound_start(&voice.sound); // where it was
    };
    for (auto& voice : once_) wait(*voice);
    scene.forAll<AudioSourceComponent>([&](Entity&, AudioSourceComponent& source) {
        if (source.voice && !source.persistent) wait(*source.voice);
    });
}

void Audio::invalidateAssets(Scene& scene) {
    stopAll(scene);
    // miniaudio caches decoded data by path in the resource manager owned
    // by this engine. Recreate it lazily the next time a sound is requested.
    engine_.reset();
}

void Audio::setPaused(bool paused) {
    if (!engine_ || !engine_->ready || engine_->silent) return;
    if (paused) ma_engine_stop(&engine_->engine);
    else ma_engine_start(&engine_->engine);
}

float Audio::render(float seconds) {
    auto owner = engine();
    if (!owner->ready || !owner->silent) return 0;
    std::vector<float> samples(static_cast<size_t>(48000 * seconds) * 2);
    ma_engine_read_pcm_frames(&owner->engine, samples.data(), samples.size() / 2, nullptr);
    float peak = 0;
    for (float s : samples) peak = std::max(peak, std::abs(s));
    return peak;
}

} // namespace vke
