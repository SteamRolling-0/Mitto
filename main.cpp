/*
 * Game Launcher
 * -------------
 * A dark, customisable launcher for games installed outside of Steam, Epic & co.
 *
 *  - Library grid of cover art. Covers come from (in order): an image you
 *    choose, an image found in the game's folder (cover.jpg, poster.png, ...),
 *    or a cover generated automatically from the game's icon and name.
 *  - Borderless window with its own title bar that still snaps, resizes,
 *    maximises and supports F11 fullscreen.
 *  - Favourites, filters, search, sorting, play-time tracking, drag & drop
 *    (drop an .exe to add a game, drop an image on a game to set its cover),
 *    keyboard control and a settings sheet (accent colour, background, cover
 *    size, behaviour) that is saved between runs.
 *
 * Everything is drawn by hand: GDI can't anti-alias shapes, so this file has
 * a tiny software renderer (signed-distance rounded rects, circles, lines,
 * polygons and soft shadows) drawing into a DIB, with GDI used for text.
 * Images (JPG/PNG/BMP/GIF) are decoded with GDI+, which ships with Windows and
 * is loaded at runtime, so no extra libraries are needed to build.
 *
 * Build: Dev-C++, -std=c++11, MinGW base laaibraries only.
 * Linker flags: -mwindows -lcomctl32 -lcomdlg32 -lgdi32
 *
 * Data: games.dat (UTF-8 text), settings.ini and a covers\ folder, all next to
 * the launcher's .exe.
 */

#define UNICODE
#define _UNICODE
#ifndef WINVER
#define WINVER 0x0501
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#ifndef _WIN32_IE
#define _WIN32_IE 0x0600
#endif

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>

#include <string>
#include <vector>
#include <map>
#include <algorithm>
#include <sstream>
#include <iomanip>
#include <ctime>
#include <cmath>
#include <cstring>

#ifndef CLEARTYPE_QUALITY
#define CLEARTYPE_QUALITY 5
#endif
#ifndef SM_CXPADDEDBORDER
#define SM_CXPADDEDBORDER 92
#endif
#ifndef WM_NCMOUSELEAVE
#define WM_NCMOUSELEAVE 0x02A2
#endif
#ifndef TME_NONCLIENT
#define TME_NONCLIENT 0x00000010
#endif
#ifndef WM_MOUSEWHEEL
#define WM_MOUSEWHEEL 0x020A
#endif
#ifndef VK_OEM_COMMA
#define VK_OEM_COMMA 0xBC
#endif

#include "src/model.hpp"
#include "src/graphics.hpp"
#include "src/state.hpp"
#include "src/painting.hpp"
#include "src/editor.hpp"
#include "src/actions.hpp"
#include "src/window.hpp"
#include "src/entry.hpp"
