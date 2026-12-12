/* lynxui: Linux file browser [header]
 * Author(s): ooferdww */

#pragma once

#include "lynxui_native.hpp"
#include <functional>
#include <string>
#include <vector>

namespace lynxui {

enum class FileDialogMode {
    OpenFile = 0,
    OpenFiles,
    SaveFile,
    SelectFolder
};

struct FileFilter {
    std::string label;
    std::string extension;
};

struct FileDialogOptions {
    FileDialogMode mode = FileDialogMode::OpenFile;
    std::string title;
    std::string initialDir;
    std::string defaultFilename;
    std::string defaultExt; // without leading dot
    std::vector<FileFilter> filters;

    // optional linux favorites (ignored on michaelsoft binbows)
    std::vector<std::string>* favoriteDirs = nullptr;
    std::function<void()> onFavoritesChanged;
};

struct FileDialogResult {
    bool accepted = false;
    std::vector<std::string> paths;
    std::string lastDir;

    std::string FirstPath() const {
        return paths.empty() ? std::string() : paths.front();
    }
};

// result in dialog based on operating system
FileDialogResult ShowFileDialog(NativeWindow& parent, const FileDialogOptions& opts);

} // namespace lynxui
