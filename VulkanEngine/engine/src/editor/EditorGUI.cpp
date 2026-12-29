#include "vke/EditorGUI.hpp"

#include "vke/Application.hpp"
#include "vke/Renderer3D.hpp"
#include "vke/Script.hpp"
#include "vke/Texture.hpp"
#include "vke/ScriptHost.hpp"
#include "vke/Window.hpp"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <imgui_stdlib.h>

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace vke {

namespace {
// Picks an entity from a list, or drop one from the hierarchy.
bool entityField(const char* label, Scene& scene, EntityRef& ref) {
    bool changed = false;
    const Entity* current = ref.get(scene);
    const char* preview = current ? current->name.c_str() : ref ? "Missing entity" : "None";
    if (ImGui::BeginCombo(label, preview)) {
        if (ImGui::Selectable("None", !ref)) {
            ref = {};
            changed = true;
        }
        for (const auto& e : scene.entities()) {
            if (e->name.starts_with("__")) continue;
            ImGui::PushID(static_cast<int>(e->id()));
            if (ImGui::Selectable(e->name.c_str(), e.get() == current)) {
                ref = *e;
                changed = true;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* payload = ImGui::AcceptDragDropPayload("vke.entity")) {
            if (const Entity* e = scene.find(*static_cast<const uint32_t*>(payload->Data))) {
                ref = *e;
                changed = true;
            }
        }
        ImGui::EndDragDropTarget();
    }
    return changed;
}
} // namespace

bool EditorGUI::assetField(const char* label, AssetKind kind, bool loaded, std::string& path,
                           std::initializer_list<const char*> builtin) {
    bool changed = false;
    const bool missing = !loaded && !path.empty();
    const std::string name = path.substr(path.find_last_of('/') + 1);
    if (missing) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 128, 128, 255));
    const bool open = ImGui::BeginCombo(label, path.empty() ? "None" : name.c_str());
    if (missing) ImGui::PopStyleColor();
    if (open) {
        if (ImGui::Selectable("None", path.empty())) {
            path.clear();
            changed = true;
        }
        for (const char* name : builtin)
            if (ImGui::Selectable(name, path == name)) {
                path = name;
                changed = true;
            }
        for (const std::string& file : listAssets ? listAssets(kind) : std::vector<std::string>{}) {
            ImGui::PushID(file.c_str());
            if (const Texture* image = kind == AssetKind::Image && preview ? preview(file) : nullptr) {
                ImGui::Image((ImTextureID)image->descriptorSet(), {18, 18});
                ImGui::SameLine();
            }
            if (ImGui::Selectable(file.c_str(), file == path)) {
                path = file;
                changed = true;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    } else if (!path.empty())
        ImGui::SetItemTooltip("%s%s", missing ? "Missing file: " : "", path.c_str());
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* payload = ImGui::GetDragDropPayload(); payload && payload->IsDataType("vke.asset")) {
            const std::string file = static_cast<const char*>(payload->Data);
            if (assetKind(file) == kind && ImGui::AcceptDragDropPayload("vke.asset")) {
                path = file;
                changed = true;
            }
        }
        ImGui::EndDragDropTarget();
    }
    return changed;
}

EditorGUI::EditorGUI(Window& window, Renderer3D& renderer)
    : window_(window), renderer_(renderer) {
    auto& ctx = renderer_.context();

    VkDescriptorPoolSize poolSizes[] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64},
    };
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    poolInfo.maxSets = 64;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = poolSizes;
    VK_CHECK(vkCreateDescriptorPool(ctx.device, &poolInfo, nullptr, &imguiPool_));

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    ImGui::GetStyle().WindowRounding = 4.0f;
    ImGui::GetStyle().FrameRounding = 3.0f;

    ImGui_ImplGlfw_InitForVulkan(window_.handle(), true);

    ImGui_ImplVulkan_InitInfo initInfo{};
    initInfo.Instance = ctx.instance;
    initInfo.PhysicalDevice = ctx.physicalDevice;
    initInfo.Device = ctx.device;
    initInfo.QueueFamily = ctx.graphicsFamily;
    initInfo.Queue = ctx.graphicsQueue;
    initInfo.DescriptorPool = imguiPool_;
    initInfo.RenderPass = renderer_.swapchain().renderPass();
    initInfo.MinImageCount = 2;
    initInfo.ImageCount = renderer_.swapchain().imageCount();
    initInfo.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    ImGui_ImplVulkan_Init(&initInfo);
    ImGui_ImplVulkan_CreateFontsTexture();
}

EditorGUI::~EditorGUI() {
    renderer_.waitIdle();
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    vkDestroyDescriptorPool(renderer_.context().device, imguiPool_, nullptr);
}

void EditorGUI::beginFrame() {
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
}

void EditorGUI::render(VkCommandBuffer cmd) {
    ImGui::Render();
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd);
}

void EditorGUI::buildUI(Application& app) {
    drawMenuBar(app);
    drawHierarchy(app);
    drawInspector(app);
    if (showStats_) drawStats(app);

    if (app.scene().is2D) {
        // Use ImGui deltas after NewFrame so panels consume their own scrolls.
        ImGuiIO& io = ImGui::GetIO();
        auto* camera = flyCamId_ ? app.scene().find(flyCamId_) : app.scene().primaryCamera();
        if (!camera || io.WantCaptureMouse || io.DisplaySize.y <= 0) return;
        auto& size = camera->get<CameraComponent>()->orthoSize;
        size = glm::clamp(size * std::pow(0.9f, io.MouseWheel), 0.05f, 1000.0f);
        if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            const float units = 2.0f * size / io.DisplaySize.y;
            camera->transform().position.x -= io.MouseDelta.x * units;
            camera->transform().position.y += io.MouseDelta.y * units;
        }
    }
}

// ----------------------------------------------------------------- fly camera

void EditorGUI::processInput(Application& app, float dt) {
    if (app.scene().is2D) return;
    Entity* cam = flyCamId_ ? app.scene().find(flyCamId_) : app.scene().primaryCamera();
    if (!cam) return;

    GLFWwindow* win = window_.handle();
    ImGuiIO& io = ImGui::GetIO();
    bool rmb = glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;

    double cx, cy;
    glfwGetCursorPos(win, &cx, &cy);

    if (rmb && (flying_ || !io.WantCaptureMouse)) {
        if (!flying_) {
            flying_ = true;
            glfwSetInputMode(win, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
            lastX_ = cx;
            lastY_ = cy;
        }
        auto& t = cam->transform();
        const float sensitivity = 0.15f;
        t.rotation.y -= static_cast<float>(cx - lastX_) * sensitivity;
        t.rotation.x = glm::clamp(
            t.rotation.x - static_cast<float>(cy - lastY_) * sensitivity, -89.0f, 89.0f);

        float speed = (glfwGetKey(win, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ? 15.0f : 5.0f) * dt;
        glm::vec3 move{0.0f};
        if (glfwGetKey(win, GLFW_KEY_W) == GLFW_PRESS) move += t.forward();
        if (glfwGetKey(win, GLFW_KEY_S) == GLFW_PRESS) move -= t.forward();
        if (glfwGetKey(win, GLFW_KEY_D) == GLFW_PRESS) move += t.right();
        if (glfwGetKey(win, GLFW_KEY_A) == GLFW_PRESS) move -= t.right();
        if (glfwGetKey(win, GLFW_KEY_E) == GLFW_PRESS) move += glm::vec3{0, 1, 0};
        if (glfwGetKey(win, GLFW_KEY_Q) == GLFW_PRESS) move -= glm::vec3{0, 1, 0};
        t.position += move * speed;
    } else if (flying_) {
        flying_ = false;
        glfwSetInputMode(win, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    }

    lastX_ = cx;
    lastY_ = cy;
}

// --------------------------------------------------------------------- panels

void EditorGUI::drawMenuBar(Application& app) {
    if (!ImGui::BeginMainMenuBar()) return;

    if (ImGui::BeginMenu("File")) {
        if (onFileMenu) onFileMenu(app);
        if (ImGui::MenuItem("Quit")) app.close();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Rendering")) {
        bool continuous = app.renderMode() == RenderMode::Continuous;
        if (ImGui::MenuItem("Continuous (game loop)", nullptr, continuous))
            app.setRenderMode(RenderMode::Continuous);
        if (ImGui::MenuItem("On-demand (event-driven)", nullptr, !continuous))
            app.setRenderMode(RenderMode::OnDemand);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        ImGui::MenuItem("Stats", nullptr, &showStats_);
        ImGui::EndMenu();
    }
    if (onMainMenu) onMainMenu(app);
    ImGui::EndMainMenuBar();
}

void EditorGUI::drawHierarchy(Application& app) {
    Scene& scene = app.scene();

    ImGui::SetNextWindowPos({10, 32}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize({270, scriptHost_ ? 455.0f : 480.0f}, ImGuiCond_FirstUseEver);
    ImGui::Begin("Hierarchy");

    if (ImGui::Button("+ Entity")) scene.createEntity();
    ImGui::SameLine();
    if (scene.is2D) {
        if (ImGui::Button("+ Sprite")) {
            auto& e = scene.createEntity("Sprite");
            e.add<SpriteComponent>();
            if (auto* camera = scene.find(flyCamId_))
                e.transform().position = camera->transform().position;
            selected_ = e.id();
        }
    } else {
        if (ImGui::Button("+ Cube")) {
            auto& e = scene.createEntity("Cube");
            e.add<MeshRendererComponent>().mesh = renderer_.primitive(Primitive::Cube);
            selected_ = e.id();
        }
        ImGui::SameLine();
        if (ImGui::Button("+ Sphere")) {
            auto& e = scene.createEntity("Sphere");
            e.add<MeshRendererComponent>().mesh = renderer_.primitive(Primitive::Sphere);
            selected_ = e.id();
        }
        if (ImGui::Button("+ Plane")) {
            auto& e = scene.createEntity("Plane");
            e.add<MeshRendererComponent>().mesh = renderer_.primitive(Primitive::Plane);
            selected_ = e.id();
        }
        ImGui::SameLine();
        if (ImGui::Button("+ Light")) {
            auto& e = scene.createEntity("Light");
            e.transform().position = {0.0f, 3.0f, 0.0f};
            e.add<LightComponent>();
            selected_ = e.id();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("+ Camera")) {
        auto& e = scene.createEntity("Camera");
        e.add<CameraComponent>().primary = (scene.primaryCamera() == nullptr);
        selected_ = e.id();
    }

    ImGui::Separator();

    uint32_t toDelete = 0;
    for (auto& entity : scene.entities()) {
        if (entity->name.rfind("__", 0) == 0) continue; // editor-internal (e.g. editor camera)
        ImGui::PushID(static_cast<int>(entity->id()));
        bool isSelected = entity->id() == selected_;
        if (ImGui::Selectable(entity->name.c_str(), isSelected))
            selected_ = entity->id();
        if (ImGui::BeginPopupContextItem()) {
            if (ImGui::MenuItem("Delete")) toDelete = entity->id();
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    if (toDelete != 0) {
        renderer_.waitIdle(); // mesh buffers may still be referenced by in-flight frames
        scene.destroyEntity(toDelete);
        if (selected_ == toDelete) selected_ = 0;
    }

    ImGui::End();
}

void EditorGUI::drawInspector(Application& app) {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos({io.DisplaySize.x - 330, 32}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize({320, 560}, ImGuiCond_FirstUseEver);
    ImGui::Begin("Inspector");

    Entity* entity = app.scene().find(selected_);
    if (!entity) {
        ImGui::TextDisabled("Select an entity in the Hierarchy.");
        ImGui::End();
        return;
    }

    char nameBuf[128];
    std::snprintf(nameBuf, sizeof(nameBuf), "%s", entity->name.c_str());
    if (ImGui::InputText("Name", nameBuf, sizeof(nameBuf)))
        entity->name = nameBuf;

    // ---- Transform -------------------------------------------------------
    if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
        auto& t = entity->transform();
        if (app.scene().is2D) {
            ImGui::DragFloat2("Position", &t.position.x, 0.05f);
            if (!entity->has<CameraComponent>() || entity->has<SpriteComponent>()) {
                ImGui::DragFloat("Rotation", &t.rotation.z, 0.5f, 0, 0, "%.1f deg");
                ImGui::DragFloat2("Scale", &t.scale.x, 0.05f);
            }
        } else {
            ImGui::DragFloat3("Position", &t.position.x, 0.05f);
            ImGui::DragFloat3("Rotation", &t.rotation.x, 0.5f);
            ImGui::DragFloat3("Scale", &t.scale.x, 0.05f, 0.001f, 1000.0f);
        }
    }

    drawComponentFields(app, *entity);
    ImGui::End();
}

bool EditorGUI::drawComponentFields(Application& app, Entity& target, float labelWidth) {
    Entity* entity = &target;
    bool changed = false;
    // The standalone editor aligns field names with the transform rows.
    // Embedded overlays keep ImGui's standard label placement.
    std::string id;
    auto field = [&](const char* name) -> const char* {
        if (labelWidth == 0) return name;
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", name);
        if (ImGui::CalcTextSize(name).x < labelWidth - 4)
            ImGui::SameLine(labelWidth);
        ImGui::SetNextItemWidth(-1);
        id = std::string("##") + name;
        return id.c_str();
    };
    // Files that fail to load keep their path and are shown as missing.
    auto textureField = [&](std::string& path, std::shared_ptr<Texture>& texture) {
        const bool picked = assetField(field("Texture"), AssetKind::Image, texture != nullptr, path);
        if (picked) {
            texture.reset();
            try {
                if (!path.empty()) texture = renderer_.loadTexture(path);
            } catch (const std::exception& ex) {
                std::fprintf(stderr, "[vke] %s\n", ex.what());
            }
        }
        if (const Texture* image = preview && !path.empty() ? preview(path) : nullptr) {
            if (labelWidth > 0) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth);
            const float largest = static_cast<float>(std::max(image->width(), image->height()));
            ImGui::Image((ImTextureID)image->descriptorSet(),
                         {64 * image->width() / largest, 64 * image->height() / largest});
        }
        return picked;
    };
    auto materialFields = [&](Material& m) {
        bool edited = ImGui::ColorEdit4(field("Albedo"), &m.albedo.x);
        edited |= textureField(m.texturePath, m.texture);
        if (!m.texturePath.empty())
            edited |= ImGui::DragFloat(field("Tiling"), &m.uvScale, .05f, .01f, 1000.f, "%.2f");
        edited |= ImGui::DragFloat(field("Shininess"), &m.shininess, 1.0f, 1.0f, 256.0f);
        edited |= ImGui::DragFloat(field("Specular"), &m.specular, 0.01f, 0.0f, 1.0f);
        return edited;
    };
    if (auto* sprite = entity->get<SpriteComponent>()) {
        bool open = ImGui::CollapsingHeader("Sprite", ImGuiTreeNodeFlags_DefaultOpen);
        bool removed = false;
        if (ImGui::BeginPopupContextItem("##sprite_ctx")) {
            removed = ImGui::MenuItem("Remove Component");
            ImGui::EndPopup();
        }
        if (open && !removed) {
            changed |= ImGui::ColorEdit4(field("Tint"), &sprite->color.x);
            changed |= ImGui::DragInt(field("Layer"), &sprite->layer);
            changed |= textureField(sprite->texturePath, sprite->texture);
        }
        changed |= removed;
        if (removed) entity->remove<SpriteComponent>();
    }

    // ---- MeshRenderer ----------------------------------------------------
    if (auto* mr = entity->get<MeshRendererComponent>()) {
        bool open = ImGui::CollapsingHeader("Mesh Renderer", ImGuiTreeNodeFlags_DefaultOpen);
        bool removed = false;
        if (ImGui::BeginPopupContextItem("##mr_ctx")) {
            if (ImGui::MenuItem("Remove Component")) removed = true;
            ImGui::EndPopup();
        }
        if (open && !removed) {
            const std::string source = mr->mesh ? mr->mesh->source : mr->meshSource;
            constexpr std::pair<const char*, const char*> primitives[] = {
                {"Cube", "primitive:cube"}, {"Sphere", "primitive:sphere"}, {"Plane", "primitive:plane"}};
            std::string mesh = source.starts_with("model:") ? source.substr(6) : "";
            for (auto [name, value] : primitives)
                if (source == value) mesh = name;
            if (assetField(field("Mesh"), AssetKind::Model, mr->mesh != nullptr, mesh, {"Cube", "Sphere", "Plane"})) {
                mr->meshSource = mesh.empty() ? "" : "model:" + mesh;
                for (auto [name, value] : primitives)
                    if (mesh == name) mr->meshSource = value;
                mr->mesh.reset();
                try {
                    if (!mr->meshSource.empty()) mr->mesh = renderer_.loadMesh(mr->meshSource);
                } catch (const std::exception& ex) {
                    std::fprintf(stderr, "[vke] %s\n", ex.what());
                }
                changed = true;
            }
            changed |= materialFields(mr->material);

            const char* views[] = {"Everywhere", "Main view only", "Portal views only"};
            int view = static_cast<int>(mr->visibility);
            if (ImGui::Combo(field("Visible"), &view, views, 3)) {
                mr->visibility = static_cast<Visibility>(view);
                changed = true;
            }
            if (ImGui::BeginCombo(field("Shader"), mr->material.shader.c_str())) {
                for (const auto& name : renderer_.shaderNames()) {
                    if (ImGui::Selectable(name.c_str(), name == mr->material.shader)) {
                        mr->material.shader = name;
                        changed = true;
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::TextDisabled("%u verts / %u indices",
                                mr->mesh ? mr->mesh->vertexCount() : 0,
                                mr->mesh ? mr->mesh->indexCount() : 0);
        }
        changed |= removed;
        if (removed) {
            renderer_.waitIdle();
            entity->remove<MeshRendererComponent>();
        }
    }

    // ---- SkinnedMeshRenderer ---------------------------------------------
    if (auto* smr = entity->get<SkinnedMeshRendererComponent>()) {
        bool open = ImGui::CollapsingHeader("Animated Mesh", ImGuiTreeNodeFlags_DefaultOpen);
        bool removed = false;
        if (ImGui::BeginPopupContextItem("##smr_ctx")) {
            if (ImGui::MenuItem("Remove Component")) removed = true;
            ImGui::EndPopup();
        }
        if (open && !removed) {
            if (assetField(field("Model"), AssetKind::Model, smr->model != nullptr, smr->modelPath)) {
                // Keep the clip if the new model has one with the same name.
                if (smr->model && smr->clip >= 0 && smr->clip < static_cast<int>(smr->model->clips().size()))
                    smr->clipName = smr->model->clips()[smr->clip].name;
                smr->model.reset();
                try {
                    if (!smr->modelPath.empty()) smr->model = renderer_.loadSkinnedModel(smr->modelPath);
                } catch (const std::exception& ex) {
                    std::fprintf(stderr, "[vke] %s\n", ex.what());
                }
                if (smr->model) smr->play(std::max(smr->model->clipIndex(smr->clipName), 0), true);
                changed = true;
            }
            if (smr->model) {
                const auto& clips = smr->model->clips();
                const bool valid = smr->clip >= 0 && smr->clip < static_cast<int>(clips.size());
                if (ImGui::BeginCombo(field("Clip"), valid ? clips[smr->clip].name.c_str() : "Bind pose")) {
                    for (int i = -1; i < static_cast<int>(clips.size()); ++i) {
                        ImGui::PushID(i);
                        if (ImGui::Selectable(i < 0 ? "Bind pose" : clips[i].name.c_str(), i == smr->clip)) {
                            smr->play(i, true);
                            changed = true;
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
            }
            changed |= ImGui::DragFloat(field("Speed"), &smr->speed, .01f, -10.f, 10.f, "%.2f");
            changed |= ImGui::Checkbox(field("Playing"), &smr->playing);
            changed |= ImGui::Checkbox(field("Loop"), &smr->loop);
            changed |= materialFields(smr->material);
        }
        changed |= removed;
        if (removed) {
            renderer_.waitIdle();
            entity->remove<SkinnedMeshRendererComponent>();
        }
    }

    // ---- Light -----------------------------------------------------------
    if (auto* light = entity->get<LightComponent>()) {
        bool open = ImGui::CollapsingHeader("Light", ImGuiTreeNodeFlags_DefaultOpen);
        bool removed = false;
        if (ImGui::BeginPopupContextItem("##light_ctx")) {
            if (ImGui::MenuItem("Remove Component")) removed = true;
            ImGui::EndPopup();
        }
        if (open && !removed) {
            const char* types[] = {"Directional", "Point", "Spot"};
            int type = static_cast<int>(light->type);
            if (ImGui::Combo(field("Type"), &type, types, 3)) {
                light->type = static_cast<LightComponent::Type>(type);
                changed = true;
            }
            changed |= ImGui::ColorEdit3(field("Color"), &light->color.x);
            changed |= ImGui::DragFloat(field("Intensity"), &light->intensity, 0.05f, 0.0f, 50.0f);
            if (light->type != LightComponent::Type::Directional)
                changed |= ImGui::DragFloat(field("Range"), &light->range, 0.1f, 0.1f, 200.0f);
            if (light->type == LightComponent::Type::Spot) {
                changed |= ImGui::DragFloat(field("Inner Angle"), &light->innerAngle, 0.5f, 1.0f, 89.0f);
                changed |= ImGui::DragFloat(field("Outer Angle"), &light->outerAngle, 0.5f, 1.0f, 89.0f);
                light->outerAngle = std::max(light->outerAngle, light->innerAngle);
            }
            if (light->type != LightComponent::Type::Point)
                ImGui::TextDisabled("Direction follows rotation.");
        }
        changed |= removed;
        if (removed) entity->remove<LightComponent>();
    }

    // ---- Camera ----------------------------------------------------------
    if (auto* cam = entity->get<CameraComponent>()) {
        bool open = ImGui::CollapsingHeader("Camera", ImGuiTreeNodeFlags_DefaultOpen);
        bool removed = false;
        if (ImGui::BeginPopupContextItem("##cam_ctx")) {
            if (ImGui::MenuItem("Remove Component")) removed = true;
            ImGui::EndPopup();
        }
        if (open && !removed) {
            if (app.scene().is2D) {
                changed |= ImGui::DragFloat(field("Half height"), &cam->orthoSize, 0.05f, 0.05f, 1000.0f);
            } else {
                changed |= ImGui::SliderFloat(field("FOV"), &cam->fov, 10.0f, 120.0f, "%.0f deg");
                changed |= ImGui::DragFloat(field("Near"), &cam->nearClip, 0.01f, 0.001f, 10.0f);
                changed |= ImGui::DragFloat(field("Far"), &cam->farClip, 1.0f, 1.0f, 10000.0f);
            }
            if (ImGui::Checkbox(field("Primary"), &cam->primary)) {
                changed = true;
                if (scriptHost_ && cam->primary) {
                    app.scene().forEach<CameraComponent>([cam](Entity&, CameraComponent& other) {
                        other.primary = &other == cam;
                    });
                }
            }
        }
        changed |= removed;
        if (removed) entity->remove<CameraComponent>();
    }

    // ---- Portal ------------------------------------------------------------
    if (auto* p = entity->get<PortalComponent>(); p && !app.scene().is2D) {
        if (ImGui::CollapsingHeader("Portal", ImGuiTreeNodeFlags_DefaultOpen)) {
            EntityRef target(p->target);
            if (entityField(field("Leads to"), app.scene(), target)) {
                p->target = target.uuid;
                // Both ways, unless the other one leads elsewhere already.
                if (Entity* other = target.get(app.scene()))
                    if (auto* back = other->get<PortalComponent>(); back && !back->target) back->target = entity->uuid();
                changed = true;
            }
            changed |= ImGui::DragFloat2(field("Size"), &p->size.x, .02f, .1f, 100.f, "%.2f");
            changed |= ImGui::ColorEdit3(field("Rim"), &p->color.x);
            changed |= ImGui::SliderFloat(field("Open"), &p->open, 0.f, 1.f, "%.2f");
            if (ImGui::SmallButton("Remove portal")) {
                entity->remove<PortalComponent>();
                changed = true;
            }
        }
    }

    // ---- Physics -----------------------------------------------------------
    const bool flat = app.scene().is2D;
    auto section = [&](const char* title, auto&& remove, auto&& fields) {
        const bool open = ImGui::CollapsingHeader(title, ImGuiTreeNodeFlags_DefaultOpen);
        bool removed = false;
        ImGui::PushID(title);
        if (ImGui::BeginPopupContextItem("##ctx")) {
            removed = ImGui::MenuItem("Remove Component");
            ImGui::EndPopup();
        }
        if (open && !removed) fields();
        if (removed) remove();
        changed |= removed;
        ImGui::PopID();
    };
    if (auto* c = entity->get<ColliderComponent>())
        section("Collider", [&] { entity->remove<ColliderComponent>(); }, [&] {
            const char* shapes[] = {"Box", flat ? "Circle" : "Sphere"};
            int shape = static_cast<int>(c->shape);
            if (ImGui::Combo(field("Shape"), &shape, shapes, 2)) {
                c->shape = static_cast<ColliderComponent::Shape>(shape);
                changed = true;
            }
            const int axes = flat ? 2 : 3;
            if (c->shape == ColliderComponent::Shape::Box)
                changed |= ImGui::DragScalarN(field("Size"), ImGuiDataType_Float, &c->size.x, axes, .02f, nullptr, nullptr, "%.2f");
            else
                changed |= ImGui::DragFloat(field("Radius"), &c->radius, .01f, .01f, 1000.f, "%.2f");
            changed |= ImGui::DragScalarN(field("Offset"), ImGuiDataType_Float, &c->offset.x, axes, .02f, nullptr, nullptr, "%.2f");
            changed |= ImGui::Checkbox(field("Trigger"), &c->trigger);
            ImGui::SetItemTooltip("Reports what enters it instead of blocking");
            if (!c->trigger) {
                changed |= ImGui::DragFloat(field("Friction"), &c->friction, .01f, 0.f, 2.f, "%.2f");
                changed |= ImGui::DragFloat(field("Bounciness"), &c->bounciness, .01f, 0.f, 1.f, "%.2f");
            }
        });
    if (auto* b = entity->get<RigidBodyComponent>())
        section("Rigid Body", [&] { entity->remove<RigidBodyComponent>(); }, [&] {
            changed |= ImGui::Checkbox(field("Kinematic"), &b->kinematic);
            ImGui::SetItemTooltip("Moves only by its velocity or a script, and pushes others");
            if (!b->kinematic) {
                changed |= ImGui::DragFloat(field("Mass"), &b->mass, .05f, .001f, 100000.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
                changed |= ImGui::DragFloat(field("Gravity"), &b->gravityScale, .02f, -10.f, 10.f, "x %.2f");
                changed |= ImGui::DragFloat(field("Damping"), &b->damping, .02f, 0.f, 100.f, "%.2f");
                if (!flat) changed |= ImGui::Checkbox(field("Upright"), &b->keepUpright);
                if (!flat) ImGui::SetItemTooltip("Portals change its course but do not turn it");
            }
            changed |= ImGui::DragScalarN(field("Velocity"), ImGuiDataType_Float, &b->velocity.x, flat ? 2 : 3, .05f, nullptr, nullptr, "%.2f");
        });

    // ---- Audio -------------------------------------------------------------
    if (auto* a = entity->get<AudioSourceComponent>())
        section("Audio Source", [&] { entity->remove<AudioSourceComponent>(); }, [&] {
            std::error_code ec;
            const bool found = !a->clip.empty() && std::filesystem::exists(renderer_.resolvePath(a->clip), ec);
            changed |= assetField(field("Clip"), AssetKind::Audio, found, a->clip);
            if (found && ImGui::SmallButton("Listen")) app.audio().play(a->clip, a->volume, a->pitch);
            changed |= ImGui::SliderFloat(field("Volume"), &a->volume, 0.f, 1.f, "%.2f");
            changed |= ImGui::DragFloat(field("Pitch"), &a->pitch, .01f, .1f, 4.f, "%.2f");
            changed |= ImGui::Checkbox(field("Loop"), &a->loop);
            changed |= ImGui::Checkbox(field("On start"), &a->playOnStart);
            changed |= ImGui::Checkbox(field("Spatial"), &a->spatial);
            ImGui::SetItemTooltip("Quieter with distance from the camera");
            if (a->spatial) changed |= ImGui::DragFloat(field("Range"), &a->range, .1f, .1f, 1000.f, "%.1f");
        });

    // ---- Scripts -----------------------------------------------------------
    if (scriptHost_) {
        if (auto* sc = entity->get<ScriptComponent>()) {
            int removeIdx = -1;
            for (int i = 0; i < static_cast<int>(sc->slots.size()); ++i) {
                ScriptSlot& slot = sc->slots[i];
                ImGui::PushID(i);
                const std::string label = slot.type + " (Script)";
                bool open = ImGui::CollapsingHeader(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
                if (ImGui::BeginPopupContextItem("##script_ctx")) {
                    if (ImGui::MenuItem("Remove Script")) removeIdx = i;
                    ImGui::EndPopup();
                }
                if (open) {
                    const ScriptClassDesc* desc = scriptHost_->findClass(slot.type);
                    if (slot.instance && desc) {
                        // Widgets write straight into the live script object.
                        char* base = reinterpret_cast<char*>(slot.instance.get());
                        for (size_t p = 0; p < desc->propCount; ++p) {
                            const PropDesc& prop = desc->props[p];
                            void* mem = base + prop.offset;
                            switch (prop.type) {
                                case PropType::Float:
                                    changed |= ImGui::DragFloat(field(prop.name), static_cast<float*>(mem), 0.05f);
                                    break;
                                case PropType::Int:
                                    changed |= ImGui::DragInt(field(prop.name), static_cast<int*>(mem));
                                    break;
                                case PropType::Bool:
                                    changed |= ImGui::Checkbox(field(prop.name), static_cast<bool*>(mem));
                                    break;
                                case PropType::Vec3:
                                    changed |= ImGui::DragFloat3(field(prop.name), static_cast<float*>(mem), 0.05f);
                                    break;
                                case PropType::String:
                                    changed |= ImGui::InputText(field(prop.name), static_cast<std::string*>(mem));
                                    break;
                                case PropType::Entity:
                                    changed |= entityField(field(prop.name), app.scene(), *static_cast<EntityRef*>(mem));
                                    break;
                            }
                        }
                        if (desc->propCount == 0) ImGui::TextDisabled("No properties.");
                    } else {
                        ImGui::TextDisabled(scriptHost_->loaded()
                                                ? "Class missing from script library."
                                                : "Script library not loaded.");
                        for (const auto& [name, value] : slot.props) {
                            std::visit(
                                [&name](const auto& v) {
                                    using T = std::decay_t<decltype(v)>;
                                    if constexpr (std::is_same_v<T, glm::vec3>)
                                        ImGui::Text("%s: (%.3f, %.3f, %.3f)", name.c_str(), v.x, v.y, v.z);
                                    else if constexpr (std::is_same_v<T, std::string>)
                                        ImGui::Text("%s: %s", name.c_str(), v.c_str());
                                    else if constexpr (std::is_same_v<T, EntityRef>)
                                        ImGui::Text("%s: entity", name.c_str());
                                    else if constexpr (std::is_same_v<T, bool>)
                                        ImGui::Text("%s: %s", name.c_str(), v ? "true" : "false");
                                    else if constexpr (std::is_same_v<T, int>)
                                        ImGui::Text("%s: %d", name.c_str(), v);
                                    else
                                        ImGui::Text("%s: %.3f", name.c_str(), static_cast<double>(v));
                                },
                                value);
                        }
                    }
                }
                ImGui::PopID();
            }
            if (removeIdx >= 0) {
                changed = true;
                sc->slots.erase(sc->slots.begin() + removeIdx); // no GPU resources: no waitIdle
                if (sc->slots.empty()) entity->remove<ScriptComponent>();
            }
        }
    }

    // ---- Add component ----------------------------------------------------
    ImGui::Spacing();
    if (ImGui::Button("Add Component", {-1, 0})) ImGui::OpenPopup("##add_component");
    if (ImGui::BeginPopup("##add_component")) {
        if (app.scene().is2D) {
            if (!entity->has<SpriteComponent>() && ImGui::MenuItem("Sprite")) {
                changed = true;
                entity->add<SpriteComponent>();
            }
        } else {
            if (!entity->has<MeshRendererComponent>() && ImGui::MenuItem("Mesh Renderer")) {
                changed = true;
                entity->add<MeshRendererComponent>().mesh = renderer_.primitive(Primitive::Cube);
            }
            if (!entity->has<SkinnedMeshRendererComponent>() && ImGui::MenuItem("Animated Mesh")) {
                changed = true;
                entity->add<SkinnedMeshRendererComponent>().material.shader = "skinned";
            }
            if (!entity->has<PortalComponent>() && ImGui::MenuItem("Portal")) {
                changed = true;
                entity->add<PortalComponent>();
            }
            if (!entity->has<LightComponent>() && ImGui::MenuItem("Light")) {
                changed = true;
                entity->add<LightComponent>();
            }
        }
        if (!entity->has<CameraComponent>() && ImGui::MenuItem("Camera")) {
            changed = true;
            entity->add<CameraComponent>().primary = scriptHost_ && app.scene().primaryCamera() == nullptr;
        }
        if (!entity->has<ColliderComponent>() && ImGui::MenuItem("Collider")) {
            changed = true;
            auto& c = entity->add<ColliderComponent>();
            // Start with the size of what the entity looks like.
            const auto* mr = entity->get<MeshRendererComponent>();
            const auto* smr = entity->get<SkinnedMeshRendererComponent>();
            if ((mr && mr->mesh) || (smr && smr->model)) {
                const glm::vec3 lo = mr && mr->mesh ? mr->mesh->boundsMin() : smr->model->boundsMin();
                const glm::vec3 hi = mr && mr->mesh ? mr->mesh->boundsMax() : smr->model->boundsMax();
                c.size = glm::max(hi - lo, glm::vec3(.05f));
                c.offset = (lo + hi) * .5f;
                if (hi.y - lo.y < .05f) c.offset.y -= .025f; // the top stays level with a flat mesh
            }
            if (mr && mr->mesh && mr->mesh->source == "primitive:sphere") c.shape = ColliderComponent::Shape::Sphere;
        }
        if (!entity->has<RigidBodyComponent>() && ImGui::MenuItem("Rigid Body")) {
            changed = true;
            entity->add<RigidBodyComponent>();
        }
        if (!entity->has<AudioSourceComponent>() && ImGui::MenuItem("Audio Source")) {
            changed = true;
            entity->add<AudioSourceComponent>();
        }
        if (scriptHost_ && scriptHost_->loaded()) {
            const auto classes = scriptHost_->classes();
            if (!classes.empty() && ImGui::BeginMenu("Script")) {
                for (const ScriptClassDesc* desc : classes) {
                    if (ImGui::MenuItem(desc->name)) {
                        auto* sc = entity->get<ScriptComponent>();
                        if (!sc) sc = &entity->add<ScriptComponent>();
                        ScriptSlot slot;
                        slot.type = desc->name;
                        sc->slots.push_back(std::move(slot));
                        changed = true;
                        scriptHost_->instantiateSlot(*entity, sc->slots.back());
                    }
                }
                ImGui::EndMenu();
            }
        }
        ImGui::EndPopup();
    }

    return changed;
}

void EditorGUI::drawStats(Application& app) {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos({10, scriptHost_ ? 495.0f : io.DisplaySize.y - 110}, ImGuiCond_FirstUseEver);
    ImGui::Begin("Stats", &showStats_,
                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::Text("%.1f FPS (%.2f ms)", io.Framerate, 1000.0f / io.Framerate);
    ImGui::Text("Entities: %zu", app.scene().entities().size());
    ImGui::Text("Mode: %s", app.renderMode() == RenderMode::Continuous
                                ? "Continuous"
                                : "On-demand (event-driven)");
    ImGui::TextDisabled(app.scene().is2D ? "Right drag to pan, scroll to zoom"
                                         : "RMB + WASD/QE to fly");
    ImGui::End();
}

} // namespace vke
