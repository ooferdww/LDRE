/* lynxui: linux file browser
 * Author(s): ooferdww */

#include "lynxui_filebrowser.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#else
#include <dirent.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace lynxui {

#ifdef _WIN32

static std::string BuildWin32FilterString(const std::vector<FileFilter>& filters) {
    std::string out;
    if (filters.empty()) {
        out.append("All Files (*.*)");
        out.push_back('\0');
        out.append("*.*");
        out.push_back('\0');
        out.push_back('\0');
        return out;
    }
    for (const auto& f : filters) {
        out.append(f.label);
        out.push_back('\0');
        if (f.extension.empty()) {
            out.append("*.*");
        } else if (f.extension[0] == '*') {
            out.append(f.extension);
        } else if (f.extension[0] == '.') {
            out.append("*" + f.extension);
        } else {
            out.append("*." + f.extension);
        }
        out.push_back('\0');
    }
    out.push_back('\0');
    return out;
}

FileDialogResult ShowFileDialog(NativeWindow& parent, const FileDialogOptions& opts) {
    FileDialogResult res{};

    if (opts.mode == FileDialogMode::SelectFolder) {
        BROWSEINFOA bi{};
        bi.hwndOwner = parent.Handle();
        bi.lpszTitle = opts.title.empty() ? "Select Folder" : opts.title.c_str();
        bi.ulFlags   = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;

        LPITEMIDLIST pidl = SHBrowseForFolderA(&bi);
        if (pidl != nullptr) {
            char path[MAX_PATH] = "";
            bool ok = (SHGetPathFromIDListA(pidl, path) != FALSE);
            CoTaskMemFree(pidl);
            if (ok && path[0] != '\0') {
                res.accepted = true;
                res.paths.push_back(path);
                res.lastDir = path;
            }
        }
        return res;
    }

    std::string filterStr = BuildWin32FilterString(opts.filters);
    std::vector<char> buf((opts.mode == FileDialogMode::OpenFiles) ? 16384 : MAX_PATH, '\0');
    if (!opts.defaultFilename.empty() && opts.mode == FileDialogMode::SaveFile) {
        std::strncpy(buf.data(), opts.defaultFilename.c_str(), buf.size() - 1);
    }

    OPENFILENAMEA ofn{};
    ofn.lStructSize     = sizeof(ofn);
    ofn.hwndOwner       = parent.Handle();
    ofn.lpstrFilter     = filterStr.c_str();
    ofn.lpstrFile       = buf.data();
    ofn.nMaxFile        = static_cast<DWORD>(buf.size());
    ofn.lpstrInitialDir = opts.initialDir.empty() ? nullptr : opts.initialDir.c_str();
    ofn.lpstrTitle      = opts.title.empty() ? nullptr : opts.title.c_str();
    ofn.lpstrDefExt     = opts.defaultExt.empty() ? nullptr : opts.defaultExt.c_str();

    if (opts.mode == FileDialogMode::SaveFile) {
        ofn.Flags = OFN_EXPLORER | OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
        if (GetSaveFileNameA(&ofn)) {
            std::string path(buf.data());
            res.accepted = true;
            res.paths.push_back(path);
            size_t slash = path.find_last_of("\\/");
            if (slash != std::string::npos) res.lastDir = path.substr(0, slash);
        }
    } else if (opts.mode == FileDialogMode::OpenFiles) {
        ofn.Flags = OFN_EXPLORER | OFN_ALLOWMULTISELECT | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameA(&ofn)) {
            std::string dir(buf.data());
            const char* p = buf.data() + dir.size() + 1;
            res.accepted = true;
            if (*p == '\0') {
                res.paths.push_back(dir);
                size_t slash = dir.find_last_of("\\/");
                if (slash != std::string::npos) res.lastDir = dir.substr(0, slash);
            } else {
                res.lastDir = dir;
                while (*p != '\0') {
                    std::string name(p);
                    res.paths.push_back(dir + "\\" + name);
                    p += name.size() + 1;
                }
            }
        }
    } else {
        ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameA(&ofn)) {
            std::string path(buf.data());
            res.accepted = true;
            res.paths.push_back(path);
            size_t slash = path.find_last_of("\\/");
            if (slash != std::string::npos) res.lastDir = path.substr(0, slash);
        }
    }

    return res;
}

#else // lynxui file browser

namespace {

std::string ToLowerCopy(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

bool HasExtensionInsensitive(const std::string& name, const std::string& ext) {
    if (ext.empty() || ext == "*" || ext == "*.*") return true;
    std::string normExt = (ext[0] == '*') ? ext.substr(1) : ext;
    if (normExt.empty()) return true;
    if (normExt[0] != '.') normExt = "." + normExt;
    if (name.size() < normExt.size()) return false;
    return ToLowerCopy(name.substr(name.size() - normExt.size())) == ToLowerCopy(normExt);
}

std::string FormatHumanSize(uint64_t bytes) {
    char buf[32];
    if (bytes < 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024ULL * 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        std::snprintf(buf, sizeof(buf), "%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    }
    return buf;
}

std::string JoinPosixPath(const std::string& dir, const std::string& name) {
    if (dir.empty() || dir == ".") return name;
    if (dir == "/") return "/" + name;
    if (dir.back() == '/') return dir + name;
    return dir + "/" + name;
}

std::string ParentPosixPath(const std::string& path) {
    if (path.empty() || path == "/") return "/";
    std::string p = path;
    while (p.size() > 1 && p.back() == '/') p.pop_back();
    size_t slash = p.find_last_of('/');
    if (slash == std::string::npos) return ".";
    if (slash == 0) return "/";
    return p.substr(0, slash);
}

bool IsPosixDir(const std::string& path) {
    if (path.empty()) return false;
    struct stat st{};
    return (stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode));
}

bool IsPosixFile(const std::string& path) {
    if (path.empty()) return false;
    struct stat st{};
    return (stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode));
}

std::string ResolvePosixDir(const std::string& rawDir) {
    char resolvedBuf[PATH_MAX] = "";
    std::string candidate = rawDir.empty() ? "." : rawDir;
    if (IsPosixFile(candidate)) {
        candidate = ParentPosixPath(candidate);
    }
    if (realpath(candidate.c_str(), resolvedBuf) != nullptr && IsPosixDir(resolvedBuf)) {
        return std::string(resolvedBuf);
    }
    if (realpath(".", resolvedBuf) != nullptr) {
        return std::string(resolvedBuf);
    }
    return "/";
}

std::string GetExeDirPosix() {
    char path[PATH_MAX] = "";
    ssize_t len = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (len > 0) {
        path[len] = '\0';
        char* lastSlash = std::strrchr(path, '/');
        if (lastSlash) {
            *(lastSlash + 1) = '\0';
            return ResolvePosixDir(path);
        }
    }
    return "";
}

struct FbEntry {
    std::string name;
    bool isDir = false;
    uint64_t size = 0;
};

struct FbPlace {
    std::string label;
    std::string path;
    bool isFavorite = false;
};

bool ConfirmOverwriteModal(const X11Window& parent, const std::string& targetPath) {
    X11Window dlg;
    const float fs = parent.FontScale();
    const int dlgW = static_cast<int>(std::lround(440 * fs));
    const int dlgH = static_cast<int>(std::lround(125 * fs));
    if (!dlg.CreateRelativeTo(parent, "Overwrite File?", dlgW, dlgH, 160, 180, false)) {
        return false;
    }

    bool confirmed = false;
    const int pad   = static_cast<int>(std::lround(12 * fs));
    const int rowH  = static_cast<int>(std::lround(20 * fs));
    const int ctrlH = static_cast<int>(std::lround(24 * fs));
    int y = static_cast<int>(std::lround(14 * fs));

    Widget msg1{};
    msg1.type = WidgetType::Label;
    msg1.rect = {pad, y, dlgW - pad * 2, rowH};
    msg1.text = "File already exists. Overwrite it?";
    dlg.AddWidget(msg1);
    y += rowH + 4;

    Widget msg2{};
    msg2.type = WidgetType::Label;
    msg2.rect = {pad, y, dlgW - pad * 2, rowH};
    msg2.text = targetPath;
    msg2.hasCustomTextColor = true;
    msg2.textColor = {175, 195, 225, 255};
    dlg.AddWidget(msg2);
    y += rowH + 16;

    int btnW = static_cast<int>(std::lround(110 * fs));
    Widget okBtn{};
    okBtn.type = WidgetType::Button;
    okBtn.rect = {dlgW - pad - btnW * 2 - 8, y, btnW, ctrlH};
    okBtn.text = "Overwrite";
    okBtn.on_click = [&confirmed, &dlg](int) {
        confirmed = true;
        dlg.Close();
    };
    dlg.AddWidget(okBtn);

    Widget cancelBtn{};
    cancelBtn.type = WidgetType::Button;
    cancelBtn.rect = {dlgW - pad - btnW, y, btnW, ctrlH};
    cancelBtn.text = "Cancel";
    cancelBtn.on_click = [&dlg](int) {
        dlg.Close();
    };
    dlg.AddWidget(cancelBtn);

    dlg.Show(true);
    X11Window::RunModalLoop(dlg);
    return confirmed;
}

} // namespace

FileDialogResult ShowFileDialog(NativeWindow& parent, const FileDialogOptions& opts) {
    FileDialogResult result{};

    X11Window dlg;
    const float fs = parent.FontScale();
    const int dlgW = static_cast<int>(std::lround(790 * fs));
    const int dlgH = static_cast<int>(std::lround(530 * fs));

    std::string title = opts.title;
    if (title.empty()) {
        switch (opts.mode) {
            case FileDialogMode::SaveFile:     title = "Save File"; break;
            case FileDialogMode::SelectFolder: title = "Select Folder"; break;
            case FileDialogMode::OpenFiles:    title = "Select File(s)"; break;
            default:                           title = "Open File"; break;
        }
    }

    if (!dlg.CreateRelativeTo(parent, title, dlgW, dlgH, 50, 50, false)) {
        return result;
    }

    struct BrowserState {
        std::string currentDir;
        std::string filterText;
        std::string filenameText;
        std::string newFolderText;
        bool showHidden = false;
        bool showNewFolder = false;
        int selectedFilterIdx = 0;

        std::vector<FbPlace> places;
        std::vector<FbEntry> entries;
        int selectedPlaceIdx = -1;
        int selectedEntryIdx = -1;

        int lastClickRow = -1;
        std::chrono::steady_clock::time_point lastClickTime{};

        // widget IDs
        int favBtnId = 0;
        int pathInputId = 0;
        int newDirLblId = 0, newDirInpId = 0, newDirCreateId = 0, newDirCancelId = 0;
        int placesListId = 0;
        int entriesListId = 0;
        int fileInputId = 0;
        int filterComboId = 0;
    };

    auto st = std::make_shared<BrowserState>();
    st->currentDir   = ResolvePosixDir(opts.initialDir);
    st->filenameText = opts.defaultFilename;

    const bool isFolderMode = (opts.mode == FileDialogMode::SelectFolder);
    const bool isSaveMode   = (opts.mode == FileDialogMode::SaveFile);

    std::vector<FileFilter> activeFilters = opts.filters;
    if (!isFolderMode) {
        bool hasAll = false;
        for (const auto& f : activeFilters) {
            if (f.extension.empty() || f.extension == "*" || f.extension == "*.*") {
                hasAll = true;
                break;
            }
        }
        if (!hasAll) {
            activeFilters.push_back({"All Files (*.*)", ""});
        }
    }

    const int pad   = static_cast<int>(std::lround(12 * fs));
    const int ctrlH = static_cast<int>(std::lround(23 * fs));
    const int innerW = dlgW - pad * 2;

    auto SetInputSafe = [&dlg](int id, const std::string& val) {
        if (auto* w = dlg.FindWidget(id)) {
            w->input.buffer = val;
            w->input.caret = val.size();
            w->input.selAnchor = val.size();
            dlg.InvalidateRectRegion(w->rect);
        }
    };

    auto RebuildPlaces = [st, &opts, &dlg]() {
        st->places.clear();
        const char* homeEnv = std::getenv("HOME");
        std::string home = (homeEnv && homeEnv[0] != '\0') ? homeEnv : "";
        if (!home.empty() && IsPosixDir(home)) {
            st->places.push_back({"Home", ResolvePosixDir(home), false});
            const char* subs[] = {"Desktop", "Documents", "Downloads", "Music", "Pictures", "Videos"};
            for (const char* sub : subs) {
                std::string cand = JoinPosixPath(home, sub);
                if (IsPosixDir(cand)) {
                    st->places.push_back({sub, ResolvePosixDir(cand), false});
                }
            }
        }
        std::string exeDir = GetExeDirPosix();
        if (!exeDir.empty() && IsPosixDir(exeDir)) {
            st->places.push_back({"App Dir", exeDir, false});
        }
        if (IsPosixDir("/")) {
            st->places.push_back({"Filesystem (/)", "/", false});
        }
        if (opts.favoriteDirs) {
            for (const auto& fav : *opts.favoriteDirs) {
                if (fav.empty()) continue;
                size_t slash = fav.find_last_of('/');
                std::string disp = (slash != std::string::npos && slash + 1 < fav.size())
                    ? fav.substr(slash + 1) : fav;
                st->places.push_back({"* " + disp, fav, true});
            }
        }

        st->selectedPlaceIdx = -1;
        for (int i = 0; i < static_cast<int>(st->places.size()); ++i) {
            if (st->places[i].path == st->currentDir) {
                st->selectedPlaceIdx = i;
                break;
            }
        }
        dlg.SyncListBox(st->placesListId, static_cast<int>(st->places.size()), st->selectedPlaceIdx, true);
    };

    auto UpdateFavButtonLabel = [st, &opts, &dlg]() {
        if (!opts.favoriteDirs || st->favBtnId <= 0) return;
        bool isFav = (std::find(opts.favoriteDirs->begin(), opts.favoriteDirs->end(), st->currentDir) != opts.favoriteDirs->end());
        dlg.SetWidgetText(st->favBtnId, isFav ? "Unpin Favorite" : "+ Favorite");
    };

    auto RefreshEntries = [st, &dlg, isFolderMode, &activeFilters, SetInputSafe, RebuildPlaces, UpdateFavButtonLabel]() {
        st->entries.clear();
        st->selectedEntryIdx = -1;
        st->lastClickRow = -1;
        st->currentDir = ResolvePosixDir(st->currentDir);
        SetInputSafe(st->pathInputId, st->currentDir);

        DIR* dir = opendir(st->currentDir.c_str());
        if (dir) {
            std::string filterLower = ToLowerCopy(st->filterText);
            std::string activeExt;
            if (!isFolderMode && st->selectedFilterIdx >= 0 && st->selectedFilterIdx < static_cast<int>(activeFilters.size())) {
                activeExt = activeFilters[st->selectedFilterIdx].extension;
            }

            struct dirent* ent = nullptr;
            while ((ent = readdir(dir)) != nullptr) {
                std::string name(ent->d_name);
                if (name == "." || name == "..") continue;
                if (!st->showHidden && !name.empty() && name[0] == '.') continue;
                if (!filterLower.empty() && ToLowerCopy(name).find(filterLower) == std::string::npos) continue;

                std::string fullPath = JoinPosixPath(st->currentDir, name);
                struct stat s{};
                if (stat(fullPath.c_str(), &s) != 0) continue;

                bool isDir = S_ISDIR(s.st_mode);
                if (!isDir) {
                    if (isFolderMode) continue;
                    if (!HasExtensionInsensitive(name, activeExt)) continue;
                }
                st->entries.push_back({name, isDir, isDir ? 0ULL : static_cast<uint64_t>(s.st_size)});
            }
            closedir(dir);
        }

        std::sort(st->entries.begin(), st->entries.end(), [](const FbEntry& a, const FbEntry& b) {
            if (a.isDir != b.isDir) return a.isDir;
            std::string la = ToLowerCopy(a.name);
            std::string lb = ToLowerCopy(b.name);
            if (la != lb) return la < lb;
            return a.name < b.name;
        });

        dlg.SyncListBox(st->entriesListId, static_cast<int>(st->entries.size()), -1, true);
        RebuildPlaces();
        UpdateFavButtonLabel();
    };

    auto ConfirmSelection = [st, &opts, &dlg, &result, isFolderMode, isSaveMode, RefreshEntries]() {
        if (isFolderMode) {
            std::string chosen = st->currentDir;
            if (st->selectedEntryIdx >= 0 && st->selectedEntryIdx < static_cast<int>(st->entries.size()) &&
                st->entries[st->selectedEntryIdx].isDir) {
                std::string sub = JoinPosixPath(st->currentDir, st->entries[st->selectedEntryIdx].name);
                if (IsPosixDir(sub)) chosen = sub;
            }
            result.accepted = true;
            result.paths    = {chosen};
            result.lastDir  = chosen;
            dlg.Close();
            return;
        }

        std::string raw = st->filenameText;
        while (!raw.empty() && (raw.back() == ' ' || raw.back() == '\r' || raw.back() == '\n')) {
            raw.pop_back();
        }
        if (raw.empty() && st->selectedEntryIdx >= 0 && st->selectedEntryIdx < static_cast<int>(st->entries.size())) {
            raw = st->entries[st->selectedEntryIdx].name;
        }
        if (raw.empty()) return;

        std::string candidate = (raw[0] == '/') ? raw : JoinPosixPath(st->currentDir, raw);
        if (IsPosixDir(candidate)) {
            st->currentDir = candidate;
            st->filenameText.clear();
            RefreshEntries();
            return;
        }

        if (isSaveMode && !opts.defaultExt.empty()) {
            size_t slash = candidate.find_last_of('/');
            size_t dot   = candidate.find_last_of('.');
            if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) {
                candidate += (opts.defaultExt[0] == '.') ? opts.defaultExt : ("." + opts.defaultExt);
            }
        }

        if (!isSaveMode && !IsPosixFile(candidate)) {
            return;
        }
        if (isSaveMode && IsPosixFile(candidate)) {
            if (!ConfirmOverwriteModal(dlg, candidate)) {
                return;
            }
        }

        result.accepted = true;
        result.paths    = {candidate};
        result.lastDir  = ParentPosixPath(candidate);
        dlg.Close();
    };

    int y = static_cast<int>(std::lround(10 * fs));

    // row 1: top toolbar
    {
        int x = pad;
        auto AddToolBtn = [&](const char* txt, std::function<void(int)> cb) -> int {
            int w = dlg.MeasureText(txt) + static_cast<int>(std::lround(20 * fs));
            Widget b{};
            b.type = WidgetType::Button;
            b.rect = {x, y, w, ctrlH};
            b.text = txt;
            b.on_click = std::move(cb);
            int id = dlg.AddWidget(b);
            x += w + 6;
            return id;
        };

        AddToolBtn("Up", [st, RefreshEntries](int) {
            std::string p = ParentPosixPath(st->currentDir);
            if (!p.empty() && p != st->currentDir) {
                st->currentDir = p;
                RefreshEntries();
            }
        });

        AddToolBtn("New Folder", [st, &dlg, SetInputSafe](int) {
            st->showNewFolder = !st->showNewFolder;
            st->newFolderText.clear();
            SetInputSafe(st->newDirInpId, "");
            dlg.SetWidgetVisible(st->newDirLblId, st->showNewFolder);
            dlg.SetWidgetVisible(st->newDirInpId, st->showNewFolder);
            dlg.SetWidgetVisible(st->newDirCreateId, st->showNewFolder);
            dlg.SetWidgetVisible(st->newDirCancelId, st->showNewFolder);
            if (st->showNewFolder) dlg.SetFocus(st->newDirInpId);
        });

        AddToolBtn("Refresh", [RefreshEntries](int) {
            RefreshEntries();
        });

        if (opts.favoriteDirs) {
            int favW = dlg.MeasureText("Unpin Favorite") + static_cast<int>(std::lround(20 * fs));
            Widget fb{};
            fb.type = WidgetType::Button;
            fb.rect = {x, y, favW, ctrlH};
            fb.text = "+ Favorite";
            fb.on_click = [st, &opts, RebuildPlaces, UpdateFavButtonLabel](int) {
                if (!opts.favoriteDirs) return;
                auto it = std::find(opts.favoriteDirs->begin(), opts.favoriteDirs->end(), st->currentDir);
                if (it != opts.favoriteDirs->end()) {
                    opts.favoriteDirs->erase(it);
                } else if (IsPosixDir(st->currentDir)) {
                    opts.favoriteDirs->push_back(st->currentDir);
                }
                if (opts.onFavoritesChanged) opts.onFavoritesChanged();
                RebuildPlaces();
                UpdateFavButtonLabel();
            };
            st->favBtnId = dlg.AddWidget(fb);
            x += favW + 10;
        }

        int chkW = dlg.MeasureText("Show Hidden") + static_cast<int>(std::lround(28 * fs));
        Widget hidChk{};
        hidChk.type = WidgetType::CheckBox;
        hidChk.rect = {pad + innerW - chkW, y, chkW, ctrlH};
        hidChk.text = "Show Hidden";
        hidChk.checked = st->showHidden;
        hidChk.on_toggle = [st, RefreshEntries](int, bool v) {
            st->showHidden = v;
            RefreshEntries();
        };
        dlg.AddWidget(hidChk);

        int searchLblW = dlg.MeasureText("Filter:") + static_cast<int>(std::lround(8 * fs));
        int searchInpW = (std::max)(80, (pad + innerW - chkW - 10) - (x + searchLblW + 4));
        Widget sLbl{};
        sLbl.type = WidgetType::Label;
        sLbl.rect = {x, y, searchLblW, ctrlH};
        sLbl.text = "Filter:";
        dlg.AddWidget(sLbl);

        Widget sInp{};
        sInp.type = WidgetType::TextInput;
        sInp.rect = {x + searchLblW + 4, y, searchInpW, ctrlH};
        sInp.input.on_change = [st, RefreshEntries](const std::string& cur) {
            st->filterText = cur;
            RefreshEntries();
        };
        dlg.AddWidget(sInp);
        y += ctrlH + 6;
    }

    // row 2: path bar
    {
        int pLblW = dlg.MeasureText("Path:") + static_cast<int>(std::lround(8 * fs));
        Widget pLbl{};
        pLbl.type = WidgetType::Label;
        pLbl.rect = {pad, y, pLblW, ctrlH};
        pLbl.text = "Path:";
        dlg.AddWidget(pLbl);

        Widget pInp{};
        pInp.type = WidgetType::TextInput;
        pInp.rect = {pad + pLblW + 4, y, innerW - pLblW - 4, ctrlH};
        pInp.input.buffer = st->currentDir;
        pInp.input.caret = st->currentDir.size();
        pInp.input.selAnchor = st->currentDir.size();
        pInp.input.on_submit = [st, RefreshEntries, SetInputSafe](const std::string& typed) {
            if (IsPosixDir(typed)) {
                st->currentDir = typed;
                RefreshEntries();
            } else if (IsPosixFile(typed)) {
                st->currentDir = ParentPosixPath(typed);
                size_t slash = typed.find_last_of('/');
                st->filenameText = (slash != std::string::npos) ? typed.substr(slash + 1) : typed;
                SetInputSafe(st->fileInputId, st->filenameText);
                RefreshEntries();
            } else {
                SetInputSafe(st->pathInputId, st->currentDir);
            }
        };
        st->pathInputId = dlg.AddWidget(pInp);
        y += ctrlH + 6;
    }

    // row 3: inline folder path bar
    {
        int nfLblW = dlg.MeasureText("New Folder:") + static_cast<int>(std::lround(8 * fs));
        int nfInpW = static_cast<int>(std::lround(230 * fs));
        int crW    = dlg.MeasureText("Create") + static_cast<int>(std::lround(20 * fs));
        int cnW    = dlg.MeasureText("Cancel") + static_cast<int>(std::lround(20 * fs));

        auto HideNewFolder = [st, &dlg]() {
            st->showNewFolder = false;
            dlg.SetWidgetVisible(st->newDirLblId, false);
            dlg.SetWidgetVisible(st->newDirInpId, false);
            dlg.SetWidgetVisible(st->newDirCreateId, false);
            dlg.SetWidgetVisible(st->newDirCancelId, false);
        };

        auto DoCreateFolder = [st, RefreshEntries, HideNewFolder]() {
            if (st->newFolderText.empty()) return;
            std::string newDir = JoinPosixPath(st->currentDir, st->newFolderText);
            mkdir(newDir.c_str(), 0755);
            if (IsPosixDir(newDir)) {
                st->currentDir = newDir;
                HideNewFolder();
                RefreshEntries();
            }
        };

        int nx = pad;
        Widget nfLbl{};
        nfLbl.type = WidgetType::Label;
        nfLbl.rect = {nx, y, nfLblW, ctrlH};
        nfLbl.text = "New Folder:";
        nfLbl.visible = false;
        st->newDirLblId = dlg.AddWidget(nfLbl);
        nx += nfLblW + 4;

        Widget nfInp{};
        nfInp.type = WidgetType::TextInput;
        nfInp.rect = {nx, y, nfInpW, ctrlH};
        nfInp.visible = false;
        nfInp.input.on_change = [st](const std::string& cur) { st->newFolderText = cur; };
        nfInp.input.on_submit = [st, DoCreateFolder](const std::string& cur) {
            st->newFolderText = cur;
            DoCreateFolder();
        };
        st->newDirInpId = dlg.AddWidget(nfInp);
        nx += nfInpW + 6;

        Widget crBtn{};
        crBtn.type = WidgetType::Button;
        crBtn.rect = {nx, y, crW, ctrlH};
        crBtn.text = "Create";
        crBtn.visible = false;
        crBtn.on_click = [DoCreateFolder](int) { DoCreateFolder(); };
        st->newDirCreateId = dlg.AddWidget(crBtn);
        nx += crW + 6;

        Widget cnBtn{};
        cnBtn.type = WidgetType::Button;
        cnBtn.rect = {nx, y, cnW, ctrlH};
        cnBtn.text = "Cancel";
        cnBtn.visible = false;
        cnBtn.on_click = [HideNewFolder](int) { HideNewFolder(); };
        st->newDirCancelId = dlg.AddWidget(cnBtn);
    }

    // reserve footer space
    const int footerH = isFolderMode ? (ctrlH + 22) : (ctrlH * 2 + 30);
    const int bodyH   = (std::max)(140, dlgH - y - footerH - pad);
    const int sideW   = static_cast<int>(std::lround(170 * fs));
    const int listX   = pad + sideW + 8;
    const int listW   = innerW - sideW - 8;

    // left sidebar
    {
        Widget pl{};
        pl.type = WidgetType::ListBox;
        pl.rect = {pad, y, sideW, bodyH};
        pl.listBox.showHeader = true;
        pl.listBox.showIndexColumn = false;
        pl.listBox.contentHeader = "Places & Favorites";
        pl.listBox.followCurrent = false;
        pl.listBox.invertWheelScrub = false;
        pl.listBox.scrollbarVisible = true;
        pl.listBox.scrollbarWidth = 10;
        pl.listBox.get_row_text = [st](int row) -> std::string {
            if (row < 0 || row >= static_cast<int>(st->places.size())) return "";
            return st->places[row].label;
        };
        pl.listBox.on_select_row = [st, RefreshEntries](int row) {
            if (row >= 0 && row < static_cast<int>(st->places.size())) {
                const std::string& p = st->places[row].path;
                if (IsPosixDir(p)) {
                    st->currentDir = p;
                    RefreshEntries();
                }
            }
        };
        st->placesListId = dlg.AddWidget(pl);
    }

    // right table
    {
        Widget el{};
        el.type = WidgetType::ListBox;
        el.rect = {listX, y, listW, bodyH};
        el.listBox.showHeader = true;
        el.listBox.followCurrent = false;
        el.listBox.invertWheelScrub = false;
        el.listBox.scrollbarVisible = true;
        el.listBox.scrollbarWidth = 10;
        el.listBox.columns = {
            {"Name", 0},
            {"Size", 86}
        };
        el.listBox.get_cell = [st](int row, int col) -> TableCell {
            TableCell cell{};
            if (row < 0 || row >= static_cast<int>(st->entries.size())) return cell;
            const auto& item = st->entries[row];
            if (col == 0) {
                cell.text = item.isDir ? ("[DIR] " + item.name) : item.name;
                if (item.isDir) {
                    cell.color = {245, 218, 120, 255};
                    cell.hasCustomColor = true;
                }
            } else if (col == 1) {
                cell.text = item.isDir ? "<DIR>" : FormatHumanSize(item.size);
                if (item.isDir) {
                    cell.color = {150, 156, 170, 255};
                    cell.hasCustomColor = true;
                }
            }
            return cell;
        };
        el.listBox.on_select_row = [st, isFolderMode, SetInputSafe, RefreshEntries, ConfirmSelection](int row) {
            if (row < 0 || row >= static_cast<int>(st->entries.size())) return;
            auto now = std::chrono::steady_clock::now();
            bool isDoubleClick = (row == st->lastClickRow) &&
                (std::chrono::duration_cast<std::chrono::milliseconds>(now - st->lastClickTime).count() < 400);
            st->lastClickRow  = row;
            st->lastClickTime = now;
            st->selectedEntryIdx = row;

            const auto& item = st->entries[row];
            if (!item.isDir && !isFolderMode) {
                st->filenameText = item.name;
                SetInputSafe(st->fileInputId, item.name);
            }

            if (isDoubleClick) {
                if (item.isDir) {
                    st->currentDir = JoinPosixPath(st->currentDir, item.name);
                    RefreshEntries();
                } else if (!isFolderMode) {
                    ConfirmSelection();
                }
            }
        };
        st->entriesListId = dlg.AddWidget(el);
    }

    y += bodyH + 8;

    // footer row
    if (!isFolderMode) {
        int fLblW = dlg.MeasureText("File:") + static_cast<int>(std::lround(8 * fs));
        int cbW   = static_cast<int>(std::lround(215 * fs));
        int inpW  = (std::max)(120, innerW - fLblW - cbW - 12);

        Widget fLbl{};
        fLbl.type = WidgetType::Label;
        fLbl.rect = {pad, y, fLblW, ctrlH};
        fLbl.text = "File:";
        dlg.AddWidget(fLbl);

        Widget fInp{};
        fInp.type = WidgetType::TextInput;
        fInp.rect = {pad + fLblW + 4, y, inpW, ctrlH};
        fInp.input.buffer = st->filenameText;
        fInp.input.caret = st->filenameText.size();
        fInp.input.selAnchor = st->filenameText.size();
        fInp.input.on_change = [st](const std::string& cur) { st->filenameText = cur; };
        fInp.input.on_submit = [st, ConfirmSelection](const std::string& cur) {
            st->filenameText = cur;
            ConfirmSelection();
        };
        st->fileInputId = dlg.AddWidget(fInp);

        Widget fCb{};
        fCb.type = WidgetType::ComboBox;
        fCb.rect = {pad + innerW - cbW, y, cbW, ctrlH};
        for (const auto& f : activeFilters) {
            fCb.combo.items.push_back(f.label);
        }
        fCb.combo.selectedIndex = 0;
        fCb.combo.on_select = [st, RefreshEntries](int idx, const std::string&) {
            st->selectedFilterIdx = idx;
            RefreshEntries();
        };
        st->filterComboId = dlg.AddWidget(fCb);
        y += ctrlH + 8;
    }

    // bottom action buttons
    {
        Widget sep{};
        sep.type = WidgetType::Separator;
        sep.rect = {pad, y, innerW, 1};
        dlg.AddWidget(sep);
        y += 8;

        const char* okLabel = isFolderMode ? "Select Folder" : (isSaveMode ? "Save" : "Open");
        int okW     = dlg.MeasureText(okLabel) + static_cast<int>(std::lround(28 * fs));
        int cancelW = dlg.MeasureText("Cancel") + static_cast<int>(std::lround(28 * fs));

        Widget okBtn{};
        okBtn.type = WidgetType::Button;
        okBtn.rect = {pad + innerW - okW - cancelW - 8, y, okW, ctrlH + 2};
        okBtn.text = okLabel;
        okBtn.on_click = [ConfirmSelection](int) {
            ConfirmSelection();
        };
        dlg.AddWidget(okBtn);

        Widget cancelBtn{};
        cancelBtn.type = WidgetType::Button;
        cancelBtn.rect = {pad + innerW - cancelW, y, cancelW, ctrlH + 2};
        cancelBtn.text = "Cancel";
        cancelBtn.on_click = [&dlg](int) {
            dlg.Close();
        };
        dlg.AddWidget(cancelBtn);
    }

    RefreshEntries();
    parent.SetModalChild(&dlg);
    dlg.Show(true);
    X11Window::RunModalLoop(dlg);
    if (parent.ModalChild() == &dlg) {
        parent.SetModalChild(nullptr);
    }
    return result;
}

#endif // _WIN32

} // namespace lynxui
