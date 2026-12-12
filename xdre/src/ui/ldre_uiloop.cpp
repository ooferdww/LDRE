/* LDRE: UI loop
 * Author(s): ooferdww */

#include <cstring>
#ifndef _WIN32
#include <malloc.h>
#include <unistd.h>
#endif
#include "SDL.h"
#include "ldre.hpp"
#include "ldre_mainwindow.hpp"

#ifndef PACKAGE_STRING
#define PACKAGE_STRING "LDRE beta"
#endif

extern "C" {
    extern SDL_Window* sdl_window;
}

int main(int argc, char** argv) {
#ifndef _WIN32
    mallopt(M_ARENA_MAX, 2);
#endif
#ifdef _WIN32
    // anchor working dir to folder containing ldre executable
    char exePath[MAX_PATH] = "";
    if (GetModuleFileNameA(NULL, exePath, MAX_PATH) > 0) {
        char* lastSlash = std::strrchr(exePath, '\\');
        if (!lastSlash) lastSlash = std::strrchr(exePath, '/');
        if (lastSlash) {
            *lastSlash = '\0';
            SetCurrentDirectoryA(exePath);
        }
    }
#else
    char exePath[4096] = "";
    ssize_t len = readlink("/proc/self/exe", exePath, sizeof(exePath) - 1);
    if (len > 0) {
        exePath[len] = '\0';
        char* lastSlash = std::strrchr(exePath, '/');
        if (lastSlash) {
            *lastSlash = '\0';
            if (chdir(exePath) != 0) {
                // ignore if chdir fails
            }
        }
    }
#endif

    // init game
    xdre::init(argc, argv);

    LdreMainWindow mainWindow(argc, argv);
    if (!mainWindow.CreateAndShow(PACKAGE_STRING)) {
        return 1;
    }
#ifndef _WIN32
    malloc_trim(0);
#endif

    // restore dsda previous position
    if (sdl_window) {
        int dX = mainWindow.GetDoomPosX();
        int dY = mainWindow.GetDoomPosY();
        if (dX >= 0 && dY >= 0 && dX < 30000 && dY < 30000) {
            SDL_SetWindowPosition(sdl_window, dX, dY);
        }
    }

    // pump dsda SDL events independently
    lynxui::NativeWindow::RunMessageLoop([&]() {
        xdre::doSdlEvents();
        mainWindow.PollBackgroundTasks();
    });

    // save window pos upon closing
    int gx = -1, gy = -1;
    if (mainWindow.NativeWindow().GetWindowPos(gx, gy) && gx >= 0 && gy >= 0) {
        mainWindow.SetGuiPos(gx, gy);
    }

    if (sdl_window && !(SDL_GetWindowFlags(sdl_window) & SDL_WINDOW_MINIMIZED)) {
        int dx = 0, dy = 0;
        SDL_GetWindowPosition(sdl_window, &dx, &dy);
        if (dx >= 0 && dy >= 0) {
            mainWindow.SetDoomPos(dx, dy);
        }
    }

    mainWindow.WriteConfig();
    return 0;
}
