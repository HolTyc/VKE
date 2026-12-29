#include "AssetBrowser.hpp"
#include "EditorStyle.hpp"

#include <vke/Assets.hpp>
#include <vke/Texture.hpp>

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <utility>

namespace fs = std::filesystem;

namespace {

std::string toLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string extOf(const fs::path& p) { return toLower(p.extension().string()); }

bool isIdentifier(const std::string& s) {
    if (s.empty() || (!std::isalpha(static_cast<unsigned char>(s[0])) && s[0] != '_')) return false;
    return std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '_';
    });
}

// True when p lives inside base (both lexically normal absolute paths).
bool isUnder(const fs::path& p, const fs::path& base) {
    const fs::path rel = p.lexically_relative(base);
    return !rel.empty() && rel.begin()->string() != ".." && rel != ".";
}

fs::path uniquePath(const fs::path& dir, const std::string& base, const std::string& ext) {
    fs::path p = dir / (base + ext);
    for (int i = 1; fs::exists(p); ++i)
        p = dir / (base + " " + std::to_string(i) + ext);
    return p;
}

bool writeTextFile(const fs::path& path, const std::string& content) {
    std::ofstream out(path);
    if (!out) return false;
    out << content;
    return static_cast<bool>(out);
}

std::string ellipsize(const std::string& s, float maxWidth) {
    if (ImGui::CalcTextSize(s.c_str()).x <= maxWidth) return s;
    std::string t = s;
    while (!t.empty() && ImGui::CalcTextSize((t + "...").c_str()).x > maxWidth) t.pop_back();
    return t + "...";
}

// ------------------------------------------------------------------- icons
// Scalable project file and folder icons.

ImU32 typeColor(const std::string& ext) {
    if (ext == ".scene") return IM_COL32(226, 150, 60, 255);
    if (ext == ".prefab") return IM_COL32(86, 150, 226, 255);
    if (ext == ".cpp" || ext == ".hpp" || ext == ".h" || ext == ".c") return IM_COL32(78, 142, 224, 255);
    if (ext == ".vert" || ext == ".frag" || ext == ".spv" || ext == ".glsl") return IM_COL32(158, 106, 222, 255);
    if (ext == ".obj" || ext == ".glb" || ext == ".gltf" || ext == ".fbx") return IM_COL32(96, 186, 116, 255);
    if (ext == ".json") return IM_COL32(70, 170, 168, 255);
    if (vke::assetKind("x" + ext) == vke::AssetKind::Image)
        return IM_COL32(200, 120, 160, 255);
    return IM_COL32(128, 134, 142, 255);
}

std::string typeBadge(const std::string& ext) {
    if (ext.size() < 2) return "";
    std::string b = ext.substr(1, 5);
    for (char& c : b) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return b;
}

void drawFolderGlyph(ImDrawList* dl, ImVec2 p, float s) {
    const float r = s * 0.06f;
    dl->AddRectFilled({p.x + s * 0.04f, p.y + s * 0.14f},
                      {p.x + s * 0.44f, p.y + s * 0.34f}, IM_COL32(142, 112, 67, 255), r);
    dl->AddRectFilled({p.x + s * 0.04f, p.y + s * 0.24f},
                      {p.x + s * 0.96f, p.y + s * 0.88f}, IM_COL32(142, 112, 67, 255), r);
    dl->AddRectFilled({p.x + s * 0.04f, p.y + s * 0.34f},
                      {p.x + s * 0.96f, p.y + s * 0.88f}, IM_COL32(227, 181, 108, 255), r);
}

void drawFileGlyph(ImDrawList* dl, ImVec2 p, float s, const std::string& ext) {
    const float w = s * 0.68f, h = s * 0.88f;
    const float x0 = p.x + (s - w) * 0.5f, y0 = p.y + (s - h) * 0.5f;
    const float fold = w * 0.30f;

    const ImVec2 sheet[5] = {{x0, y0},
                             {x0 + w - fold, y0},
                             {x0 + w, y0 + fold},
                             {x0 + w, y0 + h},
                             {x0, y0 + h}};
    dl->AddConvexPolyFilled(sheet, 5, IM_COL32(210, 214, 220, 255));
    dl->AddTriangleFilled({x0 + w - fold, y0}, {x0 + w, y0 + fold},
                          {x0 + w - fold, y0 + fold}, IM_COL32(160, 165, 173, 255));

    const std::string badge = typeBadge(ext);
    if (badge.empty()) return;
    const float bh = std::max(s * 0.26f, 8.0f);
    const float by = y0 + h - bh - s * 0.06f;
    dl->AddRectFilled({x0 - s * 0.04f, by}, {x0 + w + s * 0.04f, by + bh},
                      typeColor(ext), s * 0.04f);
    const float fontSize = std::min(bh - 2.0f, ImGui::GetFontSize());
    if (fontSize < 8.0f) return; // too small to read, keep the colored strip only
    const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, badge.c_str());
    if (ts.x > w + s * 0.06f) return;
    dl->AddText(ImGui::GetFont(), fontSize,
                {x0 + (w - ts.x) * 0.5f, by + (bh - ts.y) * 0.5f},
                IM_COL32(255, 255, 255, 255), badge.c_str());
}

void drawGlyph(ImDrawList* dl, ImVec2 p, float s, const fs::path& path, bool isDir) {
    if (isDir)
        drawFolderGlyph(dl, p, s);
    else
        drawFileGlyph(dl, p, s, extOf(path));
}

} // namespace

// ----------------------------------------------------------------- lifecycle

void AssetBrowser::open(const fs::path& projectDir, std::string projectName, bool is2D) {
    is2D_ = is2D;
    root_ = fs::absolute(projectDir).lexically_normal();
    current_ = root_;
    projectName_ = std::move(projectName);
    selected_.clear();
    renaming_.clear();
    deleteTarget_.clear();
    search_.clear();
    results_.clear();
    lastQuery_.clear();
}

// ---------------------------------------------------------- scanning helpers

std::vector<AssetBrowser::Entry> AssetBrowser::listDir(const fs::path& dir) const {
    std::vector<Entry> out;
    std::error_code ec;
    for (const auto& it : fs::directory_iterator(dir, ec)) {
        std::string name = it.path().filename().string();
        if (name.empty() || name.front() == '.') continue; // .vke, .gitignore, ...
        out.push_back({it.path(), std::move(name), it.is_directory(ec)});
    }
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) {
        if (a.isDir != b.isDir) return a.isDir; // folders first, like Unity
        return toLower(a.name) < toLower(b.name);
    });
    return out;
}

void AssetBrowser::navigateTo(const fs::path& dir) {
    if (dir != root_ && !isUnder(dir, root_)) return; // never leave the project
    current_ = dir;
    selected_.clear();
    renaming_.clear();
    search_.clear();
}

fs::path AssetBrowser::relative(const fs::path& abs) const {
    return abs.lexically_relative(root_);
}

bool AssetBrowser::underScripts(const fs::path& abs) const {
    const fs::path scripts = root_ / "scripts";
    return abs == scripts || isUnder(abs, scripts);
}

void AssetBrowser::log(const std::string& text) const {
    if (onLog) onLog(text);
}

// -------------------------------------------------------------------- window

void AssetBrowser::draw() {
    if (root_.empty()) return;

    std::error_code ec;
    if (!fs::is_directory(current_, ec)) current_ = root_; // deleted under us

    drawToolbar();

    ImGui::Separator();
    const float bodyH = std::max(ImGui::GetContentRegionAvail().y - 31.f, 48.f);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{7,6});
    ImGui::BeginChild("##folders", {treeWidth_, bodyH}, ImGuiChildFlags_AlwaysUseWindowPadding);
    drawTree(root_, true);
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 0.0f);
    auto p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddLine({p.x+3,p.y},{p.x+3,p.y+bodyH},ui::line);
    ImGui::InvisibleButton("##splitter", {6.0f, bodyH});
    if (ImGui::IsItemActive())
        treeWidth_ = std::clamp(treeWidth_ + ImGui::GetIO().MouseDelta.x, 120.0f, 420.0f);
    if (ImGui::IsItemHovered() || ImGui::IsItemActive())
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    ImGui::SameLine(0.0f, 0.0f);

    drawFiles(bodyH);
    ImGui::PopStyleVar();
    drawFooter();
    drawModals();
    if (!moveFrom_.empty()) move(std::exchange(moveFrom_, {}), std::exchange(moveTo_, {}));
}

void AssetBrowser::drawToolbar() {
    if (ui::button(ui::Icon::Plus,"Create")) ImGui::OpenPopup("##create");
    if (ImGui::BeginPopup("##create")) {
        drawCreateMenuItems();
        ImGui::EndPopup();
    }

    // Breadcrumbs: project root -> current folder, each segment clickable.
    std::vector<fs::path> chain;
    for (fs::path p = current_;; p = p.parent_path()) {
        chain.push_back(p);
        if (p == root_ || !p.has_parent_path() || p == p.parent_path()) break;
    }
    std::reverse(chain.begin(), chain.end());

    const float searchW = ImGui::GetWindowWidth() < 850 ? 175.f : 218.f;
    const float searchX = ImGui::GetWindowWidth() - searchW - 52.f;
    ImGui::SameLine();
    const float space = searchX - ImGui::GetCursorPosX() - 10;
    if (space > 80) {
        // Keep the search field accessible even with long, nested paths.
        auto label = [&](size_t i) { return chain[i] == root_ ? projectName_ : chain[i].filename().string(); };
        size_t first = chain.size()-1;
        float used = ImGui::CalcTextSize(label(first).c_str()).x + 24;
        while (first > 0) {
            used += ImGui::CalcTextSize(label(first-1).c_str()).x + 35;
            if (used > space) break;
            --first;
        }
        ImGui::PushStyleColor(ImGuiCol_Button,0u);
        for (size_t i=first;i<chain.size();++i) {
            if (i > first) {
                ImGui::SameLine(0,3);
                ImGui::TextDisabled("/");
                ImGui::SameLine(0,3);
            }
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Button(ellipsize(label(i),space-22).c_str())) navigateTo(chain[i]);
            ui::hint(chain[i].c_str());
            ImGui::PopID();
        }
        ImGui::PopStyleColor();
    }
    ImGui::SameLine(searchX);
    ui::searchBox("##search","Search project",search_,searchW);
}

// --------------------------------------------------------------- folder tree

void AssetBrowser::drawTree(const fs::path& dir, bool isRoot) {
    std::vector<fs::path> subs;
    std::error_code ec;
    for (const auto& it : fs::directory_iterator(dir, ec)) {
        if (!it.is_directory(ec)) continue;
        const std::string name = it.path().filename().string();
        if (name.empty() || name.front() == '.') continue;
        subs.push_back(it.path());
    }
    std::sort(subs.begin(), subs.end(), [](const fs::path& a, const fs::path& b) {
        return toLower(a.filename().string()) < toLower(b.filename().string());
    });

    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow |
                               ImGuiTreeNodeFlags_OpenOnDoubleClick |
                               ImGuiTreeNodeFlags_SpanAvailWidth;
    if (isRoot) flags |= ImGuiTreeNodeFlags_DefaultOpen;
    if (subs.empty()) flags |= ImGuiTreeNodeFlags_Leaf;
    if (dir == current_ && search_.empty()) flags |= ImGuiTreeNodeFlags_Selected;

    const std::string label = isRoot ? projectName_ : dir.filename().string();
    ImGui::PushID(dir.c_str());
    const bool open = ImGui::TreeNodeEx(label.c_str(), flags);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
        navigateTo(dir);
    folderDropTarget(dir);
    if (open) {
        for (const fs::path& sub : subs) drawTree(sub, false);
        ImGui::TreePop();
    }
    ImGui::PopID();
}

// ----------------------------------------------------------------- file pane

void AssetBrowser::drawFiles(float height) {
    const bool searching = !search_.empty();
    if (searching &&
        (search_ != lastQuery_ || ImGui::GetTime() - lastSearchTime_ > 1.0))
        refreshSearch();

    const std::vector<Entry> entries = searching ? results_ : listDir(current_);
    shownCount_ = static_cast<int>(entries.size());

    ImGui::BeginChild("##files", {0.0f, height}, ImGuiChildFlags_AlwaysUseWindowPadding);

    const bool listMode = iconSize_ <= 40.0f;
    if (entries.empty()) {
        ImGui::TextDisabled(searching ? "No matches." : "This folder is empty.");
    } else if (listMode) {
        for (const Entry& e : entries) {
            ImGui::PushID(e.path.c_str());
            drawListRow(e);
            ImGui::PopID();
        }
    } else {
        const ImGuiStyle& style = ImGui::GetStyle();
        const float cellW = iconSize_ + (ImGui::GetWindowWidth()<500 ? 30.f : 54.f);
        const float cellH = iconSize_ + ImGui::GetTextLineHeight() + 12.0f;
        const int cols = std::max(
            1, static_cast<int>(ImGui::GetContentRegionAvail().x /
                                (cellW + style.ItemSpacing.x)));
        int col = 0;
        for (const Entry& e : entries) {
            if (col++ % cols != 0) ImGui::SameLine();
            ImGui::PushID(e.path.c_str());
            drawGridCell(e, cellW, cellH);
            ImGui::PopID();
        }
    }

    // Empty-space context menu: create assets, reveal the folder.
    if (!searching &&
        ImGui::BeginPopupContextWindow("##files_ctx",
                                       ImGuiPopupFlags_MouseButtonRight |
                                           ImGuiPopupFlags_NoOpenOverItems)) {
        drawCreateMenuItems();
        ImGui::Separator();
        if (ImGui::MenuItem("Show in File Manager")) launch(current_);
        ImGui::EndPopup();
    }

    // Keyboard: F2 rename, Del delete, Backspace up one folder.
    if (ImGui::IsWindowFocused() && renaming_.empty() && !ImGui::GetIO().WantTextInput) {
        std::error_code ec;
        if (!selected_.empty() && fs::exists(selected_, ec)) {
            if (ImGui::IsKeyPressed(ImGuiKey_F2)) beginRename(selected_);
            if (ImGui::IsKeyPressed(ImGuiKey_Delete)) {
                deleteTarget_ = selected_;
                requestDeletePopup_ = true;
            }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Backspace) && !searching && current_ != root_)
            navigateTo(current_.parent_path());
    }

    ImGui::EndChild();
}

void AssetBrowser::drawGridCell(const Entry& e, float cellW, float cellH) {
    const ImVec2 tl = ImGui::GetCursorScreenPos();
    const bool renaming = renaming_ == e.path;
    const std::string label = ellipsize(e.name, cellW - 6.0f);

    if (renaming) {
        ImGui::BeginGroup();
        ImGui::Dummy({cellW, iconSize_ + 4.0f});
        drawRenameField(cellW);
        ImGui::EndGroup();
    } else {
        if (ImGui::Selectable("##cell", selected_ == e.path,
                              ImGuiSelectableFlags_AllowDoubleClick, {cellW, cellH}))
            selected_ = e.path;
        itemInteractions(e, label != e.name);
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    drawPreview(e, tl.x + (cellW - iconSize_) * 0.5f, tl.y + 2.0f, iconSize_);
    if (!renaming) {
        const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
        dl->AddText({tl.x + (cellW - ts.x) * 0.5f, tl.y + iconSize_ + 6.0f},
                    ImGui::GetColorU32(ImGuiCol_Text), label.c_str());
    }
}

void AssetBrowser::drawListRow(const Entry& e) {
    const ImVec2 tl = ImGui::GetCursorScreenPos();
    const float glyph = ImGui::GetTextLineHeight();

    if (renaming_ == e.path) {
        ImGui::SetCursorScreenPos({tl.x + glyph + 8.0f, tl.y});
        drawRenameField(ImGui::GetContentRegionAvail().x);
    } else {
        std::string label = "###row"; // glyph + text drawn manually below
        if (ImGui::Selectable(label.c_str(), selected_ == e.path,
                              ImGuiSelectableFlags_AllowDoubleClick))
            selected_ = e.path;
        itemInteractions(e, false);
        ImGui::GetWindowDrawList()->AddText(
            {tl.x + glyph + 8.0f, tl.y}, ImGui::GetColorU32(ImGuiCol_Text), e.name.c_str());
    }
    drawPreview(e, tl.x + 2.0f, tl.y, glyph);
}

void AssetBrowser::drawPreview(const Entry& e, float x, float y, float size) {
    auto* dl = ImGui::GetWindowDrawList();
    const vke::Texture* image =
        thumbnail && vke::assetKind(e.path) == vke::AssetKind::Image ? thumbnail(e.path) : nullptr;
    if (!image) return drawGlyph(dl, {x, y}, size, e.path, e.isDir);
    const float scale = size / static_cast<float>(std::max(image->width(), image->height()));
    const float w = image->width() * scale, h = image->height() * scale;
    const ImVec2 from{x + (size - w) / 2, y + (size - h) / 2};
    dl->AddRectFilled(from, {from.x + w, from.y + h}, IM_COL32(52, 52, 62, 255));
    dl->AddImage((ImTextureID)image->descriptorSet(), from, {from.x + w, from.y + h});
}

void AssetBrowser::folderDropTarget(const fs::path& dir) {
    if (!ImGui::BeginDragDropTarget()) return;
    if (const auto* payload = ImGui::AcceptDragDropPayload("vke.asset")) {
        const fs::path from = root_ / static_cast<const char*>(payload->Data);
        if (from.parent_path() != dir && from != dir && !isUnder(dir, from)) {
            moveFrom_ = from;
            moveTo_ = dir / from.filename();
        }
    }
    ImGui::EndDragDropTarget();
}

void AssetBrowser::itemInteractions(const Entry& e, bool truncated) {
    if (ImGui::BeginDragDropSource()) {
        const std::string rel = relative(e.path).generic_string();
        ImGui::SetDragDropPayload("vke.asset", rel.c_str(), rel.size() + 1);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::Dummy({32, 32});
        drawPreview(e, p.x, p.y, 32);
        ImGui::SameLine();
        ImGui::TextUnformatted(e.name.c_str());
        ImGui::EndDragDropSource();
    }
    if (e.isDir) folderDropTarget(e.path);
    if (ImGui::IsItemHovered()) {
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) activate(e);
        if (truncated && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
            ImGui::SetTooltip("%s", e.name.c_str());
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) selected_ = e.path;
    drawItemContextMenu(e);
}

void AssetBrowser::drawItemContextMenu(const Entry& e) {
    if (!ImGui::BeginPopupContextItem("##item_ctx")) return;

    const char* openLabel = e.isDir             ? "Open"
                            : extOf(e.path) == ".scene" ? "Open Scene"
                            : extOf(e.path) == ".prefab" ? "Open Prefab"
                                                        : "Open Externally";
    if (ImGui::MenuItem(openLabel)) activate(e);
    if (!e.isDir && onAddAsset &&
        (extOf(e.path) == ".prefab" || vke::assetKind(e.path) == vke::AssetKind::Audio ||
         vke::assetKind(e.path) == (is2D_ ? vke::AssetKind::Image : vke::AssetKind::Model)) &&
        ImGui::MenuItem("Add to Scene"))
        onAddAsset(relative(e.path));
    ImGui::Separator();
    if (ImGui::MenuItem("Rename", "F2")) beginRename(e.path);
    if (ImGui::MenuItem("Delete", "Del")) {
        deleteTarget_ = e.path;
        requestDeletePopup_ = true;
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Show in File Manager"))
        launch(e.isDir ? e.path : e.path.parent_path());
    ImGui::EndPopup();
}

void AssetBrowser::drawCreateMenuItems() {
    if (ImGui::MenuItem("Folder")) createFolder();
    ImGui::Separator();
    if (ImGui::MenuItem("C++ Script...")) requestScriptPopup_ = true;
    if (ImGui::MenuItem("Scene")) createScene();
}

void AssetBrowser::drawFooter() {
    std::error_code ec;
    if (!selected_.empty() && fs::exists(selected_, ec)) {
        std::string info = relative(selected_).generic_string();
        if (fs::is_regular_file(selected_, ec)) {
            const auto size = fs::file_size(selected_, ec);
            if (!ec) info += "  (" + std::to_string(std::max<uintmax_t>(size / 1024, 1)) + " KB)";
        }
        ImGui::TextDisabled("%s", info.c_str());
    } else {
        ImGui::TextDisabled("%d item%s", shownCount_, shownCount_ == 1 ? "" : "s");
    }

    const float sliderW = 120.0f;
    ImGui::SameLine();
    const float pad = ImGui::GetContentRegionAvail().x - sliderW;
    if (pad > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + pad);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{5,1});
    ImGui::SetNextItemWidth(sliderW);
    ImGui::SliderFloat("##icon_size", &iconSize_, 32.0f, 96.0f, "");
    ImGui::PopStyleVar();
    ui::hint("Icon size   /   Drag left for list view");
}

// ------------------------------------------------------------------- actions

void AssetBrowser::activate(const Entry& e) {
    if (e.isDir) {
        navigateTo(e.path);
        return;
    }
    if ((extOf(e.path) == ".scene" || extOf(e.path) == ".prefab") && onOpenScene) {
        onOpenScene(relative(e.path));
        return;
    }
    launch(e.path);
}

void AssetBrowser::beginRename(const fs::path& path) {
    renaming_ = path;
    renameBuf_ = path.filename().string();
    renameFocus_ = true;
    selected_ = path;
}

void AssetBrowser::drawRenameField(float width) {
    if (renameFocus_) {
        ImGui::SetKeyboardFocusHere();
        renameFocus_ = false;
    }
    ImGui::SetNextItemWidth(width);
    const bool entered = ImGui::InputText("##rename", &renameBuf_,
                                          ImGuiInputTextFlags_EnterReturnsTrue |
                                              ImGuiInputTextFlags_AutoSelectAll);
    if (entered)
        finishRename(true);
    else if (ImGui::IsItemDeactivated()) // click-away commits, Esc cancels
        finishRename(!ImGui::IsKeyPressed(ImGuiKey_Escape));
}

void AssetBrowser::finishRename(bool commit) {
    const fs::path oldPath = renaming_;
    renaming_.clear();
    if (!commit || renameBuf_.empty() || renameBuf_ == oldPath.filename().string()) return;
    if (renameBuf_.find('/') != std::string::npos) {
        log("Rename failed: name cannot contain '/'");
        return;
    }

    move(oldPath, oldPath.parent_path() / renameBuf_);
}

void AssetBrowser::move(const fs::path& oldPath, const fs::path& newPath) {
    std::error_code ec;
    if (fs::exists(newPath, ec)) {
        log("Rename failed: " + relative(newPath).generic_string() + " already exists");
        return;
    }
    fs::rename(oldPath, newPath, ec);
    if (ec) {
        log("Rename failed: " + ec.message());
        return;
    }
    if (selected_ == oldPath) selected_ = newPath;
    if (current_ == oldPath || isUnder(current_, oldPath)) current_ = newPath;
    lastQuery_.clear(); // stale search results would still show the old name
    if (onFileRenamed) onFileRenamed(relative(oldPath), relative(newPath));
    if (onScriptsChanged && (underScripts(oldPath) || underScripts(newPath)) &&
        (fs::is_directory(newPath, ec) || extOf(newPath) == ".cpp" || extOf(oldPath) == ".cpp"))
        onScriptsChanged();
}

void AssetBrowser::createFolder() {
    search_.clear(); // create into (and show) the current folder
    const fs::path p = uniquePath(current_, "New Folder", "");
    std::error_code ec;
    fs::create_directory(p, ec);
    if (ec) {
        log("Create folder failed: " + ec.message());
        return;
    }
    beginRename(p);
}

void AssetBrowser::createScene() {
    static const char* kTemplate2D = R"({
  "version": 1,
  "entities": [
    {"name": "Main Camera", "camera": {"primary": true, "orthoSize": 5.0}}
  ]
}
)";
    static const char* kTemplate = R"({
  "version": 1,
  "entities": [
    {
      "name": "Main Camera",
      "transform": {
        "position": [0.0, 2.0, 6.0],
        "rotation": [-12.0, 0.0, 0.0],
        "scale": [1.0, 1.0, 1.0]
      },
      "camera": { "fov": 60.0, "near": 0.1, "far": 500.0, "primary": true }
    },
    {
      "name": "Sun",
      "transform": {
        "position": [0.0, 8.0, 0.0],
        "rotation": [-50.0, 30.0, 0.0],
        "scale": [1.0, 1.0, 1.0]
      },
      "light": { "type": "directional", "color": [1.0, 0.96, 0.9], "intensity": 1.0 }
    }
  ]
}
)";
    search_.clear();
    const fs::path p = uniquePath(current_, "New Scene", ".scene");
    if (!writeTextFile(p, is2D_ ? kTemplate2D : kTemplate)) {
        log("Create scene failed: cannot write " + p.string());
        return;
    }
    beginRename(p);
}

void AssetBrowser::createScript(const std::string& className) {
    const std::string src =
        "#include <vke/Script.hpp>\n"
        "\n"
        "class " + className + " : public vke::Script {\n"
        "public:\n"
        "    float speed = 1.0f; // shows up in the Inspector\n"
        "\n"
        "    void onStart() override {\n"
        "        // runs once when Play starts\n"
        "    }\n"
        "\n"
        "    void onUpdate(float dt) override {\n"
        "        (void)dt; // runs every frame during Play\n"
        "    }\n"
        "\n"
        "    VKE_SCRIPT(" + className + ", VKE_PROPERTY(speed))\n"
        "};\n";

    search_.clear();
    const fs::path p = current_ / (className + ".cpp");
    if (!writeTextFile(p, src)) {
        log("Create script failed: cannot write " + p.string());
        return;
    }
    selected_ = p;
    log("Created " + relative(p).generic_string());
    if (underScripts(p) && onScriptsChanged) onScriptsChanged();
}

void AssetBrowser::launch(const fs::path& path) const {
    std::string escaped;
    for (char c : path.string())
        escaped += (c == '\'') ? "'\\''" : std::string(1, c);
    [[maybe_unused]] int rc =
        std::system(("xdg-open '" + escaped + "' >/dev/null 2>&1 &").c_str());
}

// -------------------------------------------------------------------- search

void AssetBrowser::refreshSearch() {
    results_.clear();
    const std::string query = toLower(search_);
    std::error_code ec;
    fs::recursive_directory_iterator it(root_, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator end;
    int visited = 0;
    while (!ec && it != end && results_.size() < 200 && ++visited < 20000) {
        const fs::path p = it->path();
        const std::string name = p.filename().string();
        const bool isDir = it->is_directory(ec);
        if (!name.empty() && name.front() == '.') {
            if (isDir) it.disable_recursion_pending(); // don't descend into .vke etc.
        } else if (toLower(name).find(query) != std::string::npos) {
            results_.push_back({p, name, isDir});
        }
        it.increment(ec);
    }
    std::sort(results_.begin(), results_.end(), [](const Entry& a, const Entry& b) {
        if (a.isDir != b.isDir) return a.isDir;
        return toLower(a.name) < toLower(b.name);
    });
    lastQuery_ = search_;
    lastSearchTime_ = ImGui::GetTime();
}

// -------------------------------------------------------------------- modals

void AssetBrowser::drawModals() {
    if (requestDeletePopup_) {
        deleteUsers_ = usersOf ? usersOf(relative(deleteTarget_)) : std::vector<fs::path>{};
        ImGui::OpenPopup("Delete Asset");
        requestDeletePopup_ = false;
    }
    if (requestScriptPopup_) {
        ImGui::OpenPopup("New C++ Script");
        scriptClassName_ = "NewScript";
        requestScriptPopup_ = false;
    }

    if (ImGui::BeginPopupModal("Delete Asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        std::error_code ec;
        ImGui::Text("Delete \"%s\"?", deleteTarget_.filename().string().c_str());
        if (fs::is_directory(deleteTarget_, ec))
            ImGui::TextDisabled("The folder and everything inside it will be deleted.");
        if (!deleteUsers_.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui::coral);
            ImGui::TextUnformatted("Still used by");
            ImGui::PopStyleColor();
            for (size_t i = 0; i < std::min<size_t>(deleteUsers_.size(), 6); ++i)
                ImGui::BulletText("%s", deleteUsers_[i].c_str());
            if (deleteUsers_.size() > 6) ImGui::BulletText("and %zu more", deleteUsers_.size() - 6);
        }
        ImGui::TextDisabled("This cannot be undone.");
        ImGui::Spacing();

        if (ImGui::Button("Delete", {120.0f, 0.0f})) {
            const bool wasScript = underScripts(deleteTarget_);
            fs::remove_all(deleteTarget_, ec);
            if (ec) {
                log("Delete failed: " + ec.message());
            } else {
                log("Deleted " + relative(deleteTarget_).generic_string());
                lastQuery_.clear(); // drop the deleted entry from search results
                if (selected_ == deleteTarget_ || isUnder(selected_, deleteTarget_))
                    selected_.clear();
                if (current_ == deleteTarget_ || isUnder(current_, deleteTarget_))
                    navigateTo(deleteTarget_.parent_path());
                if (wasScript && onScriptsChanged) onScriptsChanged();
            }
            deleteTarget_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {120.0f, 0.0f})) {
            deleteTarget_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (ImGui::BeginPopupModal("New C++ Script", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("Class name", &scriptClassName_);
        const bool valid = isIdentifier(scriptClassName_);
        std::error_code ec;
        const bool taken = valid && fs::exists(current_ / (scriptClassName_ + ".cpp"), ec);

        ImGui::TextDisabled("Creates %s.cpp in %s/",
                            scriptClassName_.c_str(),
                            current_ == root_ ? projectName_.c_str()
                                              : relative(current_).generic_string().c_str());
        if (!valid)
            ImGui::TextColored({0.9f, 0.6f, 0.3f, 1.0f}, "Not a valid C++ class name.");
        else if (taken)
            ImGui::TextColored({0.9f, 0.6f, 0.3f, 1.0f}, "That file already exists here.");
        if (!underScripts(current_))
            ImGui::TextColored({0.9f, 0.6f, 0.3f, 1.0f},
                               "Note: only scripts/*.cpp are compiled by the editor.");
        ImGui::Spacing();

        const bool canCreate = valid && !taken;
        if (!canCreate) ImGui::BeginDisabled();
        if (ImGui::Button("Create", {120.0f, 0.0f})) {
            createScript(scriptClassName_);
            ImGui::CloseCurrentPopup();
        }
        if (!canCreate) ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {120.0f, 0.0f})) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}
