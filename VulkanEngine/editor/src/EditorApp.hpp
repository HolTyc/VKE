#pragma once

#include "AssetBrowser.hpp"
#include "FileDialog.hpp"
#include "Project.hpp"
#include "SceneHistory.hpp"
#include "Viewport.hpp"

#include <vke/vke.hpp>
#include <vke/ScriptHost.hpp>

#include <filesystem>
#include <string>
#include <vector>

class EditorApp : public vke::Application {
public:
    explicit EditorApp(const vke::AppConfig& config)
        : vke::Application(config), scripts_(this) {}

    ~EditorApp() override { scripts_.unload(scene()); }
    void setStartupProject(std::filesystem::path dir) { startupProject_ = std::move(dir); }

protected:
    void onStart() override;
    void onUpdate(float dt) override;
    void onGui() override;
    void onSceneRendered() override;

private:
    enum class State { NoProject, Edit, Play };
    enum class Action { None, NewProject, OpenProject, OpenScene, Quit };
    enum class Bottom { Hidden, Project, Console };

    void request(Action action, std::filesystem::path path = {});
    void proceed();
    void newProject(const std::filesystem::path& dir, const std::string& name,
                    const std::filesystem::path& templateDir);
    void openProject(const std::filesystem::path& dir);
    void openScene(const std::filesystem::path& relPath);
    void addAssetToScene(const std::filesystem::path& relPath);
    bool saveScene();
    void enterPlay();
    void stopPlay();
    void reloadScripts();

    void createEditorCamera();
    void rememberView();
    void log(const std::string& text);
    void error(const std::string& text);

    std::string capture();
    void beginEditing();
    bool dirty() const { return editing_ || history_.dirty(); }
    void commitEdit();
    void restoreEdit(bool redo);
    int selectionIndex();
    void selectIndex(int index);
    void frameSelection();
    void duplicateSelection();
    void deleteSelection();
    void drawCreateMenu();
    void drawSelectionMenu();

    void drawNoProjectWindow();
    void loadRecentProjects();
    void rememberProject();
    void selectDimension(bool is2D);
    void drawProjectDialogs();
    void drawWorkspace();
    void drawToolbar();
    void drawHierarchy();
    void drawInspector();
    void drawConsole();
    void drawStatus();
    void shortcuts();

    State state_ = State::NoProject;
    Project project_;
    vke::ScriptHost scripts_;
    std::filesystem::path currentScene_;
    std::filesystem::path startupProject_;
    std::vector<std::filesystem::path> recent_;

    SceneHistory history_;
    uint32_t selected_ = 0, inspected_ = 0;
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

    std::vector<std::string> console_;
    bool consoleToBottom_ = false;
    std::string errorMessage_;

    bool requestNewPopup_ = false, requestOpenPopup_ = false;
    DirBrowser browser_;
    std::string newProjectName_ = "MyGame";
    std::vector<ProjectTemplate> templates_;
    int templateIdx_ = -1;
    bool newProject2D_ = false;
};
