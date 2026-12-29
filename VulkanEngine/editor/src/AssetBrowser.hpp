#pragma once

// Unity-style "Project" panel: a window docked to the bottom of the screen by
// default that browses the open project's folder. Left pane is a folder tree,
// right pane shows the current folder as an icon grid (a list at small icon
// sizes) with search, create/rename/delete and double-click to open. File
// operations act on disk immediately; anything that touches the running
// editor (opening scenes, spawning models, recompiling scripts) is delegated
// to the host app through the callbacks below.

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace vke {
class Texture;
}

class AssetBrowser {
public:
    // Host hooks, all optional. Paths handed out are project-relative.
    std::function<void(const std::filesystem::path&)> onOpenScene; // .scene double-click
    std::function<void(const std::filesystem::path&)> onAddAsset;  // model or sprite "Add to Scene"
    std::function<void(const std::filesystem::path&, const std::filesystem::path&)>
        onFileRenamed;                          // old rel -> new rel
    std::function<void()> onScriptsChanged;     // something under scripts/ changed
    std::function<void(const std::string&)> onLog;
    // Scenes and prefabs that would lose something if this file went away.
    std::function<std::vector<std::filesystem::path>(const std::filesystem::path&)> usersOf;
    std::function<const vke::Texture*(const std::filesystem::path&)> thumbnail; // absolute path

    // (Re)points the browser at a project folder; call when a project opens.
    void open(const std::filesystem::path& projectDir, std::string projectName, bool is2D);

    // Draws the "Project" window. Call once per frame while a project is open
    // in edit mode; does nothing before open().
    void draw();

private:
    friend struct EditorDriver; // tests/EditorDriver.hpp
    bool is2D_ = false;
    struct Entry {
        std::filesystem::path path; // absolute
        std::string name;
        bool isDir = false;
    };

    // scanning / navigation (the panel re-reads the disk every frame, like
    // DirBrowser does, so external changes show up immediately)
    std::vector<Entry> listDir(const std::filesystem::path& dir) const;
    void navigateTo(const std::filesystem::path& dir);
    std::filesystem::path relative(const std::filesystem::path& abs) const;
    bool underScripts(const std::filesystem::path& abs) const;

    // panes
    void drawToolbar();
    void drawTree(const std::filesystem::path& dir, bool isRoot);
    void drawFiles(float height);
    void drawGridCell(const Entry& e, float cellW, float cellH);
    void drawListRow(const Entry& e);
    void itemInteractions(const Entry& e, bool truncated); // right after the Selectable
    void drawItemContextMenu(const Entry& e);
    void drawCreateMenuItems();
    void drawFooter();
    void drawModals();

    // actions
    void activate(const Entry& e); // double-click: enter dir / open scene / xdg-open
    void beginRename(const std::filesystem::path& path);
    void drawRenameField(float width);
    void finishRename(bool commit);
    void move(const std::filesystem::path& from, const std::filesystem::path& to);
    // Drops files dragged inside the panel into a folder.
    void folderDropTarget(const std::filesystem::path& dir);
    void drawPreview(const Entry& e, float x, float y, float size);
    void createFolder();
    void createScene();
    void createScript(const std::string& className);
    void launch(const std::filesystem::path& path) const; // xdg-open
    void log(const std::string& text) const;

    void refreshSearch();

    std::filesystem::path root_;    // absolute project dir
    std::filesystem::path current_; // absolute, always inside root_
    std::string projectName_;

    std::filesystem::path selected_; // absolute, empty = none
    float iconSize_ = 52.0f;         // <= 40 switches the grid to a list
    float treeWidth_ = 225.0f;
    int shownCount_ = 0;

    // inline rename
    std::filesystem::path renaming_; // empty = not renaming
    std::string renameBuf_;
    bool renameFocus_ = false;

    // a file dropped on a folder, moved once the panel is done drawing
    std::filesystem::path moveFrom_, moveTo_;

    // delete confirmation
    std::filesystem::path deleteTarget_;
    std::vector<std::filesystem::path> deleteUsers_;
    bool requestDeletePopup_ = false;

    // new script dialog
    bool requestScriptPopup_ = false;
    std::string scriptClassName_ = "NewScript";

    // search (results cached; everything else rescans per frame)
    std::string search_;
    std::vector<Entry> results_;
    std::string lastQuery_;
    double lastSearchTime_ = 0.0;
};
