#pragma once

#include "AssetBrowser.hpp"
#include "ArtReview.hpp"
#include "FileDialog.hpp"
#include "Project.hpp"
#include "SceneHistory.hpp"
#include "Console.hpp"
#include "ExternalEditor.hpp"
#include "Package.hpp"
#include "Thumbnails.hpp"
#include "Viewport.hpp"

#include <vke/vke.hpp>
#include <vke/SceneSerializer.hpp>
#include <vke/ScriptHost.hpp>
#include <vke/Assets.hpp>
#include <vke/Tasks.hpp>

#include <filesystem>
#include <functional>
#include <future>
#include <string>
#include <unordered_set>
#include <vector>

class EditorApp : public vke::Application {
public:
    explicit EditorApp(const vke::AppConfig& config)
        : vke::Application(config), scripts_(this) {}

    ~EditorApp() override {
        scripts_.unload(scene());
        vke::setTraceSink({});
    }
    void setStartupProject(std::filesystem::path dir) { startupProject_ = std::move(dir); }

    void close() override;

protected:
    void onStart() override;
    void onUpdate(float dt) override;
    void onGui() override;
    void onSceneRendered() override;
    float idlePollSeconds() const override;

private:
    friend struct EditorDriver; // tests/EditorDriver.hpp
    enum class State { NoProject, Edit, Play };
    enum class Action { None, NewProject, OpenProject, OpenScene, Quit };
    enum class Bottom { Hidden, Project, Console, Activity };

    void request(Action action, std::filesystem::path path = {});
    void proceed();
    void newProject(const std::filesystem::path& dir, const std::string& name,
                    const std::filesystem::path& templateDir);
    void openProject(const std::filesystem::path& dir);
    void openScene(const std::filesystem::path& relPath);
    bool saveScene();
    void enterPlay();
    void stopPlay();
    void reloadScripts(); // in the background, see finishBuild()
    void watchScripts(float dt);
    void finishBuild();
    void package();
    void finishPackage();
    void setPlayPaused(bool paused);
    void drawPlayControls();

    void createEditorCamera();
    void rememberView();
    void log(const std::string& text, Console::Level level = Console::Level::Info);
    void error(const std::string& text);

    vke::SceneSerializer serializer();
    std::string capture();
    // Loads JSON into the open scene, keeping the editor camera. The one path
    // for undo, Stop, recovery and prefab changes.
    bool replaceScene(const std::string& json, const std::vector<uint64_t>& selection);
    void beginEditing();
    bool dirty() const { return editing_ || history_.dirty(); }
    void commitEdit();
    void restoreEdit(bool redo);
    std::vector<uint64_t> selectedUuids();
    void select(uint32_t id);
    void frameSelection();
    void copySelection();
    void paste(const std::string& json, const char* suffix);
    void duplicateSelection();
    void deleteSelection();
    void switchSelection(bool on);
    void reparentSelection(vke::Entity* parent);
    void drawCreateMenu(uint32_t parent = 0);
    void drawSelectionMenu();

    // Reads prefab files again so instances pick up changes.
    void refreshPrefabs();
    bool hasPrefabs();
    void createPrefab();
    uint32_t instantiatePrefab(const std::filesystem::path& relPath);
    void drawPrefabFields(vke::Entity& entity);

    // Creates an entity from a file, or applies an image to the mesh below.
    void addAsset(const std::filesystem::path& relPath, const glm::vec3* position);
    void dropAsset(const std::filesystem::path& relPath, glm::vec2 screen);
    void renameAsset(const std::filesystem::path& from, const std::filesystem::path& to);
    std::vector<std::filesystem::path> usersOf(const std::filesystem::path& relPath);
    bool assetExists(const std::string& path);
    bool editingPrefab() const { return currentScene_.extension() == ".prefab"; }

    void saveRecovery();
    void offerRecovery();

    void drawNoProjectWindow();
    void loadRecentProjects();
    void rememberProject();
    void selectDimension(bool is2D);
    void drawProjectDialogs();
    void drawProjectSettings();
    void drawWorkspace();
    void drawToolbar();
    void drawHierarchy();
    void drawHierarchyRow(vke::Entity& entity, int depth, bool tree);
    void drawInspector();
    void drawConsole();
    void drawActivity();
    void drawStatus();
    void shortcuts();

    // Changes to the open scene are checked again synchronously on Save.
    void beginActivity(std::string text);
    void watchProject(float dt, bool force = false);
    bool syncScene();
    void publishState();
    void checkProject();
    void loadShaders();
    void acknowledgeFiles(const std::vector<std::filesystem::path>& files);
    void setSelectedLocks(bool locked);
    void showEntities(const nlohmann::json& items);
    bool selectedLocked();

    State state_ = State::NoProject;
    Project project_;
    void previewFilter(bool enabled) {
        previewFilter_ = enabled;
        renderer().setPostProcessEnabled(filterReady_ && previewFilter_);
        requestRedraw();
    }
    bool filterReady_ = false, previewFilter_ = false;
    float previewTime_ = 0;
    vke::ScriptHost scripts_;
    vke::GameRuntime runtime_{*this, scripts_};
    std::filesystem::path currentScene_;
    std::filesystem::path startupProject_;
    std::vector<std::filesystem::path> recent_;

    SceneHistory history_;
    ArtReview artReview_;
    vke::tasks::Session session_;
    float projectWatchIn_ = 0;
    std::string disk_, settingsDisk_, lastWatchError_, noteText_;
    nlohmann::json versions_, activity_, directions_, conflicts_, showAfterOpen_;
    bool notesTab_ = false, focusNote_ = false, pinPosition_ = false;
    std::vector<std::string> registeredShaders_;
    bool stopRequested_ = false; // by the game
    std::unique_ptr<Thumbnails> thumbnails_;
    Selection selection_;
    uint32_t inspected_ = 0;
    std::vector<uint32_t> rows_, lastRows_; // hierarchy order, for Shift-click
    std::unordered_set<uint64_t> collapsed_;
    bool dropped_ = false; // an entity was dropped on dropParent_ (0 = top level)
    uint32_t dropParent_ = 0;
    std::string clipboard_;
    bool openSettings_ = false;
    struct InputRow {
        std::string name, positive, negative;
    };
    std::vector<InputRow> inputRows_; // project settings while they are edited
    glm::vec3 gravity_{};
    std::string recovered_; // unsaved changes found on disk, waiting for a decision
    float recoveryIn_ = 0; // seconds until the next recovery copy, 0 = nothing to do
    bool editing_ = false, rename_ = false, reveal_ = false;
    bool assetFocus_ = false, showStats_ = true;
    std::string filter_;
    Action pending_ = Action::None;
    std::filesystem::path pendingPath_;
    bool confirm_ = false;

    AssetBrowser assets_;
    Bottom bottom_ = Bottom::Project;
    float leftWidth_ = 256, rightWidth_ = 340, bottomHeight_ = 206;
    Viewport viewport_;

    std::string snapshot_;
    uint32_t editorCamId_ = 0;
    float editorOrthoSize_ = 5.0f;
    glm::vec3 editorCamPos_{}, editorCamRot_{};
    vke::RenderMode editMode_ = vke::RenderMode::Continuous;

    Console console_;
    size_t scriptStamp_ = 0;   // the sources of the last build
    float watchIn_ = 0;        // seconds until the next look at the sources
    bool playWhenBuilt_ = false, buildFailed_ = false;
    std::future<PackageResult> packaging_;
    bool playPaused_ = false, stepOnce_ = false, resumeCapture_ = false;
    glm::ivec2 gameSize_{};
    bool gameFullscreen_ = false;
    std::function<void(const std::filesystem::path&, int)> openFile_ = openInEditor;
    bool consoleToBottom_ = false;
    std::string errorMessage_;

    bool requestNewPopup_ = false, requestOpenPopup_ = false;
    DirBrowser browser_;
    std::string newProjectName_ = "MyGame";
    std::vector<ProjectTemplate> templates_;
    int templateIdx_ = -1;
    bool newProject2D_ = false;
};
