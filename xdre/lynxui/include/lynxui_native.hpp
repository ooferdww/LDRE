/* lynxui: OS Native routing
 * Author(s): ooferdww */

#pragma once

#ifdef _WIN32
#include "lynxui_win32.hpp"
namespace lynxui {
using NativeWindow = Win32Window;
}
#else
#include "lynxui_x11.hpp"
namespace lynxui {
using NativeWindow = X11Window;
}
#endif
