#include "ArtReview.hpp"
#include "Thumbnails.hpp"

#include <vke/Art.hpp>
#include <vke/File.hpp>
#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <chrono>

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

json loadReviews(const fs::path& project) {
    std::string text;
    if (!vke::readFile(project / "art/review.json", text)) return json::object();
    const auto reviews = json::parse(text, nullptr, false);
    return reviews.is_object() ? reviews : json();
}

void preview(const char* label, const fs::path& file, const json& size, Thumbnails& thumbnails) {
    ImGui::TableNextColumn();
    ImGui::Text("%s     %u x %u", label, size[0].get<unsigned>(), size[1].get<unsigned>());
    const float w = std::max(1.f, ImGui::GetContentRegionAvail().x), h = std::min(w, 260.f);
    const auto origin = ImGui::GetCursorScreenPos();
    auto* list = ImGui::GetWindowDrawList();
    list->PushClipRect(origin, {origin.x + w, origin.y + h}, true);
    for (int y = 0; y * 12 < h; ++y)
        for (int x = 0; x * 12 < w; ++x) {
            const ImVec2 p{origin.x + x * 12, origin.y + y * 12};
            list->AddRectFilled(p, {p.x + 12, p.y + 12},
                                (x + y) % 2 ? IM_COL32(35, 38, 46, 255) : IM_COL32(47, 51, 61, 255));
        }
    if (const auto* image = thumbnails.get(file)) {
        const float k = std::min(w / image->width(), h / image->height());
        const float width = image->width() * k, height = image->height() * k;
        const ImVec2 p{origin.x + (w - width) * .5f, origin.y + (h - height) * .5f};
        list->AddImage((ImTextureID)image->descriptorSet(), p, {p.x + width, p.y + height});
    }
    list->PopClipRect();
    ImGui::Dummy({w, h});
    ImGui::TextWrapped("%s", file.filename().c_str());
}

} // namespace

void ArtReview::select(int index) {
    selected_ = index;
    note_.clear();
    if (!reviews_.is_object() || report_["pictures"].empty()) return;
    const auto path = report_["pictures"][selected_]["asset"].get<std::string>();
    if (reviews_.contains(path) && reviews_[path].contains("note") && reviews_[path]["note"].is_string())
        note_ = reviews_[path]["note"].get<std::string>();
}

void ArtReview::save(const std::string& verdict) {
    const auto asset = report_["pictures"][selected_]["asset"].get<std::string>();
    auto latest = loadReviews(project_);
    if (!latest.is_object() || !reviews_.is_object() || latest.value(asset, json()) != reviews_.value(asset, json())) {
        error_ = "External changes to art/review.json. Refresh to see the latest review.";
        return;
    }
    latest[asset] = {{"status", verdict}, {"note", note_}};
    error_.clear();
    if (vke::writeFileAtomic(project_ / "art/review.json", latest.dump(2) + "\n", error_))
        reviews_ = std::move(latest);
}

void ArtReview::draw(const fs::path& project, Thumbnails& thumbnails) {
    if (!show_) return;
    if (pending_.valid() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            report_ = pending_.get();
            reviews_ = loadReviews(project_);
            if (!reviews_.is_object()) error_ = "Cannot read art/review.json. Repair the file before saving.";
            select(0);
        } catch (const std::exception& e) {
            error_ = e.what();
        }
    }
    if (!pending_.valid() && (refresh_ || project != project_)) {
        project_ = project;
        refresh_ = false;
        report_ = nullptr;
        error_.clear();
        pending_ = std::async(std::launch::async, vke::checkArt, project);
    }
    const auto screen = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize({std::min(780.f, screen.x * .9f), std::min(620.f, screen.y * .9f)}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Art review", &show_)) {
        if (ImGui::Button("Refresh")) refresh_ = true;
        ImGui::SameLine();
        if (pending_.valid()) ImGui::TextDisabled("Comparing originals and redraws...");
        else if (!report_.is_null()) {
            auto& pictures = report_["pictures"];
            std::string source, asset;
            if (!pictures.empty()) {
                auto previewName = pictures[selected_]["asset"].get<std::string>();
                ImGui::SetNextItemWidth(-1);
                if (ImGui::BeginCombo("##asset", previewName.c_str())) {
                    for (int i = 0; i < int(pictures.size()); ++i) {
                        auto label = pictures[i]["asset"].get<std::string>();
                        if (ImGui::Selectable(label.c_str(), i == selected_)) select(i);
                    }
                    ImGui::EndCombo();
                }
                const auto& picture = pictures[selected_];
                asset = picture["asset"].get<std::string>();
                source = picture["source"].get<std::string>();
                if (ImGui::BeginTable("Previews", 2)) {
                    preview("Original", project / source, picture["size"], thumbnails);
                    preview("Redraw", project / asset, picture["resultSize"], thumbnails);
                    ImGui::EndTable();
                }
                ImGui::Text("%d x %d frames    %s", picture["grid"][0].get<int>(), picture["grid"][1].get<int>(),
                            picture["ok"].get<bool>() ? "Checks passed" : "Check the differences below");
                std::string status = "pending";
                if (reviews_.contains(asset) && reviews_[asset].contains("status") && reviews_[asset]["status"].is_string())
                    status = reviews_[asset]["status"].get<std::string>();
                ImGui::SameLine();
                ImGui::TextDisabled("Review: %s", status.c_str());
                ImGui::InputTextMultiline("##note", &note_, {-1, 76});
                ImGui::BeginDisabled(picture["resultSize"][0] == 0);
                if (ImGui::Button("Accept")) save("accepted");
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button("Reject")) save("rejected");
                ImGui::SameLine();
                if (ImGui::Button("Save note")) save(status);
            }
            for (const auto& issue : report_["diagnostics"]) {
                const auto file = issue["file"].get<std::string>();
                if (!asset.empty() && file != asset && file != source && file != "art/STYLE.md") continue;
                ImGui::TextWrapped("%s. %s", issue["message"].get_ref<const std::string&>().c_str(),
                                   issue["suggestion"].get_ref<const std::string&>().c_str());
            }
        }
        if (!error_.empty()) ImGui::TextWrapped("%s", error_.c_str());
    }
    ImGui::End();
}
