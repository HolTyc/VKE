#pragma once

#include <filesystem>
#include <string>

// Opens a file in the user's code editor, at a line when the editor supports
// it. $VKE_SCRIPT_EDITOR overrides the choice, for example "code -g {file}:{line}".
std::string editorCommand(const std::filesystem::path& file, int line);
void openInEditor(const std::filesystem::path& file, int line);
