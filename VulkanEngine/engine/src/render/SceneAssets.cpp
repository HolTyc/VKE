#include "vke/SceneSerializer.hpp"

#include "../serial/SceneAssets.hpp"
#include "vke/Renderer3D.hpp"
#include "vke/Scene.hpp"

#include <nlohmann/json.hpp>

namespace vke {
namespace {

void loadAssets(Renderer3D& renderer, Entity& e, std::vector<std::string>& warnings) {
    auto attempt = [&](const std::string& path, auto&& load) {
        if (path.empty()) return;
        try {
            load();
        } catch (const std::exception& ex) {
            // Keep the path, so the Inspector can show it and saving retains it.
            warnings.push_back("Missing asset: " + path + " (used by " + e.name + "): " + ex.what());
        }
    };
    auto material = [&](Material& m) {
        attempt(m.texturePath, [&] { m.texture = renderer.loadTexture(m.texturePath); });
    };
    if (auto* sprite = e.get<SpriteComponent>())
        attempt(sprite->texturePath, [&] { sprite->texture = renderer.loadTexture(sprite->texturePath); });
    if (auto* map = e.get<TilemapComponent>())
        for (auto& [symbol, tile] : map->legend)
            attempt(tile.texturePath, [&] { tile.texture = renderer.loadTexture(tile.texturePath); });
    if (auto* ui = e.get<UIComponent>())
        attempt(ui->texturePath, [&] { ui->texture = renderer.loadUITexture(ui->texturePath); });
    if (auto* mr = e.get<MeshRendererComponent>()) {
        attempt(mr->meshSource, [&] { mr->mesh = renderer.loadMesh(mr->meshSource); });
        for (auto& level : mr->lods)
            attempt(level.meshSource, [&] { level.mesh = renderer.loadMesh(level.meshSource); });
        material(mr->material);
    }
    if (auto* smr = e.get<SkinnedMeshRendererComponent>()) {
        attempt(smr->modelPath, [&] {
            smr->model = renderer.loadSkinnedModel(smr->modelPath);
            smr->clip = smr->model->clipIndex(smr->clipName);
            if (smr->clip < 0 && !smr->clipName.empty())
                warnings.push_back(e.name + " /skinnedMesh/clip: no clip named " + smr->clipName +
                                   " in " + smr->modelPath + ". Pick a clip in the Inspector.");
            for (const auto& [name, state] : smr->states)
                if (smr->model->clipIndex(state.clip) < 0)
                    warnings.push_back(e.name + " /skinnedMesh/states/" + name + "/clip: no clip named " + state.clip +
                                       " in " + smr->modelPath + ".");
            for (const auto& [name, _] : smr->bones)
                if (name.empty() || smr->model->jointIndex(name) < 0)
                    warnings.push_back(e.name + " /skinnedMesh/bones/" + name + ": no such bone in " +
                                       smr->modelPath + ". Pick a bone in the Inspector.");
            smr->advance(0); // into the first state
        });
        material(smr->material);
    }
    if (const auto* attachment = e.get<BoneAttachmentComponent>()) {
        const auto* rig = e.parent() ? e.parent()->get<SkinnedMeshRendererComponent>() : nullptr;
        if (!rig) warnings.push_back(e.name + " /attach: its parent has no animated model.");
        else if (!rig->modelPath.empty()) attempt(rig->modelPath, [&] {
            if (renderer.loadSkinnedModel(rig->modelPath)->jointIndex(attachment->bone) < 0)
                warnings.push_back(e.name + " /attach/bone: no bone named " + attachment->bone + " in " + rig->modelPath +
                                   ". Pick a bone in the Inspector.");
        });
    }
    if (auto* source = e.get<AudioSourceComponent>())
        attempt(source->clip, [&] {
            if (!std::filesystem::is_regular_file(renderer.resolvePath(source->clip)))
                throw std::runtime_error("missing audio file");
        });
}

void captureAssets(const Entity& e, nlohmann::json& out) {
    if (const auto* mr = e.get<MeshRendererComponent>(); mr && mr->mesh)
        out["meshRenderer"]["mesh"] = mr->mesh->source;
    if (const auto* smr = e.get<SkinnedMeshRendererComponent>(); smr && smr->model && smr->current.empty()) {
        // A missing clip can return when the model is exported again.
        const auto& clips = smr->model->clips();
        if (smr->clip >= 0 && smr->clip < static_cast<int>(clips.size()))
            out["skinnedMesh"]["clip"] = clips[smr->clip].name;
        else if (smr->model->clipIndex(smr->clipName) >= 0) out["skinnedMesh"]["clip"] = "";
    }
}

} // namespace

SceneSerializer::SceneSerializer(Scene& scene, Renderer3D& renderer)
    : scene_(scene), renderer_(&renderer), root_(renderer.assetRoot()) {
    static const SceneAssetHooks hooks = {
        [](Renderer3D& r) { r.waitIdle(); },
        [](Renderer3D& r, const std::string& path) { return std::filesystem::path(r.resolvePath(path)); },
        loadAssets, captureAssets
    };
    assets_ = &hooks;
    scene_.assetRoot = root_;
}

} // namespace vke
