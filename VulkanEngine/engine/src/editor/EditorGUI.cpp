#include "vke/EditorGUI.hpp"

#include "../serial/ComponentFields.hpp"
#include "vke/GameInspector.hpp"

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
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string_view>
#include <type_traits>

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
    initInfo.MSAASamples = SCENE_SAMPLES;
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
    if (bool on = entity->activeSelf(); ImGui::Checkbox("Active", &on)) entity->setActive(on);

    // ---- Transform -------------------------------------------------------
    if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
        auto& t = entity->transform();
        fields::each(t, [&](const fields::Field& f, glm::vec3& v) {
            if (app.scene().is2D) {
                if (&v != &t.position && entity->has<CameraComponent>() && !entity->has<SpriteComponent>()) return;
                if (&v == &t.rotation) ImGui::DragFloat(f.label, &v.z, f.step, 0, 0, "%.1f deg");
                else ImGui::DragFloat2(f.label, &v.x, f.step);
            } else if (&v == &t.scale) ImGui::DragFloat3(f.label, &v.x, f.step, .001f, 1000.f);
            else ImGui::DragFloat3(f.label, &v.x, f.step);
        });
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
    auto textureField = [&](std::string& path, std::shared_ptr<Texture>& texture, bool ui = false) {
        const bool picked = assetField(field("Texture"), AssetKind::Image, texture != nullptr, path);
        if (picked) {
            renderer_.waitIdle();
            texture.reset();
            try {
                if (!path.empty()) texture = ui ? renderer_.loadUITexture(path) : renderer_.loadTexture(path);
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
    const bool flat = app.scene().is2D;
    // Options of 2D lights are of no use before there is one.
    auto lights = [&] {
        bool any = false;
        app.scene().forAll<LightComponent>([&](Entity&, LightComponent&) { any = true; });
        return any;
    };
    // The field table also drives file conversion and validation. Only
    // controls needing other engine objects are implemented below by hand.
    auto ordinary = [&]<class C>(C& c) {
        fields::each(c, [&]<class T>(const fields::Field& f, T& value) {
            using fields::Widget;
            const std::string_view key = f.key;
            bool visible = f.visible;
            if constexpr (std::is_same_v<C, LightComponent>)
                if (flat && key == "shadows") visible = c.type != LightComponent::Type::Directional;
            if constexpr (std::is_same_v<C, SpriteComponent>)
                if (key == "lit" || key == "castShadows") visible = lights();
            if constexpr (std::is_same_v<C, TilemapComponent>)
                if (key == "lit") visible = lights();
            if (f.widget == Widget::Custom || !visible) return;
            if constexpr (std::is_same_v<C, CameraComponent>)
                if (flat != (key == "orthoSize")) return;
            if constexpr (std::is_same_v<C, RigidBodyComponent>)
                if (flat && key == "keepUpright") return;
            const char* label = field(f.label);
            constexpr auto clamp = ImGuiSliderFlags_AlwaysClamp;
            if constexpr (std::is_enum_v<T> || std::is_same_v<T, std::string>) {
                if (f.choices.empty()) {
                    if constexpr (std::is_same_v<T, std::string>) changed |= ImGui::InputText(label, &value);
                } else {
                    auto selected = [&](size_t i) {
                        if constexpr (std::is_enum_v<T>) return static_cast<size_t>(value) == i;
                        else return value == f.choices[i];
                    };
                    auto title = [&](size_t i) {
                        std::string text = f.choices[i];
                        if (flat && text == "sphere") return std::string("Circle");
                        if (text == "mainView") return std::string("Main view only");
                        if (text == "portalViews") return std::string("Portal views only");
                        if (!text.empty()) text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
                        return text;
                    };
                    std::string current = "Unknown";
                    for (size_t i = 0; i < f.choices.size(); ++i)
                        if (selected(i)) current = title(i);
                    if (ImGui::BeginCombo(label, current.c_str())) {
                        for (size_t i = 0; i < f.choices.size(); ++i)
                            if (ImGui::Selectable(title(i).c_str(), selected(i))) {
                                if constexpr (std::is_enum_v<T>) value = static_cast<T>(i);
                                else value = f.choices[i];
                                changed = true;
                            }
                        ImGui::EndCombo();
                    }
                }
            } else if constexpr (std::is_same_v<T, float>) {
                if (f.widget == Widget::Slider)
                    changed |= ImGui::SliderFloat(label, &value, f.min, f.max, "%.2f", clamp);
                else changed |= ImGui::DragFloat(label, &value, f.step, f.min, f.max, "%.3f", clamp);
            } else if constexpr (std::is_same_v<T, int>) {
                const int lo = f.min == -fields::unlimited ? 0 : static_cast<int>(f.min);
                const int hi = f.max == fields::unlimited ? 0 : static_cast<int>(f.max);
                changed |= ImGui::DragInt(label, &value, 1, lo, hi, "%d", clamp);
            } else if constexpr (std::is_same_v<T, bool>) {
                changed |= ImGui::Checkbox(label, &value);
            } else if constexpr (std::is_same_v<T, uint64_t>) {
                EntityRef link(value);
                if (entityField(label, app.scene(), link)) {
                    value = link.uuid;
                    changed = true;
                }
            } else if constexpr (std::is_same_v<T, glm::vec2> || std::is_same_v<T, glm::vec3> ||
                                 std::is_same_v<T, glm::vec4>) {
                if (f.widget == Widget::Color && value.length() == 4) changed |= ImGui::ColorEdit4(label, &value.x);
                else if (f.widget == Widget::Color && value.length() == 3) changed |= ImGui::ColorEdit3(label, &value.x);
                else {
                    const int axes = flat && value.length() == 3 ? 2 : value.length();
                    changed |= ImGui::DragScalarN(label, ImGuiDataType_Float, &value.x, axes,
                                                   f.step, &f.min, &f.max, "%.2f", clamp);
                }
            }
            ImGui::SetItemTooltip("%s", f.description);
        });
    };
    auto materialFields = [&](Material& m) {
        ordinary(m);
        changed |= textureField(m.texturePath, m.texture);
    };
    fields::components([&]<class C>(const char* key, const char* title, const char*) {
        if constexpr (!std::is_same_v<C, Transform>) {
            auto* c = entity->get<C>();
            if (!c) return;
            const bool open = ImGui::CollapsingHeader(title, ImGuiTreeNodeFlags_DefaultOpen);
            ImGui::PushID(key);
            bool remove = false;
            if (ImGui::BeginPopupContextItem("##ctx")) {
                remove = ImGui::MenuItem("Remove Component");
                ImGui::EndPopup();
            }
            if (remove) {
                renderer_.waitIdle();
                entity->remove<C>();
                changed = true;
            } else if (open) {
                if constexpr (std::is_same_v<C, MeshRendererComponent>) {
                    auto* mr = c;
                    auto meshField = [&](auto& m, const char* label) {
                        const std::string source = m.mesh ? m.mesh->source : m.meshSource;
                        constexpr std::pair<const char*, const char*> primitives[] = {
                            {"Cube", "primitive:cube"}, {"Sphere", "primitive:sphere"}, {"Plane", "primitive:plane"}};
                        std::string mesh = source.starts_with("model:") ? source.substr(6) : "";
                        for (auto [name, value] : primitives)
                            if (source == value) mesh = name;
                        if (assetField(field(label), AssetKind::Model, m.mesh != nullptr, mesh, {"Cube", "Sphere", "Plane"})) {
                            m.meshSource = mesh.empty() ? "" : "model:" + mesh;
                            for (auto [name, value] : primitives)
                                if (mesh == name) m.meshSource = value;
                            renderer_.waitIdle();
                            m.mesh.reset();
                            try {
                                if (!m.meshSource.empty()) m.mesh = renderer_.loadMesh(m.meshSource);
                            } catch (const std::exception& ex) {
                                std::fprintf(stderr, "[vke] %s\n", ex.what());
                            }
                            changed = true;
                        }
                    };
                    meshField(*mr, "Mesh");
                    if (ImGui::TreeNode("Levels of detail")) {
                        for (auto it = mr->lods.begin(); it != mr->lods.end();) {
                            ImGui::PushID(int(it - mr->lods.begin()));
                            changed |= ImGui::DragFloat(field("Distance"), &it->distance, .1f, .001f, 1e7f);
                            meshField(*it, "Mesh");
                            if (ImGui::SmallButton("Remove level")) {
                                renderer_.waitIdle();
                                it = mr->lods.erase(it);
                                changed = true;
                            } else ++it;
                            ImGui::PopID();
                        }
                        if (ImGui::SmallButton("Add level")) {
                            const float distance = mr->lods.empty() ? 10 : mr->lods.back().distance * 2;
                            mr->lods.push_back({distance, mr->mesh ? mr->mesh->source : mr->meshSource, mr->mesh});
                            changed = true;
                        }
                        ImGui::TreePop();
                    }
                    materialFields(mr->material);
                    ordinary(*mr);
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
                } else if constexpr (std::is_same_v<C, SkinnedMeshRendererComponent>) {
                    auto* smr = c;
                    if (assetField(field("Model"), AssetKind::Model, smr->model != nullptr, smr->modelPath)) {
                        // Keep the clip if the new model has one with the same name.
                        if (smr->model && smr->clip >= 0 && smr->clip < static_cast<int>(smr->model->clips().size()))
                            smr->clipName = smr->model->clips()[smr->clip].name;
                        renderer_.waitIdle();
                        smr->model.reset();
                        try {
                            if (!smr->modelPath.empty()) smr->model = renderer_.loadSkinnedModel(smr->modelPath);
                        } catch (const std::exception& ex) {
                            std::fprintf(stderr, "[vke] %s\n", ex.what());
                        }
                        if (smr->model) {
                            smr->play(std::max(smr->model->clipIndex(smr->clipName), 0), true);
                            if (!smr->model->clips().empty()) smr->clipName = smr->model->clips()[smr->clip].name;
                        }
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
                                    smr->clipName = i < 0 ? "" : clips[i].name;
                                    changed = true;
                                }
                                ImGui::PopID();
                            }
                            ImGui::EndCombo();
                        }
                    }
                    ordinary(*smr);
                    if (ImGui::TreeNode("Bone offsets")) {
                        if (smr->model && ImGui::BeginCombo(field("Add bone"), "Select a joint")) {
                            for (const auto& name : smr->model->jointNames())
                                if (!name.empty() && !smr->bones.contains(name) && ImGui::Selectable(name.c_str()))
                                    changed |= smr->bones.try_emplace(name).second;
                            ImGui::EndCombo();
                        }
                        for (auto it = smr->bones.begin(); it != smr->bones.end();) {
                            ImGui::PushID(it->first.c_str());
                            ImGui::TextUnformatted(it->first.c_str());
                            ImGui::SameLine();
                            const bool remove = ImGui::SmallButton("Remove");
                            if (!smr->model || smr->model->jointIndex(it->first) < 0)
                                ImGui::TextDisabled("Missing bone");
                            ordinary(it->second);
                            ImGui::PopID();
                            if (remove) {
                                it = smr->bones.erase(it);
                                changed = true;
                            } else ++it;
                        }
                        ImGui::TreePop();
                    }
                    if (ImGui::TreeNode("States")) {
                        if (ImGui::BeginCombo(field("Start in"), smr->state.empty() ? "None" : smr->state.c_str())) {
                            if (ImGui::Selectable("None", smr->state.empty())) smr->state.clear(), smr->current.clear(), changed = true;
                            for (const auto& [name, _] : smr->states)
                                if (ImGui::Selectable(name.c_str(), name == smr->state)) smr->state = name, changed = true;
                            ImGui::EndCombo();
                        }
                        std::string removed;
                        for (auto& [name, entry] : smr->states) {
                            if (!ImGui::TreeNode(name.c_str())) continue;
                            ordinary(entry);
                            if (ImGui::SmallButton("Remove state")) removed = name;
                            ImGui::TreePop();
                        }
                        if (!removed.empty()) smr->states.erase(removed), changed = true;
                        static std::string added; // not a property until Enter is pressed
                        if (ImGui::InputTextWithHint(field("Add"), "name, then Enter", &added, ImGuiInputTextFlags_EnterReturnsTrue) &&
                            !added.empty()) {
                            changed |= smr->states.try_emplace(added).second;
                            added.clear();
                        }
                        ImGui::TreePop();
                    }
                    materialFields(smr->material);
                } else if constexpr (std::is_same_v<C, BoneAttachmentComponent>) {
                    const auto* rig = entity->parent() ? entity->parent()->get<SkinnedMeshRendererComponent>() : nullptr;
                    if (ImGui::BeginCombo(field("Bone"), c->bone.empty() ? "None" : c->bone.c_str())) {
                        for (const auto& name : rig && rig->model ? rig->model->jointNames() : std::vector<std::string>{})
                            if (!name.empty() && ImGui::Selectable(name.c_str(), name == c->bone)) c->bone = name, changed = true;
                        ImGui::EndCombo();
                    }
                    if (!rig) ImGui::TextDisabled("Make this a child of an animated model.");
                    else if (rig->model && !c->bone.empty() && rig->model->jointIndex(c->bone) < 0) ImGui::TextDisabled("Missing bone");
                    else ImGui::TextDisabled("The transform is relative to the bone.");
                } else if constexpr (std::is_same_v<C, PortalComponent>) {
                    auto* p = c;
                    EntityRef target(p->target);
                    if (entityField(field("Leads to"), app.scene(), target)) {
                        p->target = target.uuid;
                        // Both ways, unless the other one leads elsewhere already.
                        if (Entity* other = target.get(app.scene()))
                            if (auto* back = other->get<PortalComponent>(); back && !back->target) back->target = entity->uuid();
                        changed = true;
                    }
                    ordinary(*c);
                } else {
                    if constexpr (std::is_same_v<C, AudioSourceComponent>) {
                        std::error_code ec;
                        const bool found = !c->clip.empty() && std::filesystem::exists(renderer_.resolvePath(c->clip), ec);
                        changed |= assetField(field("Clip"), AssetKind::Audio, found, c->clip);
                        if (found && ImGui::SmallButton("Listen")) app.audio().play(c->clip, c->volume, c->pitch);
                    }
                    ordinary(*c);
                    if constexpr (std::is_same_v<C, CameraComponent>) {
                        if (ImGui::Checkbox(field("Primary"), &c->primary)) {
                            changed = true;
                            if (scriptHost_ && c->primary)
                                app.scene().forAll<CameraComponent>([&](Entity&, CameraComponent& other) {
                                    other.primary = &other == c;
                                });
                        }
                    } else if constexpr (std::is_same_v<C, LightComponent>) {
                        if (c->type == LightComponent::Type::Spot && c->outerAngle < c->innerAngle)
                            ImGui::TextDisabled("Outer angle must cover the inner angle.");
                        if (flat && c->type == LightComponent::Type::Directional) ImGui::TextDisabled("Shines evenly on the whole scene.");
                        else if (c->type != LightComponent::Type::Point) ImGui::TextDisabled("Direction follows rotation.");
                    } else if constexpr (std::is_same_v<C, SpriteComponent> || std::is_same_v<C, UIComponent>) {
                        if constexpr (std::is_same_v<C, UIComponent>) {
                            if (c->kind == "image") changed |= textureField(c->texturePath, c->texture, true);
                        } else changed |= textureField(c->texturePath, c->texture, false);
                    } else if constexpr (std::is_same_v<C, SpriteAnimationComponent>) {
                        changed |= drawAnimationInspector(*c);
                    } else if constexpr (std::is_same_v<C, TilemapComponent>) {
                        TilePictures pictures;
                        pictures.preview = preview;
                        pictures.choose = [&](Tile& tile) {
                            if (!assetField("Picture", AssetKind::Image, tile.texture != nullptr, tile.texturePath)) return false;
                            renderer_.waitIdle();
                            tile.texture.reset();
                            try {
                                if (!tile.texturePath.empty()) tile.texture = renderer_.loadTexture(tile.texturePath);
                            } catch (const std::exception& ex) {
                                std::fprintf(stderr, "[vke] %s\n", ex.what());
                            }
                            return true;
                        };
                        changed |= drawTilemapInspector(*c, pictures);
                    }
                }
            }
            ImGui::PopID();
        }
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
            if (!entity->has<SpriteAnimationComponent>() && ImGui::MenuItem("Sprite Animation")) {
                changed = true;
                if (!entity->has<SpriteComponent>()) entity->add<SpriteComponent>();
                entity->add<SpriteAnimationComponent>();
            }
            if (!entity->has<TilemapComponent>() && ImGui::MenuItem("Tilemap")) {
                changed = true;
                entity->add<TilemapComponent>();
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
            if (entity->parent() && entity->parent()->has<SkinnedMeshRendererComponent>() && !entity->has<BoneAttachmentComponent>() &&
                ImGui::MenuItem("Bone Attachment")) {
                changed = true;
                entity->add<BoneAttachmentComponent>();
            }
            if (!entity->has<PortalComponent>() && ImGui::MenuItem("Portal")) {
                changed = true;
                entity->add<PortalComponent>();
            }
            if (!entity->has<LevelHintComponent>() && ImGui::MenuItem("Level Hint")) {
                changed = true;
                entity->add<LevelHintComponent>();
            }
        }
        if (!entity->has<LightComponent>() && ImGui::MenuItem("Light")) {
            changed = true;
            entity->add<LightComponent>();
        }
        if (!entity->has<CameraComponent>() && ImGui::MenuItem("Camera")) {
            changed = true;
            entity->add<CameraComponent>().primary = scriptHost_ && app.scene().primaryCamera() == nullptr;
        }
        if (entity->has<CameraComponent>() && !entity->has<CameraFollowComponent>() && ImGui::MenuItem("Camera Follow")) {
            changed = true;
            entity->add<CameraFollowComponent>();
        }
        if (!entity->has<UIComponent>() && ImGui::MenuItem("Game UI")) {
            changed = true;
            entity->add<UIComponent>();
        }
        if (!entity->has<ParticleEmitterComponent>() && ImGui::MenuItem("Particles")) {
            changed = true;
            entity->add<ParticleEmitterComponent>();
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
        if (!entity->has<CharacterComponent>() && ImGui::MenuItem("Character")) {
            changed = true;
            entity->add<CharacterComponent>();
        }
        if (!entity->has<NavAgentComponent>() && ImGui::MenuItem("Nav Agent")) {
            changed = true;
            entity->add<NavAgentComponent>();
        }
        if (!entity->has<AudioSourceComponent>() && ImGui::MenuItem("Audio Source")) {
            changed = true;
            entity->add<AudioSourceComponent>();
        }
        if (!entity->has<NetworkComponent>() && ImGui::MenuItem("Network")) {
            changed = true;
            entity->add<NetworkComponent>();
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
