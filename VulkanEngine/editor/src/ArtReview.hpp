#pragma once

#include <filesystem>
#include <future>
#include <nlohmann/json.hpp>

class Thumbnails;

class ArtReview {
public:
    void open() { show_ = true; refresh_ = true; }
    bool visible() const { return show_; }
    void draw(const std::filesystem::path& project, Thumbnails& thumbnails);

private:
    void save(const std::string& verdict);
    void select(int index);

    bool show_ = false, refresh_ = false;
    int selected_ = 0;
    std::filesystem::path project_;
    std::future<nlohmann::json> pending_;
    nlohmann::json report_, reviews_;
    std::string note_, error_;
};
