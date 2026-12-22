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

// ===========================================================================
// Data
// ===========================================================================

struct Game
{
    std::wstring name;
    std::wstring exe;        // full path to the executable (or a URI like steam://)
    std::wstring args;       // command-line arguments
    std::wstring workDir;    // "Start in" folder; empty = folder of the exe
    std::wstring genre;
    std::wstring developer;
    std::wstring notes;
    std::wstring cover;      // custom cover image (relative to the launcher folder, or absolute)
    long long    playCount;
    long long    lastPlayed; // time_t, 0 = never
    long long    playSeconds;
    long long    added;      // time_t
    bool         favorite;
    unsigned     uid;        // runtime-only id (stable while the launcher runs)

    // Cached "does the executable exist?" answer. Painting asks this for every
    // visible card (and for the whole library to count missing games), so it must
    // not hit the file system on each repaint. See CanLaunch().
    mutable DWORD       launchTick;
    mutable signed char launchState;   // -1 unknown, 0 missing, 1 present

    Game() : playCount(0), lastPlayed(0), playSeconds(0), added(0), favorite(false), uid(0),
             launchTick(0), launchState(-1) {}
};

enum Filter { F_ALL, F_FAV, F_RECENT, F_UNPLAYED, F_MISSING, F_COUNT };
static const wchar_t* kFilterNames[F_COUNT] = { L"All games", L"Favorites", L"Recently played",
                                                L"Not played yet", L"Missing files" };

enum PanelMode { PANEL_ALWAYS, PANEL_SELECTED, PANEL_HIDDEN };
static const wchar_t* kPanelModeNames[3] = { L"Always", L"On select", L"Hidden" };

enum SortMode { SORT_NAME, SORT_RECENT, SORT_PLAYTIME, SORT_ADDED, SORT_COUNT };
static const wchar_t* kSortNames[SORT_COUNT] = { L"Name", L"Recently played", L"Play time", L"Recently added" };

struct Settings
{
    int  accent, theme, coverSize, sortMode, filter;
    int  customAccent; // packed 0xRRGGBB custom colour
    int  panelMode, panelPrev;
    bool showTitles, minimizeOnPlay, confirmRemove, showSearch;
    int  winX, winY, winW, winH;
    bool winMax;
};

static std::vector<Game> g_games;
static std::vector<int>  g_view;          // indices into g_games shown in the grid
static unsigned          g_nextUid = 1;
static unsigned          g_selUid = 0;    // selected game (0 = none)
static Settings          g_set;
static std::wstring      g_appDir, g_dataPath, g_iniPath;

static const wchar_t* kAppTitle = L"Mitto";

// ===========================================================================
// Theme
// ===========================================================================

struct Palette
{
    const wchar_t* name;
    COLORREF side, base, card, raised, line, text, muted, faint;
};

static const Palette kThemes[] = {
    { L"Midnight", RGB(0x07,0x09,0x0D), RGB(0x0C,0x0E,0x13), RGB(0x14,0x17,0x1E), RGB(0x1B,0x1F,0x28),
                   RGB(0x27,0x2C,0x37), RGB(0xDD,0xE1,0xE8), RGB(0x92,0x99,0xA7), RGB(0x62,0x6B,0x7A) },
    { L"Light", RGB(0xE9,0xEC,0xF1), RGB(0xF4,0xF5,0xF8), RGB(0xFF,0xFF,0xFF), RGB(0xE8,0xEB,0xF1),
                RGB(0xD7,0xDC,0xE5), RGB(0x20,0x25,0x30), RGB(0x66,0x6F,0x7D), RGB(0x91,0x99,0xA5) },
};
static const int THEME_COUNT = sizeof(kThemes) / sizeof(kThemes[0]);

struct Accent { const wchar_t* name; COLORREF color; };
static const Accent kAccents[] = {
    { L"Indigo", RGB(0x58,0x5B,0xD8) }, { L"Blue",   RGB(0x2F,0x70,0xD8) },
    { L"Cyan",   RGB(0x08,0x98,0xB5) }, { L"Green",  RGB(0x1D,0xA5,0x55) },
    { L"Gold",   RGB(0xC5,0x91,0x08) }, { L"Orange", RGB(0xD9,0x61,0x1D) },
    { L"Red",    RGB(0xD4,0x3F,0x42) }, { L"Pink",   RGB(0xD0,0x3D,0x88) },
};
static const int ACCENT_COUNT = sizeof(kAccents) / sizeof(kAccents[0]);

// Covers use the 1280x1580 shape (64:79), so 1280x1580 artwork fits without cropping.
static const int kCoverSizes[3][2] = { { 136, 168 }, { 164, 202 }, { 200, 247 } };
static const wchar_t* kCoverSizeNames[3] = { L"Small", L"Medium", L"Large" };

static Palette  T = kThemes[0];
static COLORREF A = kAccents[0].color;    // accent
static COLORREF A_INK = RGB(255, 255, 255);   // text colour on top of the accent

static const COLORREF C_WHITE = RGB(255, 255, 255);
static const COLORREF C_BLACK = RGB(0, 0, 0);
static const COLORREF C_GREEN = RGB(0x22, 0xC5, 0x5E);
static const COLORREF C_RED   = RGB(0xF0, 0x4F, 0x4F);
static const COLORREF C_GOLD  = RGB(0xFA, 0xC0, 0x15);

static const COLORREF kTilePalette[] = {
    RGB(0x63,0x66,0xF1), RGB(0x3B,0x82,0xF6), RGB(0x06,0xB6,0xD4), RGB(0x22,0xC5,0x5E),
    RGB(0xEA,0xB3,0x08), RGB(0xF9,0x73,0x16), RGB(0xEF,0x44,0x44), RGB(0xEC,0x48,0x99), RGB(0x8B,0x5C,0xF6)
};

// Layout constants, in 96-DPI pixels (scaled with S()).
static const int TITLE_H   = 52;
static const int SIDEBAR_W = 240;    // full sidebar
static const int RAIL_W    = 68;     // icon-only sidebar on small windows
static const int PANEL_W   = 376;    // details panel
static const int PANEL_W_S = 304;    // details panel on small windows
static const int WIDE_W    = 1100;   // below this width the layout goes compact
static const int TALL_H    = 700;    // below this height, sheets get compact

static int g_dpi = 96;
static int S(int v) { return MulDiv(v, g_dpi, 96); }
static float Sf(float v) { return v * g_dpi / 96.0f; }

static HINSTANCE g_hInst = NULL;
static HFONT g_fBody, g_fBodySemi, g_fSmall, g_fSmallSemi, g_fTiny, g_fApp, g_fH2, g_fH1, g_fTitle,
             g_fStat, g_fButton, g_fTile;
static int    g_bodyFontH = 18;
static bool   g_variableFont = false;
static HBRUSH g_brRaised = NULL, g_brBase = NULL;

// ===========================================================================
// String / time / path helpers
// ===========================================================================

static std::wstring Utf8ToWide(const std::string& s)
{
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), NULL, 0);
    if (n <= 0) return std::wstring();
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

static std::string WideToUtf8(const std::wstring& w)
{
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), NULL, 0, NULL, NULL);
    if (n <= 0) return std::string();
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}

static std::wstring Lower(const std::wstring& s)
{
    std::wstring r = s;
    if (!r.empty()) CharLowerBuffW(&r[0], (DWORD)r.size());
    return r;
}

static std::wstring Trim(const std::wstring& s)
{
    const wchar_t* ws = L" \t\r\n";
    size_t b = s.find_first_not_of(ws);
    if (b == std::wstring::npos) return std::wstring();
    size_t e = s.find_last_not_of(ws);
    return s.substr(b, e - b + 1);
}

static std::wstring CleanPath(const std::wstring& s)
{
    std::wstring r = Trim(s);
    if (r.size() >= 2 && r[0] == L'"' && r[r.size() - 1] == L'"')
        r = Trim(r.substr(1, r.size() - 2));
    return r;
}

static std::wstring NormalizeNewlines(const std::wstring& s, bool crlf)
{
    std::wstring o;
    o.reserve(s.size());
    for (wchar_t c : s)
    {
        if (c == L'\r') continue;
        if (c == L'\n' && crlf) o += L"\r\n";
        else o += c;
    }
    return o;
}

// Called many times per paint (counts, durations), so avoid a wostringstream here.
static std::wstring ToWStr(long long v)
{
    wchar_t buf[24];
    wchar_t* p = buf + 23;
    *p = L'\0';
    bool neg = v < 0;
    unsigned long long u = neg ? 0ULL - (unsigned long long)v : (unsigned long long)v;
    do { *--p = (wchar_t)(L'0' + (int)(u % 10ULL)); u /= 10ULL; } while (u);
    if (neg) *--p = L'-';
    return std::wstring(p);
}

static long long ParseLL(const std::string& s)
{
    std::istringstream is(s);
    long long v = 0;
    is >> v;
    return is.fail() ? 0 : v;
}

static long long Now() { return (long long)time(NULL); }

static const wchar_t* kMonths[12] = { L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun",
                                      L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec" };

static std::wstring FormatDate(long long t)
{
    if (t <= 0) return L"Unknown";
    time_t tt = (time_t)t;
    struct tm* lt = localtime(&tt);
    if (!lt) return L"Unknown";
    std::wostringstream o;
    o << lt->tm_mday << L' ' << kMonths[lt->tm_mon % 12] << L' ' << (lt->tm_year + 1900);
    return o.str();
}

static std::wstring Ago(long long n, const wchar_t* unit)
{
    return ToWStr(n) + L" " + unit + (n == 1 ? L"" : L"s") + L" ago";
}

static std::wstring FormatRelative(long long t)
{
    if (t <= 0) return L"Never";
    long long d = Now() - t;
    if (d < 0) return FormatDate(t);
    if (d < 60) return L"Just now";
    if (d < 3600) return Ago(d / 60, L"minute");
    if (d < 86400) return Ago(d / 3600, L"hour");
    if (d < 2 * 86400) return L"Yesterday";
    if (d < 30 * 86400) return Ago(d / 86400, L"day");
    return FormatDate(t);
}

static std::wstring FormatDuration(long long sec)
{
    if (sec <= 0) return L"None yet";
    if (sec < 60) return L"< 1m";
    long long m = sec / 60;
    if (m < 60) return ToWStr(m) + L"m";
    return ToWStr(m / 60) + L"h " + ToWStr(m % 60) + L"m";
}

static std::wstring DirOf(const std::wstring& path)
{
    size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return std::wstring();
    if (pos == 2 && path.size() > 1 && path[1] == L':') return path.substr(0, 3);
    return path.substr(0, pos);
}

static std::wstring FileNameOf(const std::wstring& path)
{
    size_t slash = path.find_last_of(L"\\/");
    return (slash == std::wstring::npos) ? path : path.substr(slash + 1);
}

static std::wstring StemOf(const std::wstring& path)
{
    std::wstring file = FileNameOf(path);
    size_t dot = file.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) file = file.substr(0, dot);
    return file;
}

static std::wstring ExtOf(const std::wstring& path)
{
    std::wstring file = FileNameOf(path);
    size_t dot = file.find_last_of(L'.');
    return dot == std::wstring::npos ? std::wstring() : Lower(file.substr(dot));
}

static bool IsUri(const std::wstring& s) { return s.find(L"://") != std::wstring::npos; }

static bool FileExists(const std::wstring& path)
{
    if (path.empty()) return false;
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool DirExists(const std::wstring& path)
{
    if (path.empty()) return false;
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool IsImageFile(const std::wstring& path)
{
    std::wstring e = ExtOf(path);
    return e == L".jpg" || e == L".jpeg" || e == L".png" || e == L".bmp" || e == L".gif" ||
           e == L".tif" || e == L".tiff";
}

static bool IsAbsolutePath(const std::wstring& p)
{
    return (p.size() > 1 && p[1] == L':') || (p.size() > 1 && p[0] == L'\\' && p[1] == L'\\');
}

static std::wstring ResolveAppPath(const std::wstring& p)
{
    if (p.empty() || IsAbsolutePath(p)) return p;
    return g_appDir + L"\\" + p;
}

// The existence check is cached for a couple of seconds: this is called for every
// visible card and for the whole library (the "Missing files" count) on every
// repaint, and a GetFileAttributesW per game per frame stalls on slow or network
// drives. InvalidateLaunchCache() forces a fresh look (window activated, path edited).
static bool CanLaunch(const Game& g)
{
    if (IsUri(g.exe)) return true;
    DWORD now = GetTickCount();
    if (g.launchState >= 0 && (DWORD)(now - g.launchTick) < 2500) return g.launchState != 0;
    g.launchState = FileExists(g.exe) ? 1 : 0;
    g.launchTick = now;
    return g.launchState != 0;
}

static void InvalidateLaunchCache(std::vector<Game>& games)
{
    for (size_t i = 0; i < games.size(); ++i) games[i].launchState = -1;
}

static std::wstring GetText(HWND h)
{
    int n = GetWindowTextLengthW(h);
    if (n <= 0) return std::wstring();
    std::wstring s(n + 1, L'\0');
    int got = GetWindowTextW(h, &s[0], n + 1);
    s.resize(got > 0 ? got : 0);
    return s;
}

static int FindGame(unsigned uid)
{
    if (!uid) return -1;
    for (size_t i = 0; i < g_games.size(); ++i)
        if (g_games[i].uid == uid) return (int)i;
    return -1;
}

static Game* GameByUid(unsigned uid)
{
    int i = FindGame(uid);
    return i < 0 ? NULL : &g_games[i];
}

// ===========================================================================
// Saving / loading
// ===========================================================================

static std::string Escape(const std::string& s)
{
    std::string o;
    o.reserve(s.size());
    for (char c : s)
    {
        if (c == '\\')      o += "\\\\";
        else if (c == '\t') o += "\\t";
        else if (c == '\n') o += "\\n";
        else if (c == '\r') continue;
        else                o += c;
    }
    return o;
}

static std::string Unescape(const std::string& s)
{
    std::string o;
    o.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '\\' && i + 1 < s.size())
        {
            char n = s[++i];
            if (n == 't')      o += '\t';
            else if (n == 'n') o += '\n';
            else               o += n;
        }
        else o += s[i];
    }
    return o;
}

static std::vector<std::string> Split(const std::string& s, char sep)
{
    std::vector<std::string> out;
    size_t start = 0;
    for (;;)
    {
        size_t p = s.find(sep, start);
        if (p == std::string::npos) { out.push_back(s.substr(start)); break; }
        out.push_back(s.substr(start, p - start));
        start = p + 1;
    }
    return out;
}

static bool ReadWholeFile(const std::wstring& path, std::string& out)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    out.clear();
    char buf[8192];
    DWORD got = 0;
    while (ReadFile(f, buf, sizeof(buf), &got, NULL) && got > 0)
        out.append(buf, got);
    CloseHandle(f);
    return true;
}

// Write to a temp file first, then swap it in, so a crash can't corrupt the list.
static bool WriteWholeFile(const std::wstring& path, const std::string& data)
{
    std::wstring tmp = path + L".tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = data.empty() ? TRUE
            : WriteFile(f, data.data(), (DWORD)data.size(), &written, NULL);
    CloseHandle(f);
    if (!ok || written != (DWORD)data.size()) { DeleteFileW(tmp.c_str()); return false; }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
    {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

static void LoadGames()
{
    g_games.clear();
    std::string data;
    if (!ReadWholeFile(g_dataPath, data)) return;

    if (data.size() >= 3 && (unsigned char)data[0] == 0xEF &&
        (unsigned char)data[1] == 0xBB && (unsigned char)data[2] == 0xBF)
        data.erase(0, 3);

    size_t pos = 0;
    while (pos < data.size())
    {
        size_t eol = data.find('\n', pos);
        if (eol == std::string::npos) eol = data.size();
        std::string line = data.substr(pos, eol - pos);
        pos = eol + 1;

        if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
        if (line.empty() || line[0] == '#') continue;

        std::vector<std::string> f = Split(line, '\t');
        if (f.size() < 2) continue;
        f.resize(13);   // v1 files have 9 columns; the rest default

        Game g;
        g.name        = Utf8ToWide(Unescape(f[0]));
        g.exe         = Utf8ToWide(Unescape(f[1]));
        g.args        = Utf8ToWide(Unescape(f[2]));
        g.workDir     = Utf8ToWide(Unescape(f[3]));
        g.genre       = Utf8ToWide(Unescape(f[4]));
        g.developer   = Utf8ToWide(Unescape(f[5]));
        g.notes       = Utf8ToWide(Unescape(f[6]));
        g.playCount   = ParseLL(f[7]);
        g.lastPlayed  = ParseLL(f[8]);
        g.favorite    = ParseLL(f[9]) != 0;
        g.cover       = Utf8ToWide(Unescape(f[10]));
        g.playSeconds = ParseLL(f[11]);
        g.added       = ParseLL(f[12]);
        if (g.name.empty()) g.name = StemOf(g.exe);
        g.uid = g_nextUid++;
        g_games.push_back(g);
    }
}

static void ShowToast(const std::wstring& text, bool error = false);

static bool SaveGames()
{
    std::ostringstream out;
    out << "#GameLauncher v2 - name, exe, args, start in, genre, developer, notes, plays, last played,"
           " favorite, cover, play seconds, added\n";
    for (size_t i = 0; i < g_games.size(); ++i)
    {
        const Game& g = g_games[i];
        out << Escape(WideToUtf8(g.name))      << '\t'
            << Escape(WideToUtf8(g.exe))       << '\t'
            << Escape(WideToUtf8(g.args))      << '\t'
            << Escape(WideToUtf8(g.workDir))   << '\t'
            << Escape(WideToUtf8(g.genre))     << '\t'
            << Escape(WideToUtf8(g.developer)) << '\t'
            << Escape(WideToUtf8(g.notes))     << '\t'
            << g.playCount << '\t'
            << g.lastPlayed << '\t'
            << (g.favorite ? 1 : 0) << '\t'
            << Escape(WideToUtf8(g.cover))     << '\t'
            << g.playSeconds << '\t'
            << g.added << '\n';
    }
    if (!WriteWholeFile(g_dataPath, out.str()))
    {
        ShowToast(L"Mitto couldn't save your library. Check that the application folder is writable.", true);
        return false;
    }
    return true;
}

static int IniInt(const wchar_t* key, int def)
{
    return (int)GetPrivateProfileIntW(L"Launcher", key, def, g_iniPath.c_str());
}

static void IniPut(const wchar_t* key, int v)
{
    WritePrivateProfileStringW(L"Launcher", key, ToWStr(v).c_str(), g_iniPath.c_str());
}

static void DefaultSettings(Settings& s)
{
    s.accent = 0; s.customAccent = (int)0x585BD8; s.theme = 0; s.coverSize = 1; s.sortMode = SORT_NAME; s.filter = F_ALL;
    s.panelMode = PANEL_SELECTED; s.panelPrev = PANEL_SELECTED;
    s.showTitles = true; s.minimizeOnPlay = false; s.confirmRemove = true; s.showSearch = true;
    s.winX = s.winY = s.winW = s.winH = 0; s.winMax = false;
}

static int ClampI(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void LoadSettings()
{
    DefaultSettings(g_set);
    g_set.accent         = ClampI(IniInt(L"Accent", g_set.accent), 0, ACCENT_COUNT);
    g_set.customAccent   = ClampI(IniInt(L"CustomAccent", g_set.customAccent), 0, 0xFFFFFF);
    g_set.theme          = ClampI(IniInt(L"AppearanceMode", 0), 0, 1);
    g_set.coverSize      = ClampI(IniInt(L"CoverSize", g_set.coverSize), 0, 2);
    g_set.sortMode       = ClampI(IniInt(L"Sort", g_set.sortMode), 0, SORT_COUNT - 1);
    g_set.filter         = ClampI(IniInt(L"Filter", g_set.filter), 0, F_COUNT - 1);
    g_set.panelMode      = ClampI(IniInt(L"PanelMode", g_set.panelMode), 0, 2);
    g_set.panelPrev      = ClampI(IniInt(L"PanelPrev", g_set.panelPrev), 0, 1);
    g_set.showTitles     = IniInt(L"ShowTitles", 1) != 0;
    g_set.minimizeOnPlay = IniInt(L"MinimizeOnPlay", 0) != 0;
    g_set.confirmRemove  = IniInt(L"ConfirmRemove", 1) != 0;
    g_set.showSearch     = IniInt(L"ShowSearch", 1) != 0;
    g_set.winX = IniInt(L"WinX", 0);
    g_set.winY = IniInt(L"WinY", 0);
    g_set.winW = IniInt(L"WinW", 0);
    g_set.winH = IniInt(L"WinH", 0);
    g_set.winMax = IniInt(L"WinMax", 0) != 0;
}

static void SaveSettings()
{
    IniPut(L"Accent", g_set.accent);
    IniPut(L"CustomAccent", g_set.customAccent);
    IniPut(L"AppearanceMode", g_set.theme);
    IniPut(L"CoverSize", g_set.coverSize);
    IniPut(L"Sort", g_set.sortMode);
    IniPut(L"Filter", g_set.filter);
    IniPut(L"PanelMode", g_set.panelMode);
    IniPut(L"PanelPrev", g_set.panelPrev);
    IniPut(L"ShowTitles", g_set.showTitles);
    IniPut(L"MinimizeOnPlay", g_set.minimizeOnPlay);
    IniPut(L"ConfirmRemove", g_set.confirmRemove);
    IniPut(L"ShowSearch", g_set.showSearch);
    IniPut(L"WinX", g_set.winX);
    IniPut(L"WinY", g_set.winY);
    IniPut(L"WinW", g_set.winW);
    IniPut(L"WinH", g_set.winH);
    IniPut(L"WinMax", g_set.winMax);
}

// ===========================================================================
// Canvas: an off-screen 32-bit DIB we draw into with both GDI (text, icons)
// and our own anti-aliased shape routines. Coordinates are "logical"
// (window client coordinates), so a canvas can cover just the dirty part of
// a window, or exist purely off-screen (target == NULL).
// ===========================================================================

struct Bitmap32
{
    int w, h;
    std::vector<DWORD> px;   // 0x00RRGGBB
    Bitmap32() : w(0), h(0) {}
};

struct Canvas
{
    HDC     target, dc;
    HBITMAP bmp;
    HGDIOBJ old;
    DWORD*  px;
    int     w, h, ox, oy, dx, dy;
    RECT    clip;
    std::vector<RECT> clipStack;

    Canvas(HDC t, const RECT& logical, int dstX, int dstY)
        : target(t), dc(NULL), bmp(NULL), old(NULL), px(NULL),
          w(logical.right - logical.left), h(logical.bottom - logical.top),
          ox(logical.left), oy(logical.top), dx(dstX), dy(dstY)
    {
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        SetRect(&clip, ox, oy, ox + w, oy + h);
        BITMAPINFO bi;
        ZeroMemory(&bi, sizeof(bi));
        bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth       = w;
        bi.bmiHeader.biHeight      = -h;
        bi.bmiHeader.biPlanes      = 1;
        bi.bmiHeader.biBitCount    = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = NULL;
        bmp = CreateDIBSection(t, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        px = (DWORD*)bits;
        dc = CreateCompatibleDC(t);
        old = SelectObject(dc, bmp);
        SetWindowOrgEx(dc, ox, oy, NULL);
        SetBkMode(dc, TRANSPARENT);
    }
    ~Canvas()
    {
        GdiFlush();
        if (target)
        {
            SetWindowOrgEx(dc, 0, 0, NULL);
            BitBlt(target, dx, dy, w, h, dc, 0, 0, SRCCOPY);
        }
        SelectObject(dc, old);
        DeleteObject(bmp);
        DeleteDC(dc);
    }
    void PushClip(const RECT& r)
    {
        clipStack.push_back(clip);
        RECT n;
        if (!IntersectRect(&n, &clip, &r)) SetRectEmpty(&n);
        clip = n;
        SaveDC(dc);
        IntersectClipRect(dc, r.left, r.top, r.right, r.bottom);
    }
    void PopClip()
    {
        if (clipStack.empty()) return;
        clip = clipStack.back();
        clipStack.pop_back();
        RestoreDC(dc, -1);
    }
};

typedef BOOL (WINAPI *AlphaBlendProc)(HDC, int, int, int, int, HDC, int, int, int, int, BLENDFUNCTION);

// Use the Windows GDI alpha compositor for panel fades instead of doing
// hundreds of thousands of per-pixel channel operations on the UI thread.
static bool BlendCanvases(Canvas& dst, int dx, int dy, int w, int h,
                          Canvas& src, int sx, int sy, BYTE alpha)
{
    if (w <= 0 || h <= 0) return true;
    if (alpha == 255)
        return BitBlt(dst.dc, dx, dy, w, h, src.dc, sx, sy, SRCCOPY) != FALSE;
    static AlphaBlendProc blend = NULL;
    static bool looked = false;
    if (!looked)
    {
        looked = true;
        HMODULE module = LoadLibraryW(L"msimg32.dll");
        if (module)
            blend = reinterpret_cast<AlphaBlendProc>(
                reinterpret_cast<void*>(GetProcAddress(module, "AlphaBlend")));
    }
    if (!blend) return false;
    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = alpha;
    bf.AlphaFormat = 0;
    return blend(dst.dc, dx, dy, w, h, src.dc, sx, sy, w, h, bf) != FALSE;
}

static COLORREF Mix(COLORREF a, COLORREF b, double t)   // t = 0 -> a, 1 -> b
{
    return RGB((int)(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t + 0.5),
               (int)(GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t + 0.5),
               (int)(GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t + 0.5));
}

static inline DWORD ToDw(COLORREF c) { return (DWORD)((GetRValue(c) << 16) | (GetGValue(c) << 8) | GetBValue(c)); }
static inline COLORREF FromDw(DWORD d) { return RGB((d >> 16) & 255, (d >> 8) & 255, d & 255); }

static COLORREF HueColor(double hue)
{
    while (hue < 0.0) hue += 360.0;
    while (hue >= 360.0) hue -= 360.0;
    const double sat = 0.78, val = 0.84;
    double chroma = val * sat, h = hue / 60.0;
    double x = chroma * (1.0 - fabs(fmod(h, 2.0) - 1.0));
    double rr = 0, gg = 0, bb = 0;
    if (h < 1) { rr = chroma; gg = x; }
    else if (h < 2) { rr = x; gg = chroma; }
    else if (h < 3) { gg = chroma; bb = x; }
    else if (h < 4) { gg = x; bb = chroma; }
    else if (h < 5) { rr = x; bb = chroma; }
    else { rr = chroma; bb = x; }
    double m = val - chroma;
    return RGB((int)((rr + m) * 255.0 + 0.5), (int)((gg + m) * 255.0 + 0.5), (int)((bb + m) * 255.0 + 0.5));
}
static double HueFromColor(COLORREF color)
{
    double r = GetRValue(color) / 255.0;
    double g = GetGValue(color) / 255.0;
    double b = GetBValue(color) / 255.0;
    double hi = std::max(r, std::max(g, b));
    double lo = std::min(r, std::min(g, b));
    double d = hi - lo;
    if (d < 0.000001) return 0.0;
    double h;
    if (hi == r) h = 60.0 * fmod((g - b) / d, 6.0);
    else if (hi == g) h = 60.0 * ((b - r) / d + 2.0);
    else h = 60.0 * ((r - g) / d + 4.0);
    if (h < 0.0) h += 360.0;
    return h;
}
static inline float Clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

// Blend colour c over *p with strength a (0..256). Red+blue and green are blended
// as two packed lanes (each channel * 256 fits its 16-bit lane), with rounding so
// that repeated translucent layers don't drift darker (the old arithmetic shift
// always rounded towards -infinity).
static inline void BlendDw(DWORD* p, DWORD c, int a)   // a: 0..256
{
    if (a >= 256) { *p = c; return; }
    if (a <= 0) return;
    DWORD d = *p, ia = 256u - (DWORD)a, ua = (DWORD)a;
    DWORD rb = ((d & 0x00FF00FFu) * ia + (c & 0x00FF00FFu) * ua + 0x00800080u) >> 8;
    DWORD g  = ((d & 0x0000FF00u) * ia + (c & 0x0000FF00u) * ua + 0x00008000u) >> 8;
    *p = (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
}

static inline int Strength(float coverage, int opacity)
{
    return (int)(Clamp01(coverage) * opacity * 256.0f / 255.0f + 0.5f);
}

static bool ClipBox(const Canvas& cv, int& x0, int& y0, int& x1, int& y1)
{
    if (x0 < cv.clip.left) x0 = cv.clip.left;
    if (y0 < cv.clip.top) y0 = cv.clip.top;
    if (x1 > cv.clip.right) x1 = cv.clip.right;
    if (y1 > cv.clip.bottom) y1 = cv.clip.bottom;
    return cv.px && x0 < x1 && y0 < y1;
}

static inline DWORD* PixelAt(const Canvas& cv, int x, int y)
{
    return cv.px + (size_t)(y - cv.oy) * cv.w + (x - cv.ox);
}

static inline float SdRoundRect(float px, float py, const RECT& r, float rad)
{
    float cx = (r.left + r.right) * 0.5f, cy = (r.top + r.bottom) * 0.5f;
    float hw = (r.right - r.left) * 0.5f, hh = (r.bottom - r.top) * 0.5f;
    float qx = std::fabs(px - cx) - (hw - rad), qy = std::fabs(py - cy) - (hh - rad);
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - rad;
}

static float ClampRadius(const RECT& r, float rad)
{
    float m = std::min(r.right - r.left, r.bottom - r.top) * 0.5f;
    return rad > m ? m : (rad < 0 ? 0 : rad);
}

static void FillSolid(Canvas& cv, const RECT& r, COLORREF c)
{
    SetDCBrushColor(cv.dc, c);
    FillRect(cv.dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}

static void HLine(Canvas& cv, int x0, int x1, int y, COLORREF c)
{
    RECT r = { x0, y, x1, y + 1 };
    FillSolid(cv, r, c);
}

static void VLine(Canvas& cv, int x, int y0, int y1, COLORREF c)
{
    RECT r = { x, y0, x + 1, y1 };
    FillSolid(cv, r, c);
}

// Translucent rectangle (e.g. dimming behind a modal sheet).
static void Shade(Canvas& cv, const RECT& r, COLORREF c, int opacity)
{
    int x0 = r.left, y0 = r.top, x1 = r.right, y1 = r.bottom;
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    DWORD dc = ToDw(c);
    int a = Strength(1.0f, opacity);
    if (a <= 0) return;
    if (a >= 256)
    {
        for (int y = y0; y < y1; ++y)
        {
            DWORD* p = PixelAt(cv, x0, y);
            std::fill(p, p + (x1 - x0), dc);
        }
        return;
    }
    // Constant colour and strength: hoist everything out of the pixel loop. This runs
    // over the whole window while a sheet is open, so it is worth keeping tight.
    const DWORD ia = 256u - (DWORD)a, ua = (DWORD)a;
    const DWORD crb = (dc & 0x00FF00FFu) * ua + 0x00800080u;
    const DWORD cg  = (dc & 0x0000FF00u) * ua + 0x00008000u;
    for (int y = y0; y < y1; ++y)
    {
        DWORD* p = PixelAt(cv, x0, y);
        for (int x = x0; x < x1; ++x, ++p)
        {
            DWORD d = *p;
            DWORD rb = ((d & 0x00FF00FFu) * ia + crb) >> 8;
            DWORD g  = ((d & 0x0000FF00u) * ia + cg) >> 8;
            *p = (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
        }
    }
}

// Filled rounded rectangle. gradient: 0 = solid c1, 1 = left->right, 2 = top->bottom.
static void FillRoundRect(Canvas& cv, const RECT& r, float rad, COLORREF c1, int opacity = 255,
                          COLORREF c2 = 0, int gradient = 0)
{
    int x0 = r.left, y0 = r.top, x1 = r.right, y1 = r.bottom;
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    rad = ClampRadius(r, rad);
    int full = Strength(1.0f, opacity);
    float spanX = (float)std::max(1L, r.right - r.left - 1), spanY = (float)std::max(1L, r.bottom - r.top - 1);
    std::vector<DWORD> cols;
    if (gradient == 1)
    {
        cols.resize(x1 - x0);
        for (int x = x0; x < x1; ++x) cols[x - x0] = ToDw(Mix(c1, c2, (x - r.left) / spanX));
    }
    DWORD solid = ToDw(c1);
    for (int y = y0; y < y1; ++y)
    {
        DWORD rowColor = gradient == 2 ? ToDw(Mix(c1, c2, (y - r.top) / spanY)) : solid;
        float py = y + 0.5f;
        bool mid = py >= r.top + rad && py <= r.bottom - rad;
        DWORD* row = PixelAt(cv, x0, y);
        if (mid && full >= 256 && gradient != 1)
        {
            // Rows between the rounded corners are a plain opaque span.
            std::fill(row, row + (x1 - x0), rowColor);
            continue;
        }
        for (int x = x0; x < x1; ++x, ++row)
        {
            DWORD c = gradient == 1 ? cols[x - x0] : rowColor;
            float px = x + 0.5f;
            if (mid || (px >= r.left + rad && px <= r.right - rad)) { BlendDw(row, c, full); continue; }
            float d = SdRoundRect(px, py, r, rad);
            if (d >= 0.5f) continue;
            BlendDw(row, c, Strength(0.5f - d, opacity));
        }
    }
}

// Premium accent surface: a soft highlight at the top fading into a richer shade below.
static void AccentFill(Canvas& cv, const RECT& r, float rad, bool hover = false, bool pressed = false)
{
    // A richer, restrained gradient: brighter at the top, deeper toward the base.
    double highlight = pressed ? 0.24 : (hover ? 0.40 : 0.33);
    double shade = pressed ? 0.28 : (hover ? 0.15 : 0.21);
    COLORREF top = Mix(A, C_WHITE, highlight);
    COLORREF bottom = Mix(A, C_BLACK, shade);
    FillRoundRect(cv, r, rad, top, 255, bottom, 2);
}

// Vertical opacity ramp inside a rounded rectangle (cover overlays).
static void FadeRoundRect(Canvas& cv, const RECT& r, float rad, COLORREF c, int opTop, int opBottom)
{
    int x0 = r.left, y0 = r.top, x1 = r.right, y1 = r.bottom;
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    rad = ClampRadius(r, rad);
    DWORD dc = ToDw(c);
    float span = (float)std::max(1L, r.bottom - r.top - 1);
    for (int y = y0; y < y1; ++y)
    {
        float t = (y - r.top) / span;
        int op = (int)(opTop + (opBottom - opTop) * t);
        float py = y + 0.5f;
        bool mid = py >= r.top + rad && py <= r.bottom - rad;
        DWORD* row = PixelAt(cv, x0, y);
        for (int x = x0; x < x1; ++x, ++row)
        {
            float px = x + 0.5f;
            float cov = 1.0f;
            if (!mid && !(px >= r.left + rad && px <= r.right - rad))
                cov = Clamp01(0.5f - SdRoundRect(px, py, r, rad));
            BlendDw(row, dc, Strength(cov, op));
        }
    }
}

static void StrokeRoundRect(Canvas& cv, const RECT& r, float rad, float width, COLORREF c,
                            int opacity = 255, int dash = 0)
{
    int x0 = r.left, y0 = r.top, x1 = r.right, y1 = r.bottom;
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    rad = ClampRadius(r, rad);
    DWORD dc = ToDw(c);
    int band = (int)std::ceil(width) + 1;
    for (int y = y0; y < y1; ++y)
    {
        float py = y + 0.5f;
        bool mid = py >= r.top + rad && py <= r.bottom - rad;
        // Only rows at least a full stroke width away from the top/bottom edge can
        // skip their interior. (Using `mid` alone dropped part of the horizontal
        // edges whenever the corner radius was smaller than the stroke width.)
        // (The anti-aliased inner edge reaches width + 0.5 px in, so keep a 1px margin.)
        bool deep = py >= r.top + rad + width + 1.0f && py <= r.bottom - rad - width - 1.0f;
        for (int x = x0; x < x1; ++x)
        {
            if (deep && x >= r.left + band && x < r.right - band) { x = r.right - band - 1; continue; }
            float px = x + 0.5f;
            if (dash > 0)
            {
                bool horz = !mid && px >= r.left + rad && px <= r.right - rad;
                if (mid && ((int)(py - r.top) / dash) % 2 == 1) continue;
                if (horz && ((int)(px - r.left) / dash) % 2 == 1) continue;
            }
            float d = SdRoundRect(px, py, r, rad);
            float cov = Clamp01(0.5f - d) - Clamp01(0.5f - (d + width));
            if (cov <= 0) continue;
            BlendDw(PixelAt(cv, x, y), dc, Strength(cov, opacity));
        }
    }
}



// A shadow costs a signed-distance evaluation (with a sqrt) for every pixel of its
// blurred footprint. Every card in the grid casts the same shape, so the falloff is
// computed once per (size, radius, blur, offset) and kept as an 8-bit mask; drawing a
// shadow is then a table-driven blend of just its visible ring. The pixels hidden
// under the casting shape are stored as a per-row hole and never touched.
struct ShadowKey
{
    int w, h, rad, blur, off;   // rad and blur in 1/16 px
    bool operator<(const ShadowKey& o) const
    {
        if (w != o.w) return w < o.w;
        if (h != o.h) return h < o.h;
        if (rad != o.rad) return rad < o.rad;
        if (blur != o.blur) return blur < o.blur;
        return off < o.off;
    }
};

struct ShadowMask
{
    int w, h, b;                        // mask size and blur margin, in pixels
    std::vector<unsigned char> a;       // falloff (squared) 0..255
    std::vector<int> hole0, hole1;      // per row: [hole0, hole1) is hidden by the shape
};

static std::map<ShadowKey, ShadowMask> g_shadowMasks;

static const ShadowMask& GetShadowMask(int w, int h, float rad, float blur, int offsetY)
{
    ShadowKey key;
    key.w = w; key.h = h; key.off = offsetY;
    key.rad = (int)(rad * 16.0f + 0.5f);
    key.blur = (int)(blur * 16.0f + 0.5f);
    std::map<ShadowKey, ShadowMask>::iterator it = g_shadowMasks.find(key);
    if (it != g_shadowMasks.end()) return it->second;
    if (g_shadowMasks.size() >= 24) g_shadowMasks.clear();   // sheets resize with the window

    ShadowMask m;
    const int b = (int)std::ceil(blur);
    m.b = b;
    m.w = w + 2 * b;
    m.h = h + 2 * b;
    m.a.assign((size_t)m.w * m.h, 0);
    m.hole0.assign(m.h, m.w);
    m.hole1.assign(m.h, m.w);
    RECT s = { b, b, b + w, b + h };    // the shadow's own shape, in mask coordinates
    RECT shape = s;                     // the object casting it (offset back up)
    OffsetRect(&shape, 0, -offsetY);
    const float srad = ClampRadius(s, rad);
    for (int y = 0; y < m.h; ++y)
    {
        unsigned char* row = &m.a[(size_t)y * m.w];
        for (int x = 0; x < m.w; ++x)
        {
            if (x > shape.left && x < shape.right - 1 && y > shape.top && y < shape.bottom - 1 &&
                SdRoundRect(x + 0.5f, y + 0.5f, shape, srad) < -1.0f)
            {
                if (m.hole0[y] == m.w) m.hole0[y] = x;
                m.hole1[y] = x + 1;
                continue;
            }
            float d = SdRoundRect(x + 0.5f, y + 0.5f, s, srad);
            float t = d <= 0 ? 1.0f : 1.0f - Clamp01(d / blur);
            if (t <= 0) continue;
            row[x] = (unsigned char)(t * t * 255.0f + 0.5f);
        }
    }
    return g_shadowMasks.insert(std::make_pair(key, m)).first->second;
}

static void DropShadow(Canvas& cv, const RECT& r, float rad, float blur, int offsetY, int opacity)
{
    if (blur < 1.0f) blur = 1.0f;
    RECT s = r;
    OffsetRect(&s, 0, offsetY);
    int sw = s.right - s.left, sh = s.bottom - s.top;
    if (sw <= 0 || sh <= 0) return;
    int b = (int)std::ceil(blur);
    int x0 = s.left - b, y0 = s.top - b, x1 = s.right + b, y1 = s.bottom + b;
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    const ShadowMask& m = GetShadowMask(sw, sh, rad, blur, offsetY);
    int lut[256];
    for (int i = 0; i < 256; ++i) lut[i] = Strength(i / 255.0f, opacity);
    const int mx0 = x0 - (s.left - b), mx1 = x1 - (s.left - b);
    for (int y = y0; y < y1; ++y)
    {
        const int my = y - (s.top - b);
        const unsigned char* row = &m.a[(size_t)my * m.w];
        DWORD* dst = PixelAt(cv, x0, y);
        const int aEnd = std::min(mx1, m.hole0[my]);
        for (int mx = mx0; mx < aEnd; ++mx)
            if (row[mx]) BlendDw(dst + (mx - mx0), 0, lut[row[mx]]);
        for (int mx = std::max(mx0, m.hole1[my]); mx < mx1; ++mx)
            if (row[mx]) BlendDw(dst + (mx - mx0), 0, lut[row[mx]]);
    }
}

static void FillCircle(Canvas& cv, float cx, float cy, float radius, COLORREF c, int opacity = 255,
                       const RECT* clip = NULL, float clipRad = 0)
{
    int x0 = (int)std::floor(cx - radius - 1), y0 = (int)std::floor(cy - radius - 1);
    int x1 = (int)std::ceil(cx + radius + 1), y1 = (int)std::ceil(cy + radius + 1);
    if (clip)
    {
        x0 = std::max(x0, (int)clip->left); y0 = std::max(y0, (int)clip->top);
        x1 = std::min(x1, (int)clip->right); y1 = std::min(y1, (int)clip->bottom);
        clipRad = ClampRadius(*clip, clipRad);
    }
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    DWORD dc = ToDw(c);
    if (clip)
    {
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
            {
                float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                float cov = Clamp01(radius - std::sqrt(dx * dx + dy * dy) + 0.5f);
                cov = std::min(cov, Clamp01(0.5f - SdRoundRect(x + 0.5f, y + 0.5f, *clip, clipRad)));
                if (cov > 0) BlendDw(PixelAt(cv, x, y), dc, Strength(cov, opacity));
            }
        return;
    }

    // Unclipped: only a thin ring of pixels is partially covered. Rows are split into
    // [outside | anti-aliased edge | solid core | anti-aliased edge | outside], so the
    // sqrt-per-pixel coverage maths only runs on the edge, and the core is a plain span.
    // The 1e-3 margins keep this exactly equivalent to evaluating every pixel.
    const float ro = radius + 0.5f + 1e-3f, ri = radius - 0.5f - 1e-3f;
    const float ro2 = ro * ro, ri2 = ri > 0 ? ri * ri : -1.0f;
    const int solid = Strength(1.0f, opacity);
    for (int y = y0; y < y1; ++y)
    {
        float dy = y + 0.5f - cy, dy2 = dy * dy;
        if (dy2 >= ro2) continue;
        float oh = std::sqrt(ro2 - dy2);
        int xa = std::max(x0, (int)std::ceil(cx - oh - 0.5f) - 1);
        int xb = std::min(x1, (int)std::floor(cx + oh - 0.5f) + 2);
        int sa = xb, sb = xb;                       // solid core [sa, sb), empty by default
        if (ri2 > dy2)
        {
            float ih = std::sqrt(ri2 - dy2);
            sa = std::min(xb, std::max(xa, (int)std::ceil(cx - ih - 0.5f) + 1));
            sb = std::min(xb, std::max(sa, (int)std::floor(cx + ih - 0.5f)));
        }
        DWORD* row = PixelAt(cv, 0, y);   // row[x] is the pixel at logical x
        for (int x = xa; x < sa; ++x)
        {
            float dx = x + 0.5f - cx;
            float cov = Clamp01(radius - std::sqrt(dx * dx + dy2) + 0.5f);
            if (cov > 0) BlendDw(row + x, dc, Strength(cov, opacity));
        }
        if (sb > sa)
        {
            if (solid >= 256) std::fill(row + sa, row + sb, dc);
            else if (solid > 0) for (int x = sa; x < sb; ++x) BlendDw(row + x, dc, solid);
        }
        for (int x = std::max(sb, sa); x < xb; ++x)
        {
            float dx = x + 0.5f - cx;
            float cov = Clamp01(radius - std::sqrt(dx * dx + dy2) + 0.5f);
            if (cov > 0) BlendDw(row + x, dc, Strength(cov, opacity));
        }
    }
}

static void Ring(Canvas& cv, float cx, float cy, float radius, float width, COLORREF c, int opacity = 255)
{
    int x0 = (int)std::floor(cx - radius - width), y0 = (int)std::floor(cy - radius - width);
    int x1 = (int)std::ceil(cx + radius + width), y1 = (int)std::ceil(cy + radius + width);
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    DWORD dc = ToDw(c);
    // Coverage is non-zero only for radius - w/2 - 0.5 < dist < radius + w/2 + 0.5. Rows
    // skip everything outside the outer circle and the hole inside the inner one (for a
    // large ring that is most of the bounding box) without touching sqrt.
    const float ro = radius + width * 0.5f + 0.5f + 1e-3f;
    const float ri = radius - width * 0.5f - 0.5f - 1e-3f;
    const float ro2 = ro * ro, ri2 = ri > 0 ? ri * ri : -1.0f;
    for (int y = y0; y < y1; ++y)
    {
        float dy = y + 0.5f - cy, dy2 = dy * dy;
        if (dy2 >= ro2) continue;
        float oh = std::sqrt(ro2 - dy2);
        int xa = std::max(x0, (int)std::ceil(cx - oh - 0.5f) - 1);
        int xb = std::min(x1, (int)std::floor(cx + oh - 0.5f) + 2);
        int ha = xb, hb = xb;                       // hole [ha, hb) is known to be empty
        if (ri2 > dy2)
        {
            float ih = std::sqrt(ri2 - dy2);
            ha = std::min(xb, std::max(xa, (int)std::ceil(cx - ih - 0.5f) + 1));
            hb = std::min(xb, std::max(ha, (int)std::floor(cx + ih - 0.5f)));
        }
        for (int x = xa; x < xb; ++x)
        {
            if (x == ha && hb > ha) { x = hb - 1; continue; }
            float dx = x + 0.5f - cx;
            float d = std::fabs(std::sqrt(dx * dx + dy2) - radius) - width * 0.5f;
            float cov = Clamp01(0.5f - d);
            if (cov > 0) BlendDw(PixelAt(cv, x, y), dc, Strength(cov, opacity));
        }
    }
}

static void Line(Canvas& cv, float ax, float ay, float bx, float by, float width, COLORREF c, int opacity = 255)
{
    float hw = width * 0.5f;
    int x0 = (int)std::floor(std::min(ax, bx) - hw - 1), y0 = (int)std::floor(std::min(ay, by) - hw - 1);
    int x1 = (int)std::ceil(std::max(ax, bx) + hw + 1), y1 = (int)std::ceil(std::max(ay, by) + hw + 1);
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    DWORD dc = ToDw(c);
    float vx = bx - ax, vy = by - ay, len2 = vx * vx + vy * vy;
    // A diagonal line's bounding box is mostly empty: compare squared distances first and
    // only take the square root for the thin anti-aliased fringe.
    const float out = hw + 0.5f + 1e-3f, in = hw - 0.5f - 1e-3f;
    const float out2 = out * out, in2 = in > 0 ? in * in : -1.0f;
    const int solid = Strength(1.0f, opacity);
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
        {
            float px = x + 0.5f - ax, py = y + 0.5f - ay;
            float t = len2 > 0 ? Clamp01((px * vx + py * vy) / len2) : 0;
            float dx = px - vx * t, dy = py - vy * t;
            float d2 = dx * dx + dy * dy;
            if (d2 >= out2) continue;
            if (d2 <= in2) { BlendDw(PixelAt(cv, x, y), dc, solid); continue; }
            float cov = Clamp01(hw - std::sqrt(d2) + 0.5f);
            if (cov > 0) BlendDw(PixelAt(cv, x, y), dc, Strength(cov, opacity));
        }
}

// Any polygon, 4x4 supersampled (used for icons: stars, gear, folder...).
static void FillPolygon(Canvas& cv, const float* xy, int n, COLORREF c, int opacity = 255)
{
    if (n < 3) return;
    float minx = xy[0], maxx = xy[0], miny = xy[1], maxy = xy[1];
    for (int i = 1; i < n; ++i)
    {
        minx = std::min(minx, xy[2 * i]); maxx = std::max(maxx, xy[2 * i]);
        miny = std::min(miny, xy[2 * i + 1]); maxy = std::max(maxy, xy[2 * i + 1]);
    }
    int x0 = (int)std::floor(minx), y0 = (int)std::floor(miny), x1 = (int)std::ceil(maxx) + 1, y1 = (int)std::ceil(maxy) + 1;
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    DWORD dc = ToDw(c);
    const int SS = 4;
    // Same 4x4 sample grid and even-odd rule as a per-sample point-in-polygon test,
    // but each sub-scanline intersects the edges once and then fills whole spans,
    // instead of re-testing every edge for every sample.
    const int W = x1 - x0;
    const int base = SS * x0;               // global index of this row's first sample column
    std::vector<int> cnt((size_t)W);
    float xs[128];
    for (int y = y0; y < y1; ++y)
    {
        std::fill(cnt.begin(), cnt.end(), 0);
        bool any = false;
        for (int sy = 0; sy < SS; ++sy)
        {
            float py = y + (sy + 0.5f) / SS;
            int m = 0;
            for (int i = 0, j = n - 1; i < n; j = i++)
            {
                float xi = xy[2 * i], yi = xy[2 * i + 1], xj = xy[2 * j], yj = xy[2 * j + 1];
                if (((yi > py) != (yj > py)) && m < 128)
                    xs[m++] = (xj - xi) * (py - yi) / (yj - yi) + xi;
            }
            for (int a = 1; a < m; ++a)     // tiny insertion sort
            {
                float v = xs[a];
                int k = a - 1;
                while (k >= 0 && xs[k] > v) { xs[k + 1] = xs[k]; --k; }
                xs[k + 1] = v;
            }
            for (int k = 0; k + 1 < m; k += 2)
            {
                // samples u with xs[k] <= (u + 0.5) / SS < xs[k + 1]
                int ua = (int)std::ceil(xs[k] * SS - 0.5f) - base;
                int ub = (int)std::ceil(xs[k + 1] * SS - 0.5f) - base;
                if (ua < 0) ua = 0;
                if (ub > SS * W) ub = SS * W;
                if (ua >= ub) continue;
                any = true;
                int pa = ua / SS, pb = (ub - 1) / SS;
                if (pa == pb) cnt[pa] += ub - ua;
                else
                {
                    cnt[pa] += SS - (ua % SS);
                    for (int p = pa + 1; p < pb; ++p) cnt[p] += SS;
                    cnt[pb] += (ub - 1) % SS + 1;
                }
            }
        }
        if (!any) continue;
        DWORD* row = PixelAt(cv, x0, y);
        for (int x = 0; x < W; ++x)
            if (cnt[x]) BlendDw(row + x, dc, Strength(cnt[x] / (float)(SS * SS), opacity));
    }
}

// Draws a bitmap with rounded corners. dim: 0..255 darkening, gray: 0..1 desaturation.
static void DrawBitmap(Canvas& cv, const Bitmap32& b, int x, int y, float rad, int dim = 0, float gray = 0)
{
    if (b.w <= 0 || b.h <= 0) return;
    RECT r = { x, y, x + b.w, y + b.h };
    int x0 = r.left, y0 = r.top, x1 = r.right, y1 = r.bottom;
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    rad = ClampRadius(r, rad);
    bool plain = dim == 0 && gray <= 0;
    // Darkening is the same 256-entry function for every pixel; look it up instead of
    // two integer divisions per channel per pixel.
    unsigned char dimLut[256];
    if (dim > 0)
        for (int v = 0; v < 256; ++v) dimLut[v] = (unsigned char)(v * (255 - dim) / 255);
    for (int yy = y0; yy < y1; ++yy)
    {
        const DWORD* src = &b.px[(size_t)(yy - y) * b.w + (x0 - x)];
        DWORD* dst = PixelAt(cv, x0, yy);
        float py = yy + 0.5f;
        bool mid = py >= r.top + rad && py <= r.bottom - rad;
        if (mid && plain) { memcpy(dst, src, (x1 - x0) * sizeof(DWORD)); continue; }
        for (int xx = x0; xx < x1; ++xx, ++src, ++dst)
        {
            DWORD s = *src;
            if (!plain)
            {
                int rr = (s >> 16) & 255, gg = (s >> 8) & 255, bb = s & 255;
                if (gray > 0)
                {
                    int l = (rr * 30 + gg * 59 + bb * 11) / 100;
                    rr = (int)(rr + (l - rr) * gray); gg = (int)(gg + (l - gg) * gray); bb = (int)(bb + (l - bb) * gray);
                }
                if (dim > 0) { rr = dimLut[ClampI(rr, 0, 255)]; gg = dimLut[ClampI(gg, 0, 255)]; bb = dimLut[ClampI(bb, 0, 255)]; }
                s = (DWORD)((rr << 16) | (gg << 8) | bb);
            }
            float px = xx + 0.5f;
            if (mid || (px >= r.left + rad && px <= r.right - rad)) { *dst = s; continue; }
            float d = SdRoundRect(px, py, r, rad);
            if (d >= 0.5f) continue;
            BlendDw(dst, s, Strength(0.5f - d, 255));
        }
    }
}

// Renders local pixels [lx0,lx1) x [ly0,ly1) of a rw x rh backdrop into dst (dst[0] is the
// pixel at (lx0, ly0); `stride` is in DWORDs). Pure function of its arguments.
static void RenderBackdropRows(const Bitmap32& tiny, int rw, int rh, COLORREF fadeTo,
                               int lx0, int lx1, int ly0, int ly1, DWORD* dst, size_t stride)
{
    float rwf = (float)rw, rhf = (float)rh;
    float s = std::max(rwf / tiny.w, rhf / tiny.h);
    float offX = (rwf - tiny.w * s) * 0.5f, offY = (rhf - tiny.h * s) * 0.5f;
    int fr = GetRValue(fadeTo), fg = GetGValue(fadeTo), fb = GetBValue(fadeTo);
    // The horizontal sample positions and weights depend only on the column.
    const int W = lx1 - lx0;
    std::vector<int> colA((size_t)W), colB((size_t)W);
    std::vector<float> colF((size_t)W);
    for (int i = 0; i < W; ++i)
    {
        float u = ((lx0 + i) - offX) / s - 0.5f;
        int ux = (int)std::floor(u);
        colF[i] = u - ux;
        colA[i] = ClampI(ux, 0, tiny.w - 1);
        colB[i] = ClampI(ux + 1, 0, tiny.w - 1);
    }
    for (int ly = ly0; ly < ly1; ++ly, dst += stride)
    {
        float t = ly / rhf;
        float fade = 0.55f + 0.45f * Clamp01((t - 0.15f) / 0.85f);
        fade = fade * fade * (3 - 2 * fade);
        float v = (ly - offY) / s - 0.5f;
        int vy = (int)std::floor(v);
        float fy = v - vy;
        int ya = ClampI(vy, 0, tiny.h - 1), yb = ClampI(vy + 1, 0, tiny.h - 1);
        for (int i = 0; i < W; ++i)
        {
            float fx = colF[i];
            int xa = colA[i], xb = colB[i];
            DWORD p00 = tiny.px[ya * tiny.w + xa], p10 = tiny.px[ya * tiny.w + xb];
            DWORD p01 = tiny.px[yb * tiny.w + xa], p11 = tiny.px[yb * tiny.w + xb];
            float ch[3];
            for (int k = 0; k < 3; ++k)
            {
                int sh = 16 - 8 * k;
                float a = ((p00 >> sh) & 255) * (1 - fx) + ((p10 >> sh) & 255) * fx;
                float b = ((p01 >> sh) & 255) * (1 - fx) + ((p11 >> sh) & 255) * fx;
                ch[k] = a * (1 - fy) + b * fy;
            }
            int rr = (int)(ch[0] + (fr - ch[0]) * fade), gg = (int)(ch[1] + (fg - ch[1]) * fade),
                bb = (int)(ch[2] + (fb - ch[2]) * fade);
            dst[i] = (DWORD)((rr << 16) | (gg << 8) | bb);
        }
    }
}

// The details panel redraws this on every scroll tick and hover, yet it only changes when
// the cover, the panel size or the theme does. The last rendered backdrop is kept (keyed
// on a hash of the 10x15 source) and later paints are a row copy.
struct BackdropCache
{
    bool valid;
    unsigned hash;
    int w, h;
    COLORREF fade;
    std::vector<DWORD> px;
    BackdropCache() : valid(false), hash(0), w(0), h(0), fade(0) {}
};
static BackdropCache g_backdropCache;

static unsigned HashBitmap(const Bitmap32& b)
{
    unsigned hsh = 2166136261u ^ (unsigned)b.w;
    hsh = (hsh * 16777619u) ^ (unsigned)b.h;
    for (size_t i = 0; i < b.px.size(); ++i) hsh = (hsh * 16777619u) ^ b.px[i];
    return hsh;
}

// Blurry, darkened backdrop from a tiny bitmap, fading into `fadeTo` at the bottom.
static void DrawBackdrop(Canvas& cv, const Bitmap32& tiny, const RECT& r, COLORREF fadeTo)
{
    if (tiny.w < 2 || tiny.h < 2) return;
    int x0 = r.left, y0 = r.top, x1 = r.right, y1 = r.bottom;
    if (!ClipBox(cv, x0, y0, x1, y1)) return;
    GdiFlush();
    const int rw = r.right - r.left, rh = r.bottom - r.top;
    const int lx0 = x0 - r.left, lx1 = x1 - r.left, ly0 = y0 - r.top, ly1 = y1 - r.top;
    if ((long long)rw * rh > 1500000LL)       // unusually large: don't cache, just render what's visible
    {
        RenderBackdropRows(tiny, rw, rh, fadeTo, lx0, lx1, ly0, ly1, PixelAt(cv, x0, y0), (size_t)cv.w);
        return;
    }
    BackdropCache& c = g_backdropCache;
    unsigned hsh = HashBitmap(tiny);
    if (!c.valid || c.hash != hsh || c.w != rw || c.h != rh || c.fade != fadeTo)
    {
        c.px.resize((size_t)rw * rh);
        RenderBackdropRows(tiny, rw, rh, fadeTo, 0, rw, 0, rh, &c.px[0], (size_t)rw);
        c.valid = true; c.hash = hsh; c.w = rw; c.h = rh; c.fade = fadeTo;
    }
    for (int y = y0; y < y1; ++y)
        memcpy(PixelAt(cv, x0, y), &c.px[(size_t)(y - r.top) * rw + lx0], (size_t)(x1 - x0) * sizeof(DWORD));
}

static void Text(Canvas& cv, const std::wstring& t, RECT r, HFONT f, COLORREF c, UINT fmt)
{
    // DrawText clips to its rectangle (nothing here uses DT_NOCLIP), so a rectangle that
    // misses the clip can't change a single pixel. A hover repaint is a tiny dirty rect
    // but walks ~100 Text calls; this skips the font selection and layout for all of the
    // ones that are not under it.
    RECT hit;
    if (t.empty() || !IntersectRect(&hit, &r, &cv.clip)) return;
    SelectObject(cv.dc, f);
    SetTextColor(cv.dc, c);
    DrawTextW(cv.dc, t.c_str(), (int)t.size(), &r, fmt | DT_NOPREFIX);
}

static int TextWidth(HDC dc, HFONT f, const std::wstring& t)
{
    HGDIOBJ old = SelectObject(dc, f);
    SIZE sz = { 0, 0 };
    GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &sz);
    SelectObject(dc, old);
    return sz.cx;
}

static int TextHeight(HDC dc, HFONT f, const std::wstring& t, int width, UINT fmt)
{
    RECT r = { 0, 0, width, 0 };
    HGDIOBJ old = SelectObject(dc, f);
    DrawTextW(dc, t.c_str(), (int)t.size(), &r, fmt | DT_CALCRECT | DT_NOPREFIX);
    SelectObject(dc, old);
    return r.bottom - r.top;
}

// ===========================================================================
// Glyphs (all vector, all anti-aliased)
// ===========================================================================

static void GlyphPlay(Canvas& cv, float x, float cy, float h, COLORREF c)
{
    float p[6] = { x, cy - h / 2, x, cy + h / 2, x + h * 0.86f, cy };
    FillPolygon(cv, p, 3, c);
}

static void GlyphPlus(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    float w = Sf(2.0f);
    Line(cv, cx - s / 2, cy, cx + s / 2, cy, w, c);
    Line(cv, cx, cy - s / 2, cx, cy + s / 2, w, c);
}

static void GlyphClose(Canvas& cv, float cx, float cy, float s, COLORREF c, float w = 0)
{
    if (w <= 0) w = Sf(1.3f);
    Line(cv, cx - s / 2, cy - s / 2, cx + s / 2, cy + s / 2, w, c);
    Line(cv, cx - s / 2, cy + s / 2, cx + s / 2, cy - s / 2, w, c);
}

static void GlyphChevron(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    float w = Sf(1.6f), h = s * 0.5f;
    Line(cv, cx - s / 2, cy - h / 2, cx, cy + h / 2, w, c);
    Line(cv, cx, cy + h / 2, cx + s / 2, cy - h / 2, w, c);
}

static void GlyphCheck(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    float w = Sf(2.0f);
    Line(cv, cx - s * 0.45f, cy, cx - s * 0.12f, cy + s * 0.32f, w, c);
    Line(cv, cx - s * 0.12f, cy + s * 0.32f, cx + s * 0.48f, cy - s * 0.32f, w, c);
}

static void GlyphSearch(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    float r = s * 0.36f;
    Ring(cv, cx - s * 0.08f, cy - s * 0.08f, r, Sf(1.7f), c);
    Line(cv, cx - s * 0.08f + r * 0.72f, cy - s * 0.08f + r * 0.72f, cx + s * 0.48f, cy + s * 0.48f, Sf(1.9f), c);
}

static void GlyphStar(Canvas& cv, float cx, float cy, float r, COLORREF c, int opacity = 255)
{
    float p[20];
    for (int i = 0; i < 10; ++i)
    {
        float a = -1.5707963f + i * 0.6283185f;
        float rr = (i % 2 == 0) ? r : r * 0.45f;
        p[2 * i] = cx + std::cos(a) * rr;
        p[2 * i + 1] = cy + std::sin(a) * rr;
    }
    FillPolygon(cv, p, 10, c, opacity);
}

static void GlyphSparkle(Canvas& cv, float cx, float cy, float r, COLORREF c)
{
    float p[16];
    for (int i = 0; i < 8; ++i)
    {
        float a = -1.5707963f + i * 0.7853982f;
        float rr = (i % 2 == 0) ? r : r * 0.3f;
        p[2 * i] = cx + std::cos(a) * rr;
        p[2 * i + 1] = cy + std::sin(a) * rr;
    }
    FillPolygon(cv, p, 8, c);
}

static void GlyphGrid(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    float g = s * 0.12f, q = (s - g) / 2;
    for (int i = 0; i < 4; ++i)
    {
        float x = cx - s / 2 + (i % 2) * (q + g), y = cy - s / 2 + (i / 2) * (q + g);
        RECT r = { (int)std::floor(x + 0.5f), (int)std::floor(y + 0.5f), (int)std::floor(x + q + 0.5f), (int)std::floor(y + q + 0.5f) };
        FillRoundRect(cv, r, Sf(2), c);
    }
}

static void GlyphClock(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    Ring(cv, cx, cy, s * 0.44f, Sf(1.7f), c);
    Line(cv, cx, cy, cx, cy - s * 0.24f, Sf(1.7f), c);
    Line(cv, cx, cy, cx + s * 0.18f, cy + s * 0.08f, Sf(1.7f), c);
}

static void GlyphWarning(Canvas& cv, float cx, float cy, float s, COLORREF c, COLORREF bg)
{
    float p[6] = { cx, cy - s * 0.48f, cx + s * 0.52f, cy + s * 0.42f, cx - s * 0.52f, cy + s * 0.42f };
    FillPolygon(cv, p, 3, c);
    Line(cv, cx, cy - s * 0.14f, cx, cy + s * 0.12f, Sf(1.6f), bg);
    FillCircle(cv, cx, cy + s * 0.27f, Sf(1.1f), bg);
}

static void GlyphGear(Canvas& cv, float cx, float cy, float s, COLORREF c, COLORREF bg)
{
    const int teeth = 8;
    float p[teeth * 4 * 2];
    float ro = s * 0.5f, ri = s * 0.36f;
    for (int i = 0; i < teeth; ++i)
    {
        float a = i * 6.2831853f / teeth;
        float w1 = 0.20f, w2 = 0.28f;
        float pts[4][2] = { { ri, a - w2 }, { ro, a - w1 + 0.06f }, { ro, a + w1 - 0.06f }, { ri, a + w2 } };
        for (int k = 0; k < 4; ++k)
        {
            p[(i * 4 + k) * 2] = cx + std::cos(pts[k][1]) * pts[k][0];
            p[(i * 4 + k) * 2 + 1] = cy + std::sin(pts[k][1]) * pts[k][0];
        }
    }
    FillPolygon(cv, p, teeth * 4, c);
    FillCircle(cv, cx, cy, s * 0.15f, bg);
}

static void GlyphPencil(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    float h = s * 0.13f;
    float ax = cx - s * 0.32f, ay = cy + s * 0.32f, bx = cx + s * 0.38f, by = cy - s * 0.38f;
    float nx = h, ny = h;   // perpendicular to the 45-degree axis
    float body[8] = { ax + s * 0.1f + nx, ay - s * 0.1f + ny, bx + nx, by + ny, bx - nx, by - ny, ax + s * 0.1f - nx, ay - s * 0.1f - ny };
    FillPolygon(cv, body, 4, c);
    float tip[6] = { ax + s * 0.1f + nx, ay - s * 0.1f + ny, ax + s * 0.1f - nx, ay - s * 0.1f - ny, ax - s * 0.06f, ay + s * 0.06f };
    FillPolygon(cv, tip, 3, c);
}

static void GlyphFolder(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    float l = cx - s * 0.48f, r = cx + s * 0.48f, t = cy - s * 0.36f, b = cy + s * 0.38f;
    float p[14] = { l, t, l + s * 0.34f, t, l + s * 0.44f, t + s * 0.12f, r, t + s * 0.12f, r, b, l, b, l, t };
    FillPolygon(cv, p, 7, c);
}

static void GlyphImage(Canvas& cv, float cx, float cy, float s, COLORREF c)
{
    RECT r = { (int)(cx - s * 0.48f), (int)(cy - s * 0.38f), (int)(cx + s * 0.48f + 1), (int)(cy + s * 0.40f + 1) };
    StrokeRoundRect(cv, r, Sf(2.5f), Sf(1.6f), c);
    float m[8] = { cx - s * 0.36f, cy + s * 0.28f, cx - s * 0.08f, cy - s * 0.02f, cx + s * 0.08f, cy + s * 0.14f,
                   cx - s * 0.36f, cy + s * 0.28f };
    FillPolygon(cv, m, 3, c);
    float m2[6] = { cx - s * 0.02f, cy + s * 0.28f, cx + s * 0.18f, cy + s * 0.04f, cx + s * 0.38f, cy + s * 0.28f };
    FillPolygon(cv, m2, 3, c);
    FillCircle(cv, cx + s * 0.18f, cy - s * 0.16f, s * 0.08f, c);
}

static void GlyphDots(Canvas& cv, float cx, float cy, COLORREF c)
{
    for (int i = -1; i <= 1; ++i) FillCircle(cv, cx + i * Sf(6), cy, Sf(1.9f), c);
}

// Triangle with rounded corners: inset the corners by rad, then sweep a circle of
// radius rad around them (Minkowski sum). Vertices must be given clockwise on screen.
static void FillRoundTri(Canvas& cv, const float* v, float rad, COLORREF c, int opacity = 255)
{
    float in[6];
    for (int i = 0; i < 3; ++i)
    {
        // move each corner toward the incentre so the shape grows back to size after the sweep
        float ax = v[2 * ((i + 2) % 3)], ay = v[2 * ((i + 2) % 3) + 1];
        float bx = v[2 * i], by = v[2 * i + 1];
        float cx = v[2 * ((i + 1) % 3)], cy = v[2 * ((i + 1) % 3) + 1];
        float ux = ax - bx, uy = ay - by, wx = cx - bx, wy = cy - by;
        float ul = std::sqrt(ux * ux + uy * uy), wl = std::sqrt(wx * wx + wy * wy);
        ux /= ul; uy /= ul; wx /= wl; wy /= wl;
        float hx = ux + wx, hy = uy + wy, hl = std::sqrt(hx * hx + hy * hy);
        float half = std::acos(std::max(-1.0f, std::min(1.0f, ux * wx + uy * wy))) * 0.5f;
        float d = rad / std::sin(half);
        in[2 * i] = bx + hx / hl * d;
        in[2 * i + 1] = by + hy / hl * d;
    }
    const int ARC = 8;
    float pts[3 * (ARC + 1) * 2];
    int n = 0;
    for (int i = 0; i < 3; ++i)
    {
        // outward normals of the edge coming in and the edge going out
        float px = in[2 * ((i + 2) % 3)], py = in[2 * ((i + 2) % 3) + 1];
        float bx = in[2 * i], by = in[2 * i + 1];
        float qx = in[2 * ((i + 1) % 3)], qy = in[2 * ((i + 1) % 3) + 1];
        float a0 = std::atan2(-(bx - px), (by - py));
        float a1 = std::atan2(-(qx - bx), (qy - by));
        while (a1 < a0) a1 += 6.2831853f;
        for (int k = 0; k <= ARC; ++k)
        {
            float a = a0 + (a1 - a0) * k / ARC;
            pts[n++] = bx + std::cos(a) * rad;
            pts[n++] = by + std::sin(a) * rad;
        }
    }
    FillPolygon(cv, pts, n / 2, c, opacity);
}

// The app logo: a centred, exactly mirrored M with accent-derived shading.
static void DrawLogo(Canvas& cv, int x, int y, int size)
{
    const float s = (float)size;
    RECT tile = { x, y, x + size, y + size };

    // Keep the tile neutral so every accent remains legible.
    FillRoundRect(cv, tile, s * 0.23f,
                  RGB(0x0B,0x14,0x25), 255,
                  RGB(0x19,0x29,0x40), 2);
    StrokeRoundRect(cv, tile, s * 0.23f, std::max(1.0f, s * 0.012f),
                    Mix(A, RGB(0x52,0x69,0x87), 0.68), 52);

    // Every right-hand coordinate is the exact mirror of the left-hand
    // coordinate around x = 0.5. The shared centre points keep the M aligned.
    const float p[38] = {
        x+s*0.5000f, y+s*0.4414f,
        x+s*0.2539f, y+s*0.3018f,
        x+s*0.2393f, y+s*0.3164f,
        x+s*0.2393f, y+s*0.6621f,
        x+s*0.2520f, y+s*0.6729f,
        x+s*0.3447f, y+s*0.6152f,
        x+s*0.3545f, y+s*0.5977f,
        x+s*0.3545f, y+s*0.4883f,
        x+s*0.4883f, y+s*0.5713f,
        x+s*0.5000f, y+s*0.5791f,
        x+s*0.5117f, y+s*0.5713f,
        x+s*0.6455f, y+s*0.4883f,
        x+s*0.6455f, y+s*0.5977f,
        x+s*0.6553f, y+s*0.6152f,
        x+s*0.7480f, y+s*0.6729f,
        x+s*0.7607f, y+s*0.6621f,
        x+s*0.7607f, y+s*0.3164f,
        x+s*0.7461f, y+s*0.3018f,
        x+s*0.5000f, y+s*0.4414f
    };

    // Accent-derived tonal range. The hue follows the selected accent while
    // the light and dark mixes preserve the logo's folded, dimensional finish.
    const COLORREF face       = Mix(A, C_WHITE, 0.10);
    const COLORREF upper      = Mix(A, C_WHITE, 0.48);
    const COLORREF upperSoft  = Mix(A, C_WHITE, 0.29);
    const COLORREF lower      = Mix(A, C_BLACK, 0.34);
    const COLORREF deep       = Mix(A, C_BLACK, 0.52);
    const COLORREF edge       = Mix(A, C_BLACK, 0.42);

    float shadow[38];
    for (int i = 0; i < 38; i += 2)
    {
        shadow[i] = p[i] + s * 0.002f;
        shadow[i + 1] = p[i + 1] + s * 0.012f;
    }
    FillPolygon(cv, shadow, 19, RGB(0x02,0x07,0x12), 145);

    // Main M silhouette.
    FillPolygon(cv, p, 19, face);

    // Matching upper-left and upper-right lit faces.
    const float topFacet[14] = {
        x+s*0.2539f, y+s*0.3018f,
        x+s*0.4883f, y+s*0.4414f,
        x+s*0.5000f, y+s*0.4482f,
        x+s*0.5117f, y+s*0.4414f,
        x+s*0.7461f, y+s*0.3018f,
        x+s*0.5117f, y+s*0.4268f,
        x+s*0.5000f, y+s*0.4336f
    };
    FillPolygon(cv, topFacet, 7, upper, 105);

    // Lower outer legs, mirrored around the centre.
    const float leftLower[10] = {
        x+s*0.2393f, y+s*0.5000f,
        x+s*0.3545f, y+s*0.4883f,
        x+s*0.3545f, y+s*0.5977f,
        x+s*0.3447f, y+s*0.6152f,
        x+s*0.2520f, y+s*0.6729f
    };
    const float rightLower[10] = {
        x+s*0.7607f, y+s*0.5000f,
        x+s*0.6455f, y+s*0.4883f,
        x+s*0.6455f, y+s*0.5977f,
        x+s*0.6553f, y+s*0.6152f,
        x+s*0.7480f, y+s*0.6729f
    };
    FillPolygon(cv, leftLower, 5, lower, 68);
    FillPolygon(cv, rightLower, 5, lower, 68);

    // Recessed inner folds: same shape and opacity on both sides.
    const float leftFold[8] = {
        x+s*0.3545f, y+s*0.4883f,
        x+s*0.5000f, y+s*0.5791f,
        x+s*0.5000f, y+s*0.6070f,
        x+s*0.3545f, y+s*0.5230f
    };
    const float rightFold[8] = {
        x+s*0.6455f, y+s*0.4883f,
        x+s*0.5000f, y+s*0.5791f,
        x+s*0.5000f, y+s*0.6070f,
        x+s*0.6455f, y+s*0.5230f
    };
    FillPolygon(cv, leftFold, 4, deep, 58);
    FillPolygon(cv, rightFold, 4, deep, 58);

    // Subtle highlight along the upper ribbon, plus a restrained central
    // crease. Both details use the selected accent's tonal family.
    Line(cv, x+s*0.260f, y+s*0.309f, x+s*0.488f, y+s*0.444f,
         std::max(0.7f, s*0.010f), upperSoft, 105);
    Line(cv, x+s*0.764f, y+s*0.309f, x+s*0.512f, y+s*0.444f,
         std::max(0.7f, s*0.010f), upperSoft, 105);
    Line(cv, x+s*0.3545f, y+s*0.493f, x+s*0.500f, y+s*0.584f,
         std::max(0.7f, s*0.009f), edge, 72);
    Line(cv, x+s*0.6455f, y+s*0.493f, x+s*0.500f, y+s*0.584f,
         std::max(0.7f, s*0.009f), edge, 72);
}

static int CALLBACK FontFoundProc(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM lp)
{
    *(bool*)lp = true;
    return 0;
}

static bool FontExists(const wchar_t* face)
{
    LOGFONTW lf;
    ZeroMemory(&lf, sizeof(lf));
    lf.lfCharSet = DEFAULT_CHARSET;
    lstrcpynW(lf.lfFaceName, face, LF_FACESIZE);
    bool found = false;
    HDC dc = GetDC(NULL);
    EnumFontFamiliesExW(dc, &lf, (FONTENUMPROCW)FontFoundProc, (LPARAM)&found, 0);
    ReleaseDC(NULL, dc);
    return found;
}

// Create a point-sized font using the current window DPI.
static HFONT MakeFontFace(double pt, int weight, const wchar_t* face)
{
    int dpi = (g_dpi > 0) ? g_dpi : 96;
    int height = -(int)(pt * dpi / 72.0 + 0.5);
    if (height == 0) height = -1;
    return CreateFontW(height, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

static HFONT MakeFont(double pt, int weight, bool display = false)
{
    if (g_variableFont)
        return MakeFontFace(pt, weight, display ? L"Segoe UI Variable Display" : L"Segoe UI Variable Text");
    if (weight == FW_SEMIBOLD) return MakeFontFace(pt, FW_SEMIBOLD, L"Segoe UI Semibold");
    return MakeFontFace(pt, weight, L"Segoe UI");
}

// Pixel-sized font (for generated covers, which scale with the cover).
static HFONT MakeFontPx(int px, int weight)
{
    const wchar_t* face = g_variableFont ? L"Segoe UI Variable Display"
                        : (weight == FW_SEMIBOLD ? L"Segoe UI Semibold" : L"Segoe UI");
    return CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

typedef HRESULT (WINAPI *DwmSetAttrFn)(HWND, DWORD, LPCVOID, DWORD);
typedef HRESULT (WINAPI *DwmExtendFn)(HWND, const void*);

// Shadow + rounded corners for our borderless windows (no-op where unsupported).
static void StyleBorderless(HWND h)
{
    static DwmSetAttrFn setAttr = NULL;
    static DwmExtendFn extend = NULL;
    static bool looked = false;
    if (!looked)
    {
        looked = true;
        HMODULE m = LoadLibraryW(L"dwmapi.dll");
        if (m)
        {
            FARPROC p1 = GetProcAddress(m, "DwmSetWindowAttribute");
            FARPROC p2 = GetProcAddress(m, "DwmExtendFrameIntoClientArea");
            setAttr = reinterpret_cast<DwmSetAttrFn>(reinterpret_cast<void*>(p1));
            extend = reinterpret_cast<DwmExtendFn>(reinterpret_cast<void*>(p2));
        }
    }
    if (extend)
    {
        int margins[4] = { 0, 0, 0, 1 };   // MARGINS: left, right, top, bottom
        extend(h, margins);
    }
    if (setAttr)
    {
        int corners = 2;                    // DWMWCP_ROUND
        setAttr(h, 33, &corners, sizeof(corners));
        BOOL dark = TRUE;
        setAttr(h, 20, &dark, sizeof(dark));   // DWMWA_USE_IMMERSIVE_DARK_MODE
    }
}

// Dark context menus on Windows 10 1809+ / 11 (undocumented uxtheme ordinals,
// only called on builds that have them).
static void EnableDarkMenus()
{
    typedef LONG (WINAPI *RtlGetVersionFn)(OSVERSIONINFOW*);
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    if (!nt) return;
    FARPROC pv = GetProcAddress(nt, "RtlGetVersion");
    RtlGetVersionFn getVer = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(pv));
    if (!getVer) return;
    OSVERSIONINFOW vi;
    ZeroMemory(&vi, sizeof(vi));
    vi.dwOSVersionInfoSize = sizeof(vi);
    if (getVer(&vi) != 0 || vi.dwMajorVersion < 10 || vi.dwBuildNumber < 17763) return;
    HMODULE ux = LoadLibraryW(L"uxtheme.dll");
    if (!ux) return;
    typedef int (WINAPI *SetModeFn)(int);
    typedef void (WINAPI *FlushFn)(void);
    FARPROC p135 = GetProcAddress(ux, MAKEINTRESOURCEA(135));
    FARPROC p136 = GetProcAddress(ux, MAKEINTRESOURCEA(136));
    SetModeFn setMode = reinterpret_cast<SetModeFn>(reinterpret_cast<void*>(p135));
    FlushFn flush = reinterpret_cast<FlushFn>(reinterpret_cast<void*>(p136));
    if (setMode) setMode(2);   // ForceDark (on 1809 this is AllowDarkModeForApp(TRUE))
    if (flush) flush();
}

// ===========================================================================
// Icons and covers
// ===========================================================================

static bool InRoundRectD(double x, double y, double n, double r)
{
    if (x < 0 || y < 0 || x > n || y > n) return false;
    double cx = x < r ? r : (x > n - r ? n - r : x);
    double cy = y < r ? r : (y > n - r ? n - r : y);
    double dx = x - cx, dy = y - cy;
    return dx * dx + dy * dy <= r * r;
}

static bool InTriangleD(double px, double py, double ax, double ay, double bx, double by, double cx, double cy)
{
    double d1 = (px - bx) * (ay - by) - (ax - bx) * (py - by);
    double d2 = (px - cx) * (by - cy) - (bx - cx) * (py - cy);
    double d3 = (px - ax) * (cy - ay) - (cx - ax) * (py - ay);
    bool neg = d1 < 0 || d2 < 0 || d3 < 0;
    bool pos = d1 > 0 || d2 > 0 || d3 > 0;
    return !(neg && pos);
}

// Window/taskbar icon: the same DrawLogo artwork, rendered on black and on white
// so real alpha can be recovered (alpha = 1 - (white - black)).
static HICON CreateLogoIconOld(int n);
static HICON CreateLogoIcon(int n)
{
    RECT all = { 0, 0, n, n };
    Canvas onBlack(NULL, all, 0, 0), onWhite(NULL, all, 0, 0);
    if (!onBlack.px || !onWhite.px) return CreateLogoIconOld(n);
    FillSolid(onBlack, all, C_BLACK);
    FillSolid(onWhite, all, C_WHITE);
    DrawLogo(onBlack, 0, 0, n);
    DrawLogo(onWhite, 0, 0, n);
    GdiFlush();

    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = n;
    bi.bmiHeader.biHeight = -n;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HDC sdc = GetDC(NULL);
    HBITMAP color = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, sdc);
    if (!color || !bits) return CreateLogoIconOld(n);
    DWORD* out = (DWORD*)bits;
    for (int i = 0; i < n * n; ++i)
    {
        DWORD b = onBlack.px[i], w = onWhite.px[i];
        int a = 255 - (((int)((w >> 8) & 255)) - ((int)((b >> 8) & 255)));   // from the green channel
        a = ClampI(a, 0, 255);
        if (a == 0) { out[i] = 0; continue; }
        int r = std::min(255, (int)((b >> 16) & 255) * 255 / a);
        int g = std::min(255, (int)((b >> 8) & 255) * 255 / a);
        int bl = std::min(255, (int)(b & 255) * 255 / a);
        out[i] = ((DWORD)a << 24) | ((DWORD)r << 16) | ((DWORD)g << 8) | (DWORD)bl;
    }
    std::vector<BYTE> zeros(((n + 15) / 16) * 2 * n, 0);
    HBITMAP mask = CreateBitmap(n, n, 1, 1, &zeros[0]);
    ICONINFO ii;
    ii.fIcon = TRUE;
    ii.xHotspot = ii.yHotspot = 0;
    ii.hbmMask = mask;
    ii.hbmColor = color;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(mask);
    DeleteObject(color);
    return icon;
}

static HICON CreateLogoIconOld(int n)
{
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = n;
    bi.bmiHeader.biHeight = -n;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HDC sdc = GetDC(NULL);
    HBITMAP color = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, sdc);
    if (!color || !bits) return NULL;
    DWORD* px = (DWORD*)bits;
    const int SS = 4;
    const double r = n * 0.26;
    const double ax = n * 0.39, ay = n * 0.29, bx = n * 0.39, by = n * 0.71, cx = n * 0.74, cy = n * 0.5;
    for (int y = 0; y < n; ++y)
    {
        COLORREF base = Mix(Mix(A, C_WHITE, 0.18), Mix(A, C_BLACK, 0.18), (double)y / n);
        for (int x = 0; x < n; ++x)
        {
            int inBox = 0, inTri = 0;
            for (int sy = 0; sy < SS; ++sy)
                for (int sx = 0; sx < SS; ++sx)
                {
                    double fx = x + (sx + 0.5) / SS, fy = y + (sy + 0.5) / SS;
                    if (InRoundRectD(fx, fy, n, r))
                    {
                        ++inBox;
                        if (InTriangleD(fx, fy, ax, ay, bx, by, cx, cy)) ++inTri;
                    }
                }
            if (inBox == 0) { px[y * n + x] = 0; continue; }
            COLORREF c = Mix(base, A_INK, (double)inTri / inBox);
            DWORD a = (DWORD)(255.0 * inBox / (SS * SS) + 0.5);
            px[y * n + x] = (a << 24) | ToDw(c);
        }
    }
    std::vector<BYTE> zeros(((n + 15) / 16) * 2 * n, 0);
    HBITMAP mask = CreateBitmap(n, n, 1, 1, &zeros[0]);
    ICONINFO ii;
    ii.fIcon = TRUE;
    ii.xHotspot = ii.yHotspot = 0;
    ii.hbmMask = mask;
    ii.hbmColor = color;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(mask);
    DeleteObject(color);
    return icon;
}

static COLORREF PaletteColor(const std::wstring& name)
{
    unsigned h = 0;
    for (wchar_t c : name) h = h * 31 + (unsigned)towlower(c);
    return kTilePalette[h % (sizeof(kTilePalette) / sizeof(kTilePalette[0]))];
}

struct IconSet { HICON row, huge; COLORREF accent; };
static std::map<std::wstring, IconSet> g_icons;

typedef UINT (WINAPI *PrivateExtractIconsFn)(LPCWSTR, int, int, int, HICON*, UINT*, UINT, UINT);

static HICON ExtractIconSized(const std::wstring& path, int size)
{
    static PrivateExtractIconsFn fn = NULL;
    static bool looked = false;
    if (!looked)
    {
        looked = true;
        FARPROC p = GetProcAddress(GetModuleHandleW(L"user32.dll"), "PrivateExtractIconsW");
        fn = reinterpret_cast<PrivateExtractIconsFn>(reinterpret_cast<void*>(p));
    }
    if (!fn) return NULL;
    HICON icon = NULL;
    UINT id = 0;
    UINT got = fn(path.c_str(), 0, size, size, &icon, &id, 1, 0);
    if (got == 0 || got == 0xFFFFFFFF) return NULL;
    return icon;
}

// Dominant colour of an icon, favouring saturated pixels.
static COLORREF IconAccent(HICON icon, COLORREF fallback)
{
    ICONINFO ii;
    if (!GetIconInfo(icon, &ii)) return fallback;
    COLORREF result = fallback;
    if (ii.hbmColor)
    {
        BITMAP bm;
        if (GetObject(ii.hbmColor, sizeof(bm), &bm) && bm.bmWidth > 0 && bm.bmHeight > 0)
        {
            int w = bm.bmWidth, h = bm.bmHeight;
            BITMAPINFO bi;
            ZeroMemory(&bi, sizeof(bi));
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = w;
            bi.bmiHeader.biHeight = -h;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            std::vector<DWORD> px((size_t)w * h);
            HDC dc = GetDC(NULL);
            if (GetDIBits(dc, ii.hbmColor, 0, h, &px[0], &bi, DIB_RGB_COLORS) == h)
            {
                bool hasAlpha = false;
                for (size_t i = 0; i < px.size() && !hasAlpha; ++i) hasAlpha = (px[i] >> 24) != 0;
                double sr = 0, sg = 0, sb = 0, sw = 0;
                for (size_t i = 0; i < px.size(); ++i)
                {
                    DWORD p = px[i];
                    int a = hasAlpha ? (int)(p >> 24) : 255;
                    if (a < 128) continue;
                    int r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
                    int mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
                    if (mx < 30) continue;
                    double wgt = 1.0 + (mx - mn) * (mx - mn) / 64.0;
                    sr += r * wgt; sg += g * wgt; sb += b * wgt; sw += wgt;
                }
                if (sw > 0)
                {
                    COLORREF c = RGB((int)(sr / sw), (int)(sg / sw), (int)(sb / sw));
                    int mx = std::max((int)GetRValue(c), std::max((int)GetGValue(c), (int)GetBValue(c)));
                    int mn = std::min((int)GetRValue(c), std::min((int)GetGValue(c), (int)GetBValue(c)));
                    result = (mx - mn < 40) ? Mix(c, fallback, 0.6) : c;   // too grey: lean on palette
                }
            }
            ReleaseDC(NULL, dc);
        }
        DeleteObject(ii.hbmColor);
    }
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    return result;
}

static const IconSet& GetIcons(const Game& g)
{
    std::wstring key = Lower(g.exe) + L"|" + g.name;
    std::map<std::wstring, IconSet>::iterator it = g_icons.find(key);
    if (it != g_icons.end()) return it->second;
    IconSet s;
    s.row = s.huge = NULL;
    s.accent = PaletteColor(g.name);
    if (!IsUri(g.exe) && FileExists(g.exe))
    {
        s.huge = ExtractIconSized(g.exe, 128);
        s.row = ExtractIconSized(g.exe, S(32));
        if (!s.huge || !s.row)
        {
            HICON large = NULL;
            ExtractIconExW(g.exe.c_str(), 0, &large, NULL, 1);
            if (!s.huge) s.huge = large;
            if (!s.row) s.row = large;
        }
        if (s.huge) s.accent = IconAccent(s.huge, s.accent);
    }
    return g_icons.insert(std::make_pair(key, s)).first->second;
}

// ---- GDI+ (loaded at runtime) for decoding JPG / PNG / BMP / GIF ----------

namespace gdip
{
    typedef int (WINAPI *StartupFn)(ULONG_PTR*, const void*, void*);
    typedef int (WINAPI *FromFileFn)(const WCHAR*, void**);
    typedef int (WINAPI *GetDimFn)(void*, UINT*);
    typedef int (WINAPI *FromScan0Fn)(INT, INT, INT, INT, BYTE*, void**);
    typedef int (WINAPI *GetCtxFn)(void*, void**);
    typedef int (WINAPI *SetModeFn)(void*, int);
    typedef int (WINAPI *DrawFn)(void*, void*, INT, INT, INT, INT, INT, INT, INT, INT, int, void*, void*, void*);
    typedef int (WINAPI *DisposeFn)(void*);
    typedef int (WINAPI *CreateAttrFn)(void**);
    typedef int (WINAPI *WrapFn)(void*, int, DWORD, BOOL);

    static bool tried = false, ok = false;
    static FromFileFn fromFile; static GetDimFn width, height; static FromScan0Fn fromScan0;
    static GetCtxFn context; static SetModeFn interp, pixOffset; static DrawFn draw;
    static DisposeFn delGraphics, disposeImage, disposeAttr; static CreateAttrFn createAttr; static WrapFn wrap;

    template <class F> static F Load(HMODULE m, const char* name)
    {
        return reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m, name)));
    }

    static bool Init()
    {
        if (tried) return ok;
        tried = true;
        HMODULE m = LoadLibraryW(L"gdiplus.dll");
        if (!m) return false;
        StartupFn startup = Load<StartupFn>(m, "GdiplusStartup");
        fromFile     = Load<FromFileFn>(m, "GdipCreateBitmapFromFile");
        width        = Load<GetDimFn>(m, "GdipGetImageWidth");
        height       = Load<GetDimFn>(m, "GdipGetImageHeight");
        fromScan0    = Load<FromScan0Fn>(m, "GdipCreateBitmapFromScan0");
        context      = Load<GetCtxFn>(m, "GdipGetImageGraphicsContext");
        interp       = Load<SetModeFn>(m, "GdipSetInterpolationMode");
        pixOffset    = Load<SetModeFn>(m, "GdipSetPixelOffsetMode");
        draw         = Load<DrawFn>(m, "GdipDrawImageRectRectI");
        delGraphics  = Load<DisposeFn>(m, "GdipDeleteGraphics");
        disposeImage = Load<DisposeFn>(m, "GdipDisposeImage");
        createAttr   = Load<CreateAttrFn>(m, "GdipCreateImageAttributes");
        wrap         = Load<WrapFn>(m, "GdipSetImageAttributesWrapMode");
        disposeAttr  = Load<DisposeFn>(m, "GdipDisposeImageAttributes");
        if (!startup || !fromFile || !width || !height || !fromScan0 || !context || !interp ||
            !draw || !delGraphics || !disposeImage) return false;
        struct { UINT32 version; void* callback; BOOL noThread; BOOL noCodecs; } input = { 1, NULL, FALSE, FALSE };
        ULONG_PTR token = 0;
        ok = startup(&token, &input, NULL) == 0;
        return ok;
    }
}

// Loads an image file, centre-cropped and high-quality scaled to w x h.
static bool LoadImageCover(const std::wstring& path, int w, int h, Bitmap32& out)
{
    if (!gdip::Init() || w <= 0 || h <= 0) return false;
    void* img = NULL;
    if (gdip::fromFile(path.c_str(), &img) != 0 || !img) return false;
    UINT iw = 0, ih = 0;
    gdip::width(img, &iw);
    gdip::height(img, &ih);
    if (!iw || !ih) { gdip::disposeImage(img); return false; }

    double target = (double)w / h, src = (double)iw / ih;
    int sx = 0, sy = 0, sw = (int)iw, sh = (int)ih;
    if (src > target) { sw = (int)(ih * target); sx = ((int)iw - sw) / 2; }
    else { sh = (int)(iw / target); sy = ((int)ih - sh) / 2; }

    out.w = w;
    out.h = h;
    out.px.assign((size_t)w * h, ToDw(T.card));
    void* bmp = NULL;
    bool done = false;
    if (gdip::fromScan0(w, h, w * 4, 0x00022009 /* PixelFormat32bppRGB */, (BYTE*)&out.px[0], &bmp) == 0 && bmp)
    {
        void* g = NULL;
        if (gdip::context(bmp, &g) == 0 && g)
        {
            gdip::interp(g, 7);                  // HighQualityBicubic
            if (gdip::pixOffset) gdip::pixOffset(g, 4);   // HighQuality
            void* attr = NULL;
            if (gdip::createAttr && gdip::wrap && gdip::createAttr(&attr) == 0 && attr)
                gdip::wrap(attr, 3 /* TileFlipXY */, 0, FALSE);
            done = gdip::draw(g, img, 0, 0, w, h, sx, sy, sw, sh, 2 /* UnitPixel */, attr, NULL, NULL) == 0;
            if (attr && gdip::disposeAttr) gdip::disposeAttr(attr);
            gdip::delGraphics(g);
        }
        gdip::disposeImage(bmp);
    }
    gdip::disposeImage(img);
    return done;
}

// Draws an automatic cover for a game: tinted gradient, its icon and its name.
static void RenderAutoCover(Bitmap32& out, int w, int h, const Game& g)
{
    RECT all = { 0, 0, w, h };
    Canvas cv(NULL, all, 0, 0);
    if (!cv.px) return;
    const IconSet& ic = GetIcons(g);
    // Automatic cover backgrounds follow the launcher's selected accent;
    // the extracted game icon itself remains unchanged.
    COLORREF acc = A;

    COLORREF c1 = Mix(acc, C_BLACK, 0.25), c2 = Mix(acc, C_BLACK, 0.80);
    {
        // The two divisions per pixel only depend on the column or the row.
        std::vector<float> tx((size_t)w);
        for (int x = 0; x < w; ++x) tx[x] = x / (float)w * 0.35f;
        for (int y = 0; y < h; ++y)
        {
            const float ty = y / (float)h * 0.75f;
            DWORD* row = cv.px + (size_t)y * w;
            for (int x = 0; x < w; ++x) row[x] = ToDw(Mix(c1, c2, Clamp01(tx[x] + ty)));
        }
    }
    FillCircle(cv, w * 0.92f, h * 0.06f, w * 0.62f, Mix(acc, C_WHITE, 0.25), 46);
    FillCircle(cv, w * 0.05f, h * 0.98f, w * 0.50f, Mix(acc, C_WHITE, 0.10), 30);
    for (int k = 0; k < 6; ++k)   // faint diagonal light streaks
        Line(cv, -w * 0.2f + k * w * 0.28f, h * 0.0f, w * 0.3f + k * w * 0.28f, h * 0.45f, w * 0.05f, C_WHITE, 7);

    bool tiny = w < 90;   // thumbnails: just the icon, no text
    int is = (int)(w * (tiny ? 0.62f : 0.42f));
    float cx = w * 0.5f, cy = h * (tiny ? 0.5f : 0.37f);
    FillCircle(cv, cx, cy, is * 0.80f, C_WHITE, 16);
    FillCircle(cv, cx, cy, is * 0.64f, C_WHITE, 18);
    if (ic.huge)
        DrawIconEx(cv.dc, (int)(cx - is / 2), (int)(cy - is / 2), ic.huge, is, is, 0, NULL, DI_NORMAL);
    else
    {
        std::wstring letter = L"?";
        for (wchar_t ch : g.name)
            if (iswalnum(ch)) { letter = std::wstring(1, (wchar_t)towupper(ch)); break; }
        HFONT lf = MakeFontPx((int)(w * 0.36f), FW_BOLD);
        RECT lr = { 0, (int)(cy - is * 0.7f), w, (int)(cy + is * 0.7f) };
        Text(cv, letter, lr, lf, C_WHITE, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        DeleteObject(lf);
    }

    if (tiny)
    {
        GdiFlush();
        out.w = w;
        out.h = h;
        out.px.assign(cv.px, cv.px + (size_t)w * h);
        return;
    }

    // darken the bottom so the title reads well
    GdiFlush();
    for (int y = (int)(h * 0.55f); y < h; ++y)
    {
        int op = (int)(170 * Clamp01((y - h * 0.55f) / (h * 0.45f)));
        const int st = Strength(1.0f, op);   // constant for the whole row
        for (int x = 0; x < w; ++x) BlendDw(&cv.px[y * w + x], 0, st);
    }

    HFONT tf = MakeFontPx(std::max(9, (int)(w * 0.105f)), FW_BOLD);
    HFONT sf = MakeFontPx(std::max(8, (int)(w * 0.062f)), FW_SEMIBOLD);
    int pad = (int)(w * 0.08f);
    std::wstring sub = !g.developer.empty() ? g.developer : g.genre;
    int subH = sub.empty() ? 0 : TextHeight(cv.dc, sf, sub, w - 2 * pad, DT_SINGLELINE);
    int titleH = std::min((int)(h * 0.26f), TextHeight(cv.dc, tf, g.name, w - 2 * pad, DT_CENTER | DT_WORDBREAK));
    int bottom = h - (int)(h * 0.07f);
    RECT sr = { pad, bottom - subH, w - pad, bottom };
    RECT tr = { pad, sr.top - (subH ? (int)(h * 0.015f) : 0) - titleH, w - pad, sr.top - (subH ? (int)(h * 0.015f) : 0) };
    Text(cv, g.name, tr, tf, C_WHITE, DT_CENTER | DT_WORDBREAK | DT_END_ELLIPSIS);
    if (!sub.empty()) Text(cv, sub, sr, sf, Mix(C_WHITE, acc, 0.35), DT_CENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DeleteObject(tf);
    DeleteObject(sf);

    GdiFlush();
    out.w = w;
    out.h = h;
    out.px.assign(cv.px, cv.px + (size_t)w * h);
}

enum CoverKind { COVER_AUTO, COVER_FOUND, COVER_CUSTOM };

// Where a game's cover comes from: a custom image, an image in the game folder, or nothing.
static std::wstring FindCoverSource(const Game& g, int& kind)
{
    kind = COVER_AUTO;
    if (!g.cover.empty())
    {
        std::wstring p = ResolveAppPath(g.cover);
        if (FileExists(p)) { kind = COVER_CUSTOM; return p; }
    }
    if (IsUri(g.exe) || g.exe.empty()) return std::wstring();
    std::wstring dir = DirOf(g.exe);
    const wchar_t* names[] = { L"cover", L"poster", L"boxart", L"box", L"library_600x900", L"library_1280x1580", L"capsule", L"folder", NULL };
    const wchar_t* exts[] = { L".jpg", L".jpeg", L".png", L".bmp", NULL };
    for (int e = 0; exts[e]; ++e)
    {
        std::wstring p = dir + L"\\" + StemOf(g.exe) + exts[e];
        if (FileExists(p)) { kind = COVER_FOUND; return p; }
    }
    for (int n = 0; names[n]; ++n)
        for (int e = 0; exts[e]; ++e)
        {
            std::wstring p = dir + L"\\" + names[n] + exts[e];
            if (FileExists(p)) { kind = COVER_FOUND; return p; }
        }
    return std::wstring();
}

struct CoverEntry
{
    Bitmap32 img, tiny;
    int kind;
    unsigned long long used;   // g_coverClock when this entry was last requested
    bool pending;              // placeholder shown while the real image waits for decode budget
    CoverEntry() : kind(COVER_AUTO), used(0), pending(false) {}
};

// Keyed by a plain struct: building a wstring key (several allocations) for every
// card on every paint was a measurable cost on its own.
struct CoverKey
{
    unsigned uid;
    int w, h;
    bool operator<(const CoverKey& o) const
    {
        if (uid != o.uid) return uid < o.uid;
        if (w != o.w) return w < o.w;
        return h < o.h;
    }
};

static std::map<CoverKey, CoverEntry> g_covers;
// Decoding a cover file is synchronous. Opening a big library used to decode every visible
// cover inside a single WM_PAINT, freezing the window. Each paint now gets a small time
// budget (always at least one decode, so progress is guaranteed); covers over budget are
// drawn as the generated placeholder and finished on the following frames.
static LONGLONG g_qpcFreq = 0, g_paintStart = 0;
static int g_paintDecodes = 0;
static bool g_coverPending = false;
static LONGLONG QpcNow() { LARGE_INTEGER v; QueryPerformanceCounter(&v); return v.QuadPart; }
static void BeginCoverBudget()
{
    if (!g_qpcFreq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); g_qpcFreq = f.QuadPart ? f.QuadPart : 1; }
    g_paintStart = QpcNow();
    g_paintDecodes = 0;
}
static bool DecodeBudgetLeft()
{
    if (g_paintDecodes == 0 || !g_qpcFreq) return true;
    return (QpcNow() - g_paintStart) * 1000 / g_qpcFreq < 12;
}
static unsigned long long g_coverClock = 1;          // advanced once per WM_PAINT
static size_t g_coverBytes = 0;
static const size_t kCoverBudget = 96u * 1024u * 1024u;

static size_t CoverBytes(const CoverEntry& e) { return (e.img.px.size() + e.tiny.px.size()) * sizeof(DWORD); }
static void ClearCovers() { g_covers.clear(); g_coverBytes = 0; }

static const CoverEntry& GetCover(const Game& g, int w, int h)
{
    CoverKey key;
    key.uid = g.uid; key.w = w; key.h = h;
    std::map<CoverKey, CoverEntry>::iterator it = g_covers.find(key);
    CoverEntry* ep;
    if (it != g_covers.end())
    {
        ep = &it->second;
        ep->used = g_coverClock;
        if (!ep->pending) return *ep;
        if (!DecodeBudgetLeft()) { g_coverPending = true; return *ep; }
        // Budget available: replace the placeholder in place (references stay valid).
        g_coverBytes -= CoverBytes(*ep);
        *ep = CoverEntry();
        ep->used = g_coverClock;
    }
    else
    {
        // Build straight into the cache slot so the (large) bitmaps are never copied.
        ep = &g_covers[key];
        ep->used = g_coverClock;
    }
    CoverEntry& e = *ep;
    int kind = COVER_AUTO;
    std::wstring src = FindCoverSource(g, kind);
    e.kind = COVER_AUTO;
    if (!src.empty() && !DecodeBudgetLeft())
    {
        e.pending = true;
        g_coverPending = true;
        RenderAutoCover(e.img, w, h, g);
    }
    else if (!src.empty() && (++g_paintDecodes, LoadImageCover(src, w, h, e.img))) e.kind = kind;
    else RenderAutoCover(e.img, w, h, g);

    // tiny blurred copy for backdrops: box-average down to 10 x 15
    if (e.img.w > 0)
    {
        e.tiny.w = 10;
        e.tiny.h = 15;
        e.tiny.px.resize(150);
        for (int ty = 0; ty < 15; ++ty)
            for (int tx = 0; tx < 10; ++tx)
            {
                int xa = tx * e.img.w / 10, xb = std::max(xa + 1, (tx + 1) * e.img.w / 10);
                int ya = ty * e.img.h / 15, yb = std::max(ya + 1, (ty + 1) * e.img.h / 15);
                long long sr = 0, sg = 0, sb = 0, n = 0;
                for (int y = ya; y < yb; y += 2)
                    for (int x = xa; x < xb; x += 2)
                    {
                        DWORD p = e.img.px[(size_t)y * e.img.w + x];
                        sr += (p >> 16) & 255; sg += (p >> 8) & 255; sb += p & 255; ++n;
                    }
                if (!n) n = 1;
                e.tiny.px[ty * 10 + tx] = (DWORD)(((sr / n) << 16) | ((sg / n) << 8) | (sb / n));
            }
    }
    g_coverBytes += CoverBytes(e);

    // Keep memory bounded by evicting the least recently used covers. The old code
    // threw the *whole* cache away past 600 entries, which made every visible card
    // re-decode its image (synchronously, on the UI thread) on the next frame.
    // Anything requested during the current frame is never evicted, so references
    // handed out earlier in the same paint stay valid.
    while (g_coverBytes > kCoverBudget)
    {
        std::map<CoverKey, CoverEntry>::iterator oldest = g_covers.end();
        for (it = g_covers.begin(); it != g_covers.end(); ++it)
            if (it->second.used < g_coverClock &&
                (oldest == g_covers.end() || it->second.used < oldest->second.used))
                oldest = it;
        if (oldest == g_covers.end()) break;
        g_coverBytes -= CoverBytes(oldest->second);
        g_covers.erase(oldest);
    }
    return e;
}

static void PurgeCovers(unsigned uid)
{
    for (std::map<CoverKey, CoverEntry>::iterator it = g_covers.begin(); it != g_covers.end();)
    {
        if (it->first.uid == uid) { g_coverBytes -= CoverBytes(it->second); g_covers.erase(it++); }
        else ++it;
    }
}

// Icons are GDI objects (the process-wide limit is ~10,000). They used to be dropped
// from the map without DestroyIcon, so every debounced preview refresh in the edit
// dialog leaked up to two handles.
static void PurgeIcons(const Game& g)
{
    std::map<std::wstring, IconSet>::iterator it = g_icons.find(Lower(g.exe) + L"|" + g.name);
    if (it == g_icons.end()) return;
    if (it->second.row) DestroyIcon(it->second.row);
    if (it->second.huge && it->second.huge != it->second.row) DestroyIcon(it->second.huge);
    g_icons.erase(it);
}

// Copies an image into the launcher's covers folder; returns the relative path.
static std::wstring CopyCoverIntoLibrary(const std::wstring& src, const std::wstring& gameName)
{
    std::wstring dir = g_appDir + L"\\covers";
    CreateDirectoryW(dir.c_str(), NULL);
    std::wstring safe;
    for (wchar_t c : gameName)
    {
        if (iswalnum(c)) safe += c;
        else if (c == L' ' || c == L'-' || c == L'_') safe += L'_';
        if (safe.size() >= 40) break;
    }
    if (safe.empty()) safe = L"game";
    std::wstring rel = L"covers\\" + safe + L"_" + ToWStr(Now()) + ExtOf(src);
    if (!CopyFileW(src.c_str(), (g_appDir + L"\\" + rel).c_str(), FALSE)) return std::wstring();
    return rel;
}

static void DeleteOwnedCover(const std::wstring& rel)
{
    if (rel.compare(0, 7, L"covers\\") == 0) DeleteFileW((g_appDir + L"\\" + rel).c_str());
}

// ===========================================================================
// Main window state
// ===========================================================================

enum HotId
{
    H_NONE, H_SEARCHBOX, H_ADD, H_NAV, H_SETTINGS, H_NOWPLAYING, H_SORT, H_SIZE, H_GRID_BG,
    H_CARD, H_CARD_PLAY, H_CARD_FAV, H_GRID_THUMB, H_PANEL_THUMB, H_EMPTY_ADD, H_CLEAR_SEARCH,
    H_P_COVER, H_P_PLAY, H_P_FAV, H_P_EDIT, H_P_FOLDER, H_P_SETCOVER, H_P_MORE, H_P_RECENT,
    H_OV_BG, H_OV_PANEL, H_OV_CLOSE, H_SET_ACCENT, H_SET_HUE, H_SET_THEME, H_SET_SIZE, H_SET_TOGGLE,
    H_SET_RESET, H_SET_DONE, H_CONF_CANCEL, H_CONF_OK, H_PANEL_TOGGLE, H_PANEL_CLOSE, H_SET_PANEL
};

struct Hot { RECT r, vis; int id, data; bool hand; };

static void PaintEditOverlay(Canvas& cv);
static void PositionEditOverlay();
static void CloseEditOverlay(bool save);
static void Select(unsigned uid);

enum Overlay { OV_NONE, OV_SETTINGS, OV_CONFIRM, OV_EDIT };

enum
{
    CMD_PLAY = 1000, CMD_EDIT, CMD_COVER, CMD_COVER_AUTO, CMD_FAV, CMD_FOLDER, CMD_COPY, CMD_REMOVE,
    CMD_ADD, CMD_SETTINGS, CMD_TOGGLE_PANEL, CMD_SORT_FIRST = 1100
};

static const UINT WM_APP_EXITED = WM_APP + 2;
static const UINT_PTR TIMER_TOAST = 1, TIMER_SCROLL = 2, TIMER_CLOCK = 3, TIMER_ANIM = 4, TIMER_COVERS = 6;

struct Scroller { float pos, target; int content, view; };

struct RunningGame { unsigned uid; HANDLE proc; long long start; };

static HWND g_hMain = NULL, g_hSearch = NULL;
static WNDPROC g_oldSearchProc = NULL;
static RECT g_rcTitle, g_rcSide, g_rcGrid, g_rcPanel, g_rcSearch, g_rcMin, g_rcMax, g_rcClose;
static int  g_capHover = 0, g_capPressed = 0;
static std::vector<Hot> g_hots;
static int  g_hoverId = H_NONE, g_hoverData = -1, g_pressId = H_NONE, g_pressData = -1;
static float g_buttonHoverProgress = 0.0f;
static int g_buttonAnimId = H_NONE, g_buttonAnimData = -1;
static Scroller g_gridScroll = { 0, 0, 0, 0 }, g_panelScroll = { 0, 0, 0, 0 };
static int  g_drag = 0, g_dragY0 = 0;
static float g_dragPos0 = 0, g_dragScale[2] = { 1, 1 };
static int  g_overlay = OV_NONE;
static float g_overlayProgress = 1.0f;
static DWORD g_overlayStartTick = 0;
static bool g_modalShade = false;
struct EditDlgState;
static EditDlgState* g_editDlg = NULL;
static WNDPROC g_oldDlgEditProc = NULL;
static unsigned g_confirmUid = 0, g_menuUid = 0;
static std::wstring g_toast;
static bool g_toastError = false;
static bool g_fullscreen = false;
static WINDOWPLACEMENT g_wpPrev;
static bool g_minimizedForGame = false;
static int  g_gridCols = 1;
static std::vector<RunningGame> g_running;
static RECT g_accentSlider = { 0, 0, 0, 0 };
static bool g_accentDrag = false;
static int g_themeFade = 0;
static float g_togglePosition[4] = { -1.0f, -1.0f, -1.0f, -1.0f };
static bool g_rail = false;        // sidebar collapsed to icons
static bool g_shortH = false;      // window too short for roomy sheets
static std::wstring g_tipText;     // tooltip for rail icons (painted last)
static RECT g_tipAnchor;

static bool IsRunning(unsigned uid)
{
    for (size_t i = 0; i < g_running.size(); ++i) if (g_running[i].uid == uid) return true;
    return false;
}

static long long RunningSince(unsigned uid)
{
    for (size_t i = 0; i < g_running.size(); ++i) if (g_running[i].uid == uid) return g_running[i].start;
    return 0;
}

static void ApplyTheme()
{
    g_set.theme = ClampI(g_set.theme, 0, 1);
    T = kThemes[g_set.theme];
    A = g_set.accent == ACCENT_COUNT ? FromDw((DWORD)g_set.customAccent) : kAccents[g_set.accent].color;
    double lum = (0.299 * GetRValue(A) + 0.587 * GetGValue(A) + 0.114 * GetBValue(A)) / 255.0;
    A_INK = lum > 0.62 ? RGB(0x14, 0x15, 0x18) : C_WHITE;
    if (g_brRaised) DeleteObject(g_brRaised);
    if (g_brBase) DeleteObject(g_brBase);
    g_brRaised = CreateSolidBrush(T.raised);
    g_brBase = CreateSolidBrush(T.base);
}

static void UpdateWindowIcon()
{
    if (!g_hMain) return;
    HICON big = CreateLogoIcon(GetSystemMetrics(SM_CXICON));
    HICON sm = CreateLogoIcon(GetSystemMetrics(SM_CXSMICON));
    HICON oldBig = (HICON)SendMessageW(g_hMain, WM_SETICON, ICON_BIG, (LPARAM)big);
    HICON oldSm = (HICON)SendMessageW(g_hMain, WM_SETICON, ICON_SMALL, (LPARAM)sm);
    if (oldBig) DestroyIcon(oldBig);
    if (oldSm) DestroyIcon(oldSm);
}

static void SyncPanel();
static void Repaint()
{
    if (!g_hMain) return;
    SyncPanel();   // show/hide the details panel if the selection or mode changed
    InvalidateRect(g_hMain, NULL, FALSE);
}

static void RepaintRect(const RECT& r)
{
    RECT x = r;
    InflateRect(&x, S(14), S(14));
    InvalidateRect(g_hMain, &x, FALSE);
}

static bool InFilter(const Game& g, int f)
{
    switch (f)
    {
    case F_FAV:      return g.favorite;
    case F_RECENT:   return g.lastPlayed > 0;
    case F_UNPLAYED: return g.playCount == 0;
    case F_MISSING:  return !CanLaunch(g);
    }
    return true;
}

static int CountFilter(int f)
{
    int n = 0;
    for (size_t i = 0; i < g_games.size(); ++i) if (InFilter(g_games[i], f)) ++n;
    return n;
}

// Case-insensitive substring test; `q` is already lower-case. Avoids the four lower-cased
// string copies per game that every keystroke in the search box used to make.
static inline wchar_t LowerCh(wchar_t c)
{
    return c < 128 ? (c >= L'A' && c <= L'Z' ? (wchar_t)(c + 32) : c)
                   : (wchar_t)(UINT_PTR)CharLowerW((LPWSTR)(UINT_PTR)c);
}
static bool ContainsLower(const std::wstring& hay, const std::wstring& q)
{
    const size_t n = hay.size(), m = q.size();
    if (m > n) return false;
    for (size_t i = 0; i + m <= n; ++i)
    {
        size_t k = 0;
        while (k < m && LowerCh(hay[i + k]) == q[k]) ++k;
        if (k == m) return true;
    }
    return false;
}

static bool Matches(const Game& g, const std::wstring& q)
{
    if (q.empty()) return true;
    return ContainsLower(g.name, q) || ContainsLower(g.genre, q) ||
           ContainsLower(g.developer, q) || ContainsLower(g.notes, q);
}

static void RebuildView()
{
    if (g_set.filter == F_MISSING && CountFilter(F_MISSING) == 0) g_set.filter = F_ALL;
    std::wstring q = Lower(Trim(GetText(g_hSearch)));
    g_view.clear();
    for (int i = 0; i < (int)g_games.size(); ++i)
        if (InFilter(g_games[i], g_set.filter) && Matches(g_games[i], q)) g_view.push_back(i);

    int mode = g_set.filter == F_RECENT ? SORT_RECENT : g_set.sortMode;
    std::sort(g_view.begin(), g_view.end(), [mode](int a, int b) -> bool
    {
        const Game& A1 = g_games[a];
        const Game& B1 = g_games[b];
        if (mode == SORT_RECENT && A1.lastPlayed != B1.lastPlayed) return A1.lastPlayed > B1.lastPlayed;
        if (mode == SORT_PLAYTIME && A1.playSeconds != B1.playSeconds) return A1.playSeconds > B1.playSeconds;
        if (mode == SORT_ADDED && A1.added != B1.added) return A1.added > B1.added;
        if (A1.favorite != B1.favorite && mode == SORT_NAME) return A1.favorite;   // favourites first
        int n = lstrcmpiW(A1.name.c_str(), B1.name.c_str());
        return n != 0 ? n < 0 : a < b;
    });
    if (FindGame(g_selUid) < 0) g_selUid = 0;
    Repaint();
}

// ===========================================================================
// Layout
// ===========================================================================

struct GridGeom { RECT view; int cw, ch, titleH, gapX, gapY, cols, cellW, cellH, contentH; };

static GridGeom ComputeGrid()
{
    GridGeom G;
    int side = g_rail ? S(22) : S(32);
    SetRect(&G.view, g_rcGrid.left + side, g_rcGrid.top + (g_shortH ? S(70) : S(86)), g_rcGrid.right - S(22), g_rcGrid.bottom);
    G.cw = S(kCoverSizes[g_set.coverSize][0]);
    G.ch = S(kCoverSizes[g_set.coverSize][1]);
    G.titleH = g_set.showTitles ? S(48) : 0;
    int minGap = S(24), vw = G.view.right - G.view.left;
    G.cols = std::max(1, (vw + minGap) / (G.cw + minGap));
    G.gapX = G.cols > 1 ? std::min(S(48), (vw - G.cols * G.cw) / (G.cols - 1)) : 0;
    G.gapY = S(26);
    G.cellW = G.cw + G.gapX;
    G.cellH = G.ch + G.titleH + G.gapY;
    int n = (int)g_view.size(), rows = (n + G.cols - 1) / G.cols;
    G.contentH = rows ? rows * G.cellH - G.gapY + S(8) + S(28) : 0;
    return G;
}

static RECT CardCoverRect(const GridGeom& G, int index, float scroll)
{
    int c = index % G.cols, r = index / G.cols;
    int x = G.view.left + c * G.cellW, y = G.view.top + S(8) + r * G.cellH - (int)scroll;
    RECT rc = { x, y, x + G.cw, y + G.ch };
    return rc;
}

static bool PanelVisible()
{
    return g_set.panelMode == PANEL_ALWAYS || (g_set.panelMode == PANEL_SELECTED && GameByUid(g_selUid) != NULL);
}

static void Layout(int W, int H)
{
    bool panel = PanelVisible();
    g_rail = W < S(panel ? WIDE_W : 760);   // without the panel there's room for the full sidebar sooner
    g_shortH = H < S(TALL_H);
    int sideW = g_rail ? S(RAIL_W) : S(SIDEBAR_W);
    int panelW = !panel ? 0 : (W < S(WIDE_W) ? S(PANEL_W_S) : S(PANEL_W));
    SetRect(&g_rcTitle, 0, 0, W, S(TITLE_H));
    SetRect(&g_rcSide, 0, S(TITLE_H), sideW, H);
    SetRect(&g_rcPanel, W - panelW, S(TITLE_H), W, H);
    SetRect(&g_rcGrid, g_rcSide.right, S(TITLE_H), g_rcPanel.left, H);

    int bw = S(46);
    SetRect(&g_rcClose, W - bw, 0, W, S(TITLE_H));
    SetRect(&g_rcMax, W - 2 * bw, 0, W - bw, S(TITLE_H));
    SetRect(&g_rcMin, W - 3 * bw, 0, W - 2 * bw, S(TITLE_H));

    int sh = S(34), sy = (S(TITLE_H) - sh) / 2;
    int sx = g_rcGrid.left + (g_rail ? S(20) : S(28));
    int sw = std::min(S(460), (int)g_rcMin.left - S(24) - sx);
    SetRect(&g_rcSearch, sx, sy, sx + sw, sy + sh);
    MoveWindow(g_hSearch, g_rcSearch.left + S(36), sy + (sh - g_bodyFontH) / 2,
               sw - S(36) - S(62), g_bodyFontH, FALSE);
}

static void Relayout()
{
    if (!g_hMain) return;
    RECT rc;
    GetClientRect(g_hMain, &rc);
    Layout(rc.right, rc.bottom);
    InvalidateRect(g_hMain, NULL, FALSE);
    if (g_hSearch) InvalidateRect(g_hSearch, NULL, TRUE);
}

static void SyncPanel()
{
    bool shown = g_rcPanel.right > g_rcPanel.left;
    if (shown != PanelVisible()) Relayout();
}

// ===========================================================================
// Hot regions (immediate-mode hit testing)
// ===========================================================================

static void AddHot(const RECT& r, int id, int data = 0, bool hand = true, const RECT* vis = NULL)
{
    Hot h;
    h.r = r;
    h.vis = vis ? *vis : r;
    h.id = id;
    h.data = data;
    h.hand = hand;
    g_hots.push_back(h);
}

static void AddHotClipped(const RECT& r, const RECT& clip, int id, int data = 0, bool hand = true, const RECT* vis = NULL)
{
    RECT x;
    if (IntersectRect(&x, &r, &clip)) AddHot(x, id, data, hand, vis ? vis : &r);
}

static const Hot* HotAt(POINT p)
{
    for (int i = (int)g_hots.size() - 1; i >= 0; --i)
        if (PtInRect(&g_hots[i].r, p)) return &g_hots[i];
    return NULL;
}

static bool Hovered(int id, int data = 0) { return g_hoverId == id && g_hoverData == data; }
static bool Pressed(int id, int data = 0) { return g_pressId == id && g_pressData == data && Hovered(id, data); }

// ===========================================================================
// Painting: widgets
// ===========================================================================

enum BtnStyle { BS_ACCENT, BS_SOFT, BS_GHOST, BS_DANGER };

static void Button(Canvas& cv, const RECT& r, const std::wstring& label, int style, int hotId, int data = 0,
                   HFONT font = NULL, float radius = -1, bool enabled = true, const RECT* clip = NULL)
{
    if (!font) font = g_fButton;
    bool hov = enabled && Hovered(hotId, data), prs = enabled && Pressed(hotId, data);
    float rad = radius < 0 ? Sf(10) : radius;
    COLORREF fill = T.raised, text = T.text;
    switch (style)
    {
    case BS_ACCENT:
        fill = !enabled ? T.raised : A;
        text = enabled ? A_INK : T.faint;
        break;
    case BS_SOFT:
        fill = prs ? Mix(T.raised, C_BLACK, 0.15) : hov ? Mix(T.raised, C_WHITE, 0.07) : T.raised;
        text = enabled ? T.text : T.faint;
        break;
    case BS_GHOST:
        fill = prs ? T.raised : hov ? Mix(T.raised, T.side, 0.3) : 0xFFFFFFFF;
        text = hov ? T.text : T.muted;
        break;
    case BS_DANGER:
        fill = prs ? Mix(C_RED, C_BLACK, 0.2) : hov ? Mix(C_RED, C_WHITE, 0.1) : C_RED;
        text = C_WHITE;
        break;
    }
    if (style == BS_ACCENT && enabled)
        AccentFill(cv, r, rad, hov, prs);
    else if (fill != 0xFFFFFFFF)
    {
        // Give every filled button a quiet vertical lift, while keeping the
        // accent action richer and more prominent than secondary controls.
        double highlight = prs ? 0.004 : (hov ? 0.016 : 0.006);
        double shade = prs ? 0.12 : (hov ? 0.075 : 0.09);
        COLORREF top = Mix(fill, C_WHITE, highlight);
        COLORREF bottom = Mix(fill, C_BLACK, shade);
        RECT visual = r;
        bool animatingThis = hotId == g_buttonAnimId && data == g_buttonAnimData;
        float lift = animatingThis ? g_buttonHoverProgress * Sf(1.0f) : 0.0f;
        if (prs) lift = -Sf(1.0f);
        if (lift != 0.0f) {
            InflateRect(&visual, (int)(lift * 0.45f), (int)(lift * 0.45f));
            OffsetRect(&visual, 0, (int)(-lift * 0.35f));
        }
        FillRoundRect(cv, visual, rad, top, 255, bottom, 2);
    }
    Text(cv, label, r, font, text, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (hotId != H_NONE && enabled)
    {
        if (clip) AddHotClipped(r, *clip, hotId, data);
        else AddHot(r, hotId, data);
    }
}

static bool BehaviourToggleValue(int index)
{
    switch (index)
    {
    case 0: return g_set.showTitles;
    case 1: return g_set.minimizeOnPlay;
    case 2: return g_set.confirmRemove;
    case 3: return g_set.showSearch;
    }
    return false;
}

static void SetBehaviourToggleValue(int index, bool value)
{
    switch (index)
    {
    case 0: g_set.showTitles = value; break;
    case 1: g_set.minimizeOnPlay = value; break;
    case 2: g_set.confirmRemove = value; break;
    case 3: g_set.showSearch = value; break;
    }
}

static void Toggle(Canvas& cv, const RECT& r, bool on, bool hover, int animKey = -1)
{
    // One animated value drives the entire switch: track colour and knob position
    // can never disagree while a setting is transitioning.
    float t = on ? 1.0f : 0.0f;
    if (animKey >= 0 && animKey < 4)
    {
        if (g_togglePosition[animKey] < 0.0f)
            g_togglePosition[animKey] = t;
        t = (float)std::max(0.0, std::min(1.0, (double)g_togglePosition[animKey]));
    }

    float rad = (r.bottom - r.top) * 0.5f;
    COLORREF track = Mix(T.raised, A, t);
    if (hover) track = Mix(track, C_WHITE, 0.045);
    FillRoundRect(cv, r, rad, track);

    float d = (r.bottom - r.top) - Sf(6);
    float left = r.left + Sf(3) + d / 2, right = r.right - Sf(3) - d / 2;
    COLORREF knob = Mix(T.muted, A_INK, t);
    FillCircle(cv, left + (right - left) * t, (r.top + r.bottom) * 0.5f, d / 2, knob);
}

static void Scrollbar(Canvas& cv, const RECT& track, const Scroller& s, int hotId, int which)
{
    if (s.content <= s.view || s.view <= 0) return;
    int th = track.bottom - track.top;
    int thumbH = std::max(S(40), (int)((long long)th * s.view / s.content));
    float maxS = (float)(s.content - s.view);
    int thumbY = track.top + (int)((th - thumbH) * (s.pos / maxS));
    RECT thumb = { track.left, thumbY, track.right, thumbY + thumbH };
    bool hot = Hovered(hotId) || g_drag == which + 1;
    FillRoundRect(cv, thumb, (track.right - track.left) * 0.5f, Mix(T.text, T.base, hot ? 0.55 : 0.78));
    RECT hit = thumb;
    InflateRect(&hit, S(4), 0);
    AddHot(hit, hotId, 0, false);
    g_dragScale[which] = (th - thumbH) > 0 ? maxS / (th - thumbH) : 1.0f;
}

static void KeyChip(Canvas& cv, int x, int y, const std::wstring& key, int& outW)
{
    int w = TextWidth(cv.dc, g_fTiny, key) + S(14);
    RECT r = { x, y, x + w, y + S(20) };
    FillRoundRect(cv, r, Sf(5), T.raised);
    Text(cv, key, r, g_fTiny, T.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    outW = w;
}

static bool SearchShown()
{
    return g_set.showSearch || GetFocus() == g_hSearch || GetWindowTextLengthW(g_hSearch) > 0;
}

static void UpdateSearchVisibility()
{
    ShowWindow(g_hSearch, SearchShown() && g_overlay == OV_NONE ? SW_SHOW : SW_HIDE);
    if (g_hMain) InvalidateRect(g_hMain, &g_rcTitle, FALSE);
}

// ===========================================================================
// Painting: title bar
// ===========================================================================

static void PaintTitleBar(Canvas& cv)
{
    FillRoundRect(cv, g_rcTitle, 0.0f, Mix(T.side, C_WHITE, g_set.theme == 0 ? 0.055 : 0.025),
                  255, T.side, 2);
    HLine(cv, g_rcTitle.left, g_rcTitle.right, g_rcTitle.bottom - 1,
          Mix(T.line, C_WHITE, g_set.theme == 0 ? 0.12 : 0.18));
    int logo = S(24);
    DrawLogo(cv, g_rail ? (g_rcSide.right - logo) / 2 : S(16), (S(TITLE_H) - logo) / 2, logo);
    if (!g_rail)
    {
        RECT t = { S(16) + logo + S(10), 0, g_rcSide.right, S(TITLE_H) };
        Text(cv, kAppTitle, t, g_fApp, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    // search field (can be hidden in settings; Ctrl+F still brings it up)
    bool focused = GetFocus() == g_hSearch;
    if (SearchShown())
    {
    if (focused)
    {
        RECT halo = g_rcSearch;
        InflateRect(&halo, S(3), S(3));
        FillRoundRect(cv, halo, Sf(12), Mix(A, T.side, 0.72));
    }
    FillRoundRect(cv, g_rcSearch, Sf(9), T.raised);
    if (focused) StrokeRoundRect(cv, g_rcSearch, Sf(9), 1.0f, A);
    GlyphSearch(cv, g_rcSearch.left + Sf(19), (g_rcSearch.top + g_rcSearch.bottom) * 0.5f, Sf(13), focused ? T.text : T.faint);
    if (!IsWindowVisible(g_hSearch) && GetWindowTextLengthW(g_hSearch) > 0)
    {
        RECT st = { g_rcSearch.left + S(36), g_rcSearch.top, g_rcSearch.right - S(62), g_rcSearch.bottom };
        Text(cv, GetText(g_hSearch), st, g_fBody, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    if (!focused && GetWindowTextLengthW(g_hSearch) == 0)
    {
        int kw = 0;
        KeyChip(cv, g_rcSearch.right - S(58), g_rcSearch.top + S(7), L"Ctrl+F", kw);
    }
    AddHot(g_rcSearch, H_SEARCHBOX, 0, false);
    }

    // caption buttons
    bool restore = IsZoomed(g_hMain) || g_fullscreen;
    RECT* rects[3] = { &g_rcMin, &g_rcMax, &g_rcClose };
    int codes[3] = { HTMINBUTTON, HTMAXBUTTON, HTCLOSE };
    for (int i = 0; i < 3; ++i)
    {
        bool hov = g_capHover == codes[i], prs = hov && g_capPressed == codes[i];
        if (hov)
            FillSolid(cv, *rects[i], i == 2 ? (prs ? RGB(0xC4, 0x2B, 0x1C) : RGB(0xE8, 0x11, 0x23))
                                            : Mix(T.side, C_WHITE, prs ? 0.14 : 0.08));
        COLORREF gc = hov ? (i == 2 ? C_WHITE : T.text) : T.muted;
        float cx = (rects[i]->left + rects[i]->right) * 0.5f, cy = (rects[i]->top + rects[i]->bottom) * 0.5f;
        float s = Sf(10);
        if (i == 0) Line(cv, cx - s / 2, cy, cx + s / 2, cy, Sf(1.1f), gc);
        else if (i == 2) GlyphClose(cv, cx, cy, s, gc, Sf(1.15f));
        else if (!restore)
        {
            RECT b = { (int)(cx - s / 2), (int)(cy - s / 2), (int)(cx + s / 2) + 1, (int)(cy + s / 2) + 1 };
            StrokeRoundRect(cv, b, Sf(1.5f), Sf(1.1f), gc);
        }
        else
        {
            float o = Sf(2.5f);
            RECT b = { (int)(cx - s / 2), (int)(cy - s / 2 + o), (int)(cx + s / 2 - o) + 1, (int)(cy + s / 2) + 1 };
            StrokeRoundRect(cv, b, Sf(1.5f), Sf(1.1f), gc);
            Line(cv, cx - s / 2 + o, cy - s / 2, cx + s / 2, cy - s / 2, Sf(1.1f), gc);
            Line(cv, cx + s / 2, cy - s / 2, cx + s / 2, cy + s / 2 - o, Sf(1.1f), gc);
        }
    }
}

// ===========================================================================
// Painting: sidebar
// ===========================================================================

static void NavIcon(Canvas& cv, int f, float cx, float cy, COLORREF c, COLORREF bg)
{
    float s = Sf(15);
    switch (f)
    {
    case F_ALL:      GlyphGrid(cv, cx, cy, s, c); break;
    case F_FAV:      GlyphStar(cv, cx, cy, s * 0.56f, c); break;
    case F_RECENT:   GlyphClock(cv, cx, cy, s, c); break;
    case F_UNPLAYED: GlyphSparkle(cv, cx, cy, s * 0.58f, c); break;
    case F_MISSING:  GlyphWarning(cv, cx, cy, s, c, bg); break;
    }
}

// Hot area that also covers the tooltip bubble to its right (so it repaints).
static RECT Tipped(const RECT& r)
{
    RECT v = { r.left, r.top - S(6), r.right + S(300), r.bottom + S(6) };
    return v;
}

static void SetTip(const RECT& anchor, const std::wstring& text)
{
    g_tipText = text;
    g_tipAnchor = anchor;
}

// Compact sidebar: icons only, with tooltips.
static void PaintRail(Canvas& cv)
{
    FillRoundRect(cv, g_rcSide, 0.0f, T.side, 255,
                  Mix(T.side, C_WHITE, g_set.theme == 0 ? 0.045 : 0.035), 2);
    int cx = (g_rcSide.left + g_rcSide.right) / 2;
    int y = g_rcSide.top + S(10);

    RECT add = { cx - S(22), y, cx + S(22), y + S(44) };
    bool hov = Hovered(H_ADD), prs = Pressed(H_ADD);
    AccentFill(cv, add, Sf(12), hov, prs);
    GlyphPlus(cv, (float)cx, (add.top + add.bottom) * 0.5f, Sf(14), A_INK);
    RECT vis = Tipped(add);
    AddHot(add, H_ADD, 0, true, &vis);
    if (hov) SetTip(add, L"Add game  (Ctrl+N)");
    y = add.bottom + S(16);
    HLine(cv, cx - S(16), cx + S(16), y, T.line);
    y += S(14);

    for (int f = 0; f < F_COUNT; ++f)
    {
        int count = f == F_ALL ? (int)g_games.size() : CountFilter(f);
        if (f == F_MISSING && count == 0) continue;
        RECT r = { cx - S(22), y, cx + S(22), y + S(44) };
        bool sel = g_set.filter == f, h = Hovered(H_NAV, f);
        COLORREF bg = sel ? Mix(A, T.side, 0.80) : h ? Mix(T.raised, T.side, 0.4) : T.side;
        if (sel || h) FillRoundRect(cv, r, Sf(12), bg);
        if (sel)
        {
            RECT bar = { g_rcSide.left, r.top + S(12), g_rcSide.left + S(3), r.bottom - S(12) };
            FillRoundRect(cv, bar, Sf(1.5f), A);
        }
        COLORREF ic = sel ? A : (f == F_MISSING ? C_RED : (h ? T.text : T.muted));
        NavIcon(cv, f, (float)cx, (r.top + r.bottom) * 0.5f, ic, bg);
        RECT v = Tipped(r);
        AddHot(r, H_NAV, f, true, &v);
        if (h) SetTip(r, std::wstring(kFilterNames[f]) + L"  |  " + ToWStr(count));
        y += S(50);
    }

    RECT set = { cx - S(22), g_rcSide.bottom - S(14) - S(44), cx + S(22), g_rcSide.bottom - S(14) };
    bool sh = Hovered(H_SETTINGS);
    COLORREF sbg = sh ? Mix(T.raised, T.side, 0.4) : T.side;
    if (sh) FillRoundRect(cv, set, Sf(12), sbg);
    GlyphGear(cv, (float)cx, (set.top + set.bottom) * 0.5f, Sf(17), sh ? T.text : T.muted, sbg);
    RECT sv = Tipped(set);
    AddHot(set, H_SETTINGS, 0, true, &sv);
    if (sh) SetTip(set, L"Settings  (Ctrl+,)");

    if (!g_running.empty())
    {
        const RunningGame& rg = g_running.back();
        const Game* g = GameByUid(rg.uid);
        if (g)
        {
            int tw = S(36), th = S(44);
            RECT t = { cx - tw / 2, set.top - S(16) - th, cx + tw / 2, set.top - S(16) };
            RECT ring = t;
            InflateRect(&ring, S(3), S(3));
            StrokeRoundRect(cv, ring, Sf(8), Sf(2), C_GREEN);
            DrawBitmap(cv, GetCover(*g, tw, th).img, t.left, t.top, Sf(5));
            RECT nv = Tipped(ring);
            AddHot(ring, H_NOWPLAYING, (int)rg.uid, true, &nv);
            if (Hovered(H_NOWPLAYING, (int)rg.uid))
                SetTip(ring, L"Now playing: " + g->name + L"  |  " + FormatDuration(Now() - rg.start));
        }
    }
}

static void PaintTip(Canvas& cv)
{
    if (g_tipText.empty() || g_overlay != OV_NONE) return;
    int w = TextWidth(cv.dc, g_fSmallSemi, g_tipText) + S(24), h = S(30);
    int x = g_tipAnchor.right + S(12), cy = (g_tipAnchor.top + g_tipAnchor.bottom) / 2;
    RECT r = { x, cy - h / 2, x + w, cy + h / 2 };
    DropShadow(cv, r, Sf(8), Sf(12), S(4), 150);
    FillRoundRect(cv, r, Sf(8), Mix(T.raised, C_WHITE, 0.05));
    StrokeRoundRect(cv, r, Sf(8), 1.0f, T.line);
    float arrow[6] = { (float)x + 1, cy - Sf(5), (float)x + 1, cy + Sf(5), (float)x - Sf(5), (float)cy };
    FillPolygon(cv, arrow, 3, Mix(T.raised, C_WHITE, 0.05));
    Text(cv, g_tipText, r, g_fSmallSemi, T.text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void PaintSidebar(Canvas& cv)
{
    if (g_rail) { PaintRail(cv); return; }
    FillSolid(cv, g_rcSide, T.side);
    int x0 = g_rcSide.left + S(14), x1 = g_rcSide.right - S(14);
    int y = g_rcSide.top + S(10);

    RECT add = { x0, y, x1, y + S(40) };
    bool hov = Hovered(H_ADD), prs = Pressed(H_ADD);
    AccentFill(cv, add, Sf(10), hov, prs);
    int tw = TextWidth(cv.dc, g_fButton, L"Add game");
    float gx = (add.left + add.right - tw) * 0.5f - Sf(12);
    GlyphPlus(cv, gx, (add.top + add.bottom) * 0.5f, Sf(11), A_INK);
    RECT at = { (int)(gx + Sf(12)), add.top, add.right, add.bottom };
    Text(cv, L"Add game", at, g_fButton, A_INK, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    AddHot(add, H_ADD);
    y = add.bottom + S(22);

    RECT lbl = { x0 + S(8), y, x1, y + S(16) };
    Text(cv, L"LIBRARY", lbl, g_fTiny, T.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    y += S(24);

    for (int f = 0; f < F_COUNT; ++f)
    {
        int count = f == F_ALL ? (int)g_games.size() : CountFilter(f);
        if (f == F_MISSING && count == 0) continue;
        RECT r = { x0, y, x1, y + S(38) };
        bool sel = g_set.filter == f, h = Hovered(H_NAV, f);
        if (sel) FillRoundRect(cv, r, Sf(9), Mix(A, T.side, 0.80));
        else if (h) FillRoundRect(cv, r, Sf(9), Mix(T.raised, T.side, 0.4));
        if (sel)
        {
            RECT bar = { r.left, r.top + S(10), r.left + S(3), r.bottom - S(10) };
            FillRoundRect(cv, bar, Sf(1.5f), A);
        }
        COLORREF ic = sel ? A : (f == F_MISSING ? C_RED : (h ? T.text : T.muted));
        NavIcon(cv, f, r.left + Sf(22), (r.top + r.bottom) * 0.5f, ic, sel ? Mix(A, T.side, 0.80) : T.side);
        RECT tr = { r.left + S(42), r.top, r.right - S(40), r.bottom };
        Text(cv, kFilterNames[f], tr, sel ? g_fBodySemi : g_fBody, sel || h ? T.text : T.muted,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        RECT cr = { r.right - S(44), r.top, r.right - S(12), r.bottom };
        Text(cv, ToWStr(count), cr, g_fSmall, sel ? T.text : T.faint, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        AddHot(r, H_NAV, f);
        y += S(40);
    }

    // bottom: now playing card + settings
    int by = g_rcSide.bottom - S(14);
    RECT set = { x0, by - S(38), x1, by };
    bool sh = Hovered(H_SETTINGS);
    if (sh) FillRoundRect(cv, set, Sf(9), Mix(T.raised, T.side, 0.4));
    GlyphGear(cv, set.left + Sf(22), (set.top + set.bottom) * 0.5f, Sf(15), sh ? T.text : T.muted,
              sh ? Mix(T.raised, T.side, 0.4) : T.side);
    RECT st = { set.left + S(42), set.top, set.right, set.bottom };
    Text(cv, L"Settings", st, g_fBody, sh ? T.text : T.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    int kw = 0;
    KeyChip(cv, set.right - S(56), set.top + S(9), L"Ctrl+,", kw);
    AddHot(set, H_SETTINGS);
    HLine(cv, x0, x1, set.top - S(10), T.line);

    if (!g_running.empty())
    {
        const RunningGame& rg = g_running.back();
        const Game* g = GameByUid(rg.uid);
        if (g)
        {
            RECT card = { x0, set.top - S(22) - S(70), x1, set.top - S(22) };
            bool ch = Hovered(H_NOWPLAYING);
            FillRoundRect(cv, card, Sf(12), ch ? Mix(T.card, C_WHITE, 0.04) : T.card);
            StrokeRoundRect(cv, card, Sf(12), 1.0f, Mix(C_GREEN, T.card, 0.6));
            const CoverEntry& ce = GetCover(*g, S(34), S(42));
            DrawBitmap(cv, ce.img, card.left + S(10), card.top + S(10), Sf(5));
            int tx = card.left + S(54);
            FillCircle(cv, tx + Sf(4), card.top + Sf(20), Sf(3.5f), C_GREEN);
            RECT l1 = { tx + S(12), card.top + S(11), card.right - S(8), card.top + S(29) };
            Text(cv, L"NOW PLAYING", l1, g_fTiny, C_GREEN, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            RECT l2 = { tx, card.top + S(29), card.right - S(10), card.top + S(47) };
            Text(cv, g->name, l2, g_fBodySemi, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            RECT l3 = { tx, card.top + S(46), card.right - S(10), card.top + S(62) };
            Text(cv, L"for " + FormatDuration(Now() - rg.start), l3, g_fSmall, T.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            AddHot(card, H_NOWPLAYING, (int)rg.uid);
        }
    }
}

// ===========================================================================
// Painting: library grid
// ===========================================================================

static void PaintCard(Canvas& cv, const GridGeom& G, const RECT& cover, const Game& g, const RECT& clip)
{
    bool sel = g.uid == g_selUid;
    int uid = (int)g.uid;
    bool hov = g_hoverData == uid && (g_hoverId == H_CARD || g_hoverId == H_CARD_PLAY || g_hoverId == H_CARD_FAV);
    bool ok = CanLaunch(g);
    bool running = IsRunning(g.uid);
    float rad = Sf(12);

    RECT c = cover;
    if (hov) OffsetRect(&c, 0, -S(3));
    DropShadow(cv, c, rad, Sf(hov ? 16 : 10), S(hov ? 9 : 5), hov ? 132 : 76);
    if (sel)
    {
        RECT ring = c;
        InflateRect(&ring, S(4), S(4));
        StrokeRoundRect(cv, ring, rad + S(4), Sf(1.7f), A);
    }
    const CoverEntry& ce = GetCover(g, G.cw, G.ch);
    DrawBitmap(cv, ce.img, c.left, c.top, rad, ok ? 0 : 70, ok ? 0.0f : 0.85f);

    // badges
    int bx = c.left + S(8);
    if (running || !ok)
    {
        std::wstring b = running ? L"PLAYING" : L"MISSING";
        int w = TextWidth(cv.dc, g_fTiny, b) + S(16);
        RECT br = { bx, c.top + S(8), bx + w, c.top + S(28) };
        FillRoundRect(cv, br, Sf(10), running ? C_GREEN : C_RED);
        Text(cv, b, br, g_fTiny, running ? RGB(0x05, 0x2E, 0x16) : C_WHITE, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    RECT favR = { c.right - S(36), c.top + S(8), c.right - S(8), c.top + S(36) };
    if (hov)
    {
        RECT fade = c;
        fade.top = c.top + (c.bottom - c.top) / 2;
        FadeRoundRect(cv, fade, rad, C_BLACK, 0, 190);
        FadeRoundRect(cv, c, rad, C_WHITE, 10, 10);
        if (ok)
        {
            int d = S(42);
            RECT pb = { c.left + S(10), c.bottom - S(10) - d, c.left + S(10) + d, c.bottom - S(10) };
            bool ph = Hovered(H_CARD_PLAY, uid);
            FillCircle(cv, (pb.left + pb.right) * 0.5f, (pb.top + pb.bottom) * 0.5f, d * 0.5f,
                       ph ? Mix(A, C_WHITE, 0.15) : A);
            GlyphPlay(cv, pb.left + d * 0.40f, (pb.top + pb.bottom) * 0.5f, d * 0.36f, A_INK);
            AddHotClipped(pb, clip, H_CARD_PLAY, uid, true, &cover);
        }
        bool fh = Hovered(H_CARD_FAV, uid);
        FillCircle(cv, (favR.left + favR.right) * 0.5f, (favR.top + favR.bottom) * 0.5f, S(14), C_BLACK, fh ? 200 : 140);
        GlyphStar(cv, (favR.left + favR.right) * 0.5f, (favR.top + favR.bottom) * 0.5f + Sf(0.5f), Sf(8),
                  g.favorite ? C_GOLD : (fh ? C_WHITE : Mix(C_WHITE, C_BLACK, 0.3)));
        AddHotClipped(favR, clip, H_CARD_FAV, uid, true, &cover);
    }
    else if (g.favorite)
    {
        FillCircle(cv, (favR.left + favR.right) * 0.5f, (favR.top + favR.bottom) * 0.5f, S(13), C_BLACK, 130);
        GlyphStar(cv, (favR.left + favR.right) * 0.5f, (favR.top + favR.bottom) * 0.5f + Sf(0.5f), Sf(7.5f), C_GOLD);
    }

    if (G.titleH > 0)
    {
        RECT nr = { cover.left, cover.bottom + S(10), cover.right, cover.bottom + S(30) };
        Text(cv, g.name, nr, g_fBodySemi, sel || hov ? T.text : Mix(T.text, T.base, 0.1),
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        std::wstring sub = running ? L"Playing now" : !ok ? L"Executable missing"
                         : g.lastPlayed > 0 ? FormatRelative(g.lastPlayed) : (!g.genre.empty() ? g.genre : L"Not played yet");
        RECT sr = { cover.left, cover.bottom + S(29), cover.right, cover.bottom + S(46) };
        Text(cv, sub, sr, g_fSmall, running ? C_GREEN : (!ok ? C_RED : T.faint),
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

static void PaintGrid(Canvas& cv)
{
    FillRoundRect(cv, g_rcGrid, 0.0f, T.base);
    GridGeom G = ComputeGrid();
    g_gridCols = G.cols;

    // header: title + count, size switch and sort
    bool searching = GetWindowTextLengthW(g_hSearch) > 0;
    std::wstring title = searching ? L"Search results" : kFilterNames[g_set.filter];
    int hy = g_rcGrid.top + (g_shortH ? S(14) : S(20));
    bool narrow = (g_rcGrid.right - g_rcGrid.left) < S(560);

    int right = g_rcGrid.right - S(24);

    // details panel toggle
    RECT pt = { right - S(34), hy + S(3), right, hy + S(33) };
    bool pon = PanelVisible(), ph = Hovered(H_PANEL_TOGGLE);
    FillRoundRect(cv, pt, Sf(9), pon ? Mix(A, T.base, 0.78) : (ph ? Mix(T.raised, C_WHITE, 0.06) : T.raised));
    {
        COLORREF ic = pon ? A : (ph ? T.text : T.muted);
        float cx = (pt.left + pt.right) * 0.5f, cy = (pt.top + pt.bottom) * 0.5f;
        RECT frame = { (int)(cx - Sf(8)), (int)(cy - Sf(6.5f)), (int)(cx + Sf(8)) + 1, (int)(cy + Sf(6.5f)) + 1 };
        StrokeRoundRect(cv, frame, Sf(2.5f), Sf(1.5f), ic);
        RECT side = { (int)(cx + Sf(2)), frame.top, frame.right, frame.bottom };
        if (pon) FillRoundRect(cv, side, Sf(2.5f), ic);
        else VLine(cv, (int)(cx + Sf(2)), frame.top + 1, frame.bottom - 1, ic);
    }
    AddHot(pt, H_PANEL_TOGGLE);
    right = pt.left - S(8);

    RECT seg = { right - S(102), hy + S(3), right, hy + S(33) };
    FillRoundRect(cv, seg, Sf(9), T.raised);
    for (int i = 0; i < 3; ++i)
    {
        RECT b = { seg.left + S(3) + i * S(32), seg.top + S(3), seg.left + S(3) + i * S(32) + S(32), seg.bottom - S(3) };
        bool on = g_set.coverSize == i, h = Hovered(H_SIZE, i);
        if (on) FillRoundRect(cv, b, Sf(7), T.card);
        else if (h) FillRoundRect(cv, b, Sf(7), Mix(T.raised, T.card, 0.5));
        COLORREF ic = on ? T.text : (h ? T.text : T.faint);
        float cx = (b.left + b.right) * 0.5f, cy = (b.top + b.bottom) * 0.5f;
        int n = 3 - i;   // 3x3, 2x2, 1x1 squares
        float s = Sf(13), g = Sf(1.6f), q = (s - g * (n - 1)) / n;
        for (int yy = 0; yy < n; ++yy)
            for (int xx = 0; xx < n; ++xx)
            {
                float qx = cx - s / 2 + xx * (q + g), qy = cy - s / 2 + yy * (q + g);
                RECT sq = { (int)std::floor(qx + 0.5f), (int)std::floor(qy + 0.5f), (int)std::floor(qx + q + 0.5f), (int)std::floor(qy + q + 0.5f) };
                FillRoundRect(cv, sq, Sf(n == 1 ? 2.5f : 1.2f), ic);
            }
        AddHot(b, H_SIZE, i);
    }
    std::wstring sortLabel = std::wstring(narrow ? L"" : L"Sort: ") +
                             (g_set.filter == F_RECENT ? kSortNames[SORT_RECENT] : kSortNames[g_set.sortMode]);
    int sw = TextWidth(cv.dc, g_fSmallSemi, sortLabel) + S(44);
    RECT sb = { seg.left - S(10) - sw, seg.top, seg.left - S(10), seg.bottom };
    bool sh = Hovered(H_SORT);
    FillRoundRect(cv, sb, Sf(9), sh ? Mix(T.raised, C_WHITE, 0.06) : T.raised);
    RECT sl = { sb.left + S(14), sb.top, sb.right - S(26), sb.bottom };
    Text(cv, sortLabel, sl, g_fSmallSemi, sh ? T.text : T.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    GlyphChevron(cv, sb.right - Sf(16), (sb.top + sb.bottom) * 0.5f + Sf(1), Sf(8), sh ? T.text : T.muted);
    AddHot(sb, H_SORT);

    // title + count take whatever room is left
    RECT tr = { g_rcGrid.left + (g_rail ? S(20) : S(28)), hy, sb.left - S(12), hy + S(36) };
    HFONT tf = narrow ? g_fH1 : g_fTitle;
    std::wstring count = ToWStr((long long)g_view.size());
    int countW = TextWidth(cv.dc, g_fH2, count) + S(10);
    RECT tt = tr;
    tt.right = std::max((int)tt.left, (int)tr.right - countW);
    Text(cv, title, tt, tf, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    int titleW = std::min(TextWidth(cv.dc, tf, title), (int)(tt.right - tt.left));
    RECT cr = { tr.left + titleW + S(10), tr.top + S(3), tr.right, tr.bottom };
    Text(cv, count, cr, g_fH2, T.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // grid viewport
    RECT clip = { g_rcGrid.left, G.view.top, g_rcGrid.right, g_rcGrid.bottom };
    g_gridScroll.content = G.contentH;
    g_gridScroll.view = clip.bottom - clip.top;
    float maxS = (float)std::max(0, g_gridScroll.content - g_gridScroll.view);
    if (g_gridScroll.target > maxS) g_gridScroll.target = maxS;
    if (g_gridScroll.pos > maxS) g_gridScroll.pos = maxS;
    AddHot(clip, H_GRID_BG, 0, false);

    if (g_view.empty())
    {
        int cx = (g_rcGrid.left + g_rcGrid.right) / 2, cy = (clip.top + clip.bottom) / 2 - S(30);
        if (g_games.empty())
        {
            int w = std::min(S(440), (int)(g_rcGrid.right - g_rcGrid.left) - S(56));
            RECT zone = { cx - w / 2, cy - S(150), cx + w / 2, cy + S(150) };
            FillRoundRect(cv, zone, Sf(18), Mix(T.card, T.base, 0.4));
            StrokeRoundRect(cv, zone, Sf(18), Sf(1.5f), T.line, 255, S(8));
            DrawLogo(cv, cx - S(30), zone.top + S(40), S(60));
            RECT t1 = { zone.left, zone.top + S(122), zone.right, zone.top + S(154) };
            Text(cv, L"Build your library", t1, g_fH1, T.text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            RECT t2 = { zone.left + S(30), zone.top + S(156), zone.right - S(30), zone.top + S(198) };
            Text(cv, L"Add a game by dropping its executable here or browsing for it. Cover artwork is generated automatically.",
                 t2, g_fBody, T.muted, DT_CENTER | DT_WORDBREAK);
            RECT b = { cx - S(96), zone.top + S(214), cx + S(96), zone.top + S(256) };
            Button(cv, b, L"Browse for a game", BS_ACCENT, H_EMPTY_ADD);
        }
        else
        {
            FillCircle(cv, (float)cx, (float)cy - Sf(40), Sf(34), T.card);
            GlyphSearch(cv, (float)cx, (float)cy - Sf(40), Sf(26), T.faint);
            RECT t1 = { g_rcGrid.left + S(20), cy + S(8), g_rcGrid.right - S(20), cy + S(38) };
            Text(cv, searching ? L"No games match your search" : L"Nothing here yet", t1, g_fH1, T.text,
                 DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            RECT t2 = { g_rcGrid.left + S(20), cy + S(40), g_rcGrid.right - S(20), cy + S(62) };
            Text(cv, searching ? L"Try another title, genre or developer." : L"Your games will appear here once they have been added to your library.",
                 t2, g_fBody, T.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            if (searching)
            {
                RECT b = { cx - S(70), cy + S(78), cx + S(70), cy + S(114) };
                Button(cv, b, L"Clear search", BS_SOFT, H_CLEAR_SEARCH);
            }
        }
        return;
    }

    cv.PushClip(clip);
    for (int i = 0; i < (int)g_view.size(); ++i)
    {
        RECT cover = CardCoverRect(G, i, g_gridScroll.pos);
        RECT cell = { cover.left - S(8), cover.top - S(8), cover.right + S(8), cover.bottom + G.titleH + S(4) };
        if (cell.bottom < clip.top || cell.top > clip.bottom) continue;
        const Game& g = g_games[g_view[i]];
        RECT hit = { cover.left, cover.top, cover.right, cover.bottom + G.titleH };
        AddHotClipped(hit, clip, H_CARD, (int)g.uid, true, &cell);

        // A hover change only dirties one card, but the whole scene is walked on every
        // paint. Cards that cannot touch the dirty rectangle are skipped entirely: no
        // cover lookup, no shadow, no text measuring. (Their hot region is registered
        // above.) The hovered card is always painted because painting it is what
        // registers its play/favourite button regions.
        bool hovered = g_hoverData == (int)g.uid &&
                       (g_hoverId == H_CARD || g_hoverId == H_CARD_PLAY || g_hoverId == H_CARD_FAV);
        if (!hovered)
        {
            RECT reach = cell;
            InflateRect(&reach, S(40), S(40));   // shadow blur + offset extend past the cell
            RECT touch;
            if (!IntersectRect(&touch, &reach, &cv.clip)) continue;
        }
        PaintCard(cv, G, cover, g, clip);
    }
    cv.PopClip();

    RECT track = { g_rcGrid.right - S(10), clip.top + S(6), g_rcGrid.right - S(4), clip.bottom - S(6) };
    Scrollbar(cv, track, g_gridScroll, H_GRID_THUMB, 0);
}

// ===========================================================================
// Painting: right panel (selected game, or library overview)
// ===========================================================================

static void StatTile(Canvas& cv, const RECT& r, const wchar_t* label, const std::wstring& value, COLORREF valueColor)
{
    FillRoundRect(cv, r, Sf(12), T.card);
    RECT lr = { r.left + S(14), r.top + S(12), r.right - S(8), r.top + S(28) };
    Text(cv, label, lr, g_fTiny, T.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    RECT vr = { r.left + S(14), r.top + S(30), r.right - S(8), r.bottom - S(10) };
    Text(cv, value, vr, g_fStat, valueColor, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

static void ActionTile(Canvas& cv, const RECT& r, int hotId, const wchar_t* label, int glyph, bool active, const RECT& clip,
                       bool showLabel)
{
    bool h = Hovered(hotId), p = Pressed(hotId);
    FillRoundRect(cv, r, Sf(12), p ? Mix(T.card, C_BLACK, 0.2) : h ? T.raised : T.card);
    float cx = (r.left + r.right) * 0.5f, cy = showLabel ? r.top + Sf(23) : (r.top + r.bottom) * 0.5f;
    COLORREF c = h ? T.text : T.muted;
    COLORREF bg = h ? T.raised : T.card;
    switch (glyph)
    {
    case 0: GlyphStar(cv, cx, cy, Sf(9), active ? C_GOLD : c); break;
    case 1: GlyphPencil(cv, cx, cy, Sf(17), c); break;
    case 2: GlyphFolder(cv, cx, cy, Sf(17), c); break;
    case 3: GlyphImage(cv, cx, cy, Sf(17), c); break;
    case 4: GlyphDots(cv, cx, cy, c); break;
    }
    (void)bg;
    if (showLabel)
    {
        RECT lr = { r.left, r.bottom - S(26), r.right, r.bottom - S(8) };
        Text(cv, label, lr, g_fTiny, h ? T.text : T.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    AddHotClipped(r, clip, hotId);
}

static void SectionLabel(Canvas& cv, int x, int y, int x1, const wchar_t* text)
{
    RECT r = { x, y, x1, y + S(16) };
    Text(cv, text, r, g_fTiny, T.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}

static int PaintGamePanel(Canvas& cv, const Game& g, int top, const RECT& clip)
{
    int x0 = g_rcPanel.left + S(24), x1 = g_rcPanel.right - S(24), y = top;
    bool ok = CanLaunch(g), running = IsRunning(g.uid);
    bool slim = (g_rcPanel.right - g_rcPanel.left) < S(330);
    int cw = slim ? S(168) : S(200), ch = slim ? S(207) : S(247);
    const CoverEntry& ce = GetCover(g, cw, ch);

    RECT back = { g_rcPanel.left, top - S(24), g_rcPanel.right, top + S(380) };
    DrawBackdrop(cv, ce.tiny, back, T.side);

    RECT cover = { (g_rcPanel.left + g_rcPanel.right - cw) / 2, y + S(8), 0, 0 };
    cover.right = cover.left + cw;
    cover.bottom = cover.top + ch;
    DropShadow(cv, cover, Sf(12), Sf(26), S(12), 170);
    DrawBitmap(cv, ce.img, cover.left, cover.top, Sf(12), ok ? 0 : 60, ok ? 0.0f : 0.8f);
    if (Hovered(H_P_COVER))
    {
        FadeRoundRect(cv, cover, Sf(12), C_BLACK, 120, 170);
        GlyphImage(cv, (cover.left + cover.right) * 0.5f, (cover.top + cover.bottom) * 0.5f - Sf(12), Sf(26), C_WHITE);
        RECT lr = { cover.left, (cover.top + cover.bottom) / 2 + S(10), cover.right, (cover.top + cover.bottom) / 2 + S(32) };
        Text(cv, L"Change cover", lr, g_fSmallSemi, C_WHITE, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    AddHotClipped(cover, clip, H_P_COVER);
    y = cover.bottom + S(20);

    int nh = std::min(S(64), TextHeight(cv.dc, g_fH1, g.name, x1 - x0, DT_CENTER | DT_WORDBREAK));
    RECT nr = { x0, y, x1, y + nh };
    Text(cv, g.name, nr, g_fH1, T.text, DT_CENTER | DT_WORDBREAK | DT_END_ELLIPSIS);
    y += nh + S(4);
    std::wstring meta = g.developer;
    if (!g.genre.empty()) meta += (meta.empty() ? L"" : L"  |  ") + g.genre;
    if (meta.empty()) meta = IsUri(g.exe) ? L"Link" : FileNameOf(g.exe);
    RECT mr = { x0, y, x1, y + S(20) };
    Text(cv, meta, mr, g_fSmall, T.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    y += S(34);

    // play button
    RECT play = { x0, y, x1, y + S(50) };
    if (running)
    {
        FillRoundRect(cv, play, Sf(12), Mix(C_GREEN, T.side, 0.78));
        StrokeRoundRect(cv, play, Sf(12), 1.0f, Mix(C_GREEN, T.side, 0.4));
        FillCircle(cv, play.left + Sf(26), (play.top + play.bottom) * 0.5f, Sf(5), C_GREEN);
        std::wstring t = L"Playing  |  " + FormatDuration(Now() - RunningSince(g.uid));
        Text(cv, t, play, g_fButton, C_GREEN, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    else
    {
        bool h = ok && Hovered(H_P_PLAY), p = ok && Pressed(H_P_PLAY);
        FillRoundRect(cv, play, Sf(12), !ok ? T.raised : p ? Mix(A, C_BLACK, 0.2) : h ? Mix(A, C_WHITE, 0.12) : A);
        std::wstring t = ok ? L"Play" : L"Executable missing";
        int tw = TextWidth(cv.dc, g_fButton, t);
        float gx = (play.left + play.right - tw) * 0.5f - (ok ? Sf(12) : 0);
        if (ok) GlyphPlay(cv, gx - Sf(2), (play.top + play.bottom) * 0.5f, Sf(13), A_INK);
        RECT pt = { (int)(gx + (ok ? Sf(14) : 0)), play.top, play.right, play.bottom };
        Text(cv, t, pt, g_fButton, ok ? A_INK : T.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        if (ok) AddHotClipped(play, clip, H_P_PLAY);
    }
    y = play.bottom + S(12);

    // action tiles
    int gap = S(8), tw = ((x1 - x0) - 4 * gap) / 5;
    const wchar_t* labels[5] = { g.favorite ? L"Starred" : L"Favorite", L"Edit", L"Folder", L"Cover", L"More" };
    int hotIds[5] = { H_P_FAV, H_P_EDIT, H_P_FOLDER, H_P_SETCOVER, H_P_MORE };
    bool showLabels = tw >= S(54);
    int tileH = showLabels ? S(64) : S(46);
    for (int i = 0; i < 5; ++i)
    {
        RECT r = { x0 + i * (tw + gap), y, x0 + i * (tw + gap) + tw, y + tileH };
        ActionTile(cv, r, hotIds[i], labels[i], i, i == 0 && g.favorite, clip, showLabels);
    }
    y += tileH + S(24);

    // stats
    SectionLabel(cv, x0, y, x1, L"STATS");
    y += S(22);
    int sw = ((x1 - x0) - S(10)) / 2;
    RECT s1 = { x0, y, x0 + sw, y + S(66) }, s2 = { x1 - sw, y, x1, y + S(66) };
    StatTile(cv, s1, L"PLAY TIME", FormatDuration(g.playSeconds), T.text);
    StatTile(cv, s2, L"SESSIONS", ToWStr(g.playCount), T.text);
    y += S(76);
    RECT s3 = { x0, y, x0 + sw, y + S(66) }, s4 = { x1 - sw, y, x1, y + S(66) };
    StatTile(cv, s3, L"LAST PLAYED", FormatRelative(g.lastPlayed), T.text);
    StatTile(cv, s4, L"ADDED", g.added > 0 ? FormatDate(g.added) : L"Unknown", T.text);
    y += S(66) + S(24);

    // launch settings
    SectionLabel(cv, x0, y, x1, L"LAUNCH SETTINGS");
    y += S(22);
    struct Row { const wchar_t* label; std::wstring value; bool warn; };
    Row rows[3] = {
        { L"Executable", g.exe, !ok },
        { L"Arguments", g.args.empty() ? std::wstring(L"None") : g.args, false },
        { L"Start in", g.workDir.empty() ? DirOf(g.exe) + L"  (exe folder)" : g.workDir, false },
    };
    RECT box = { x0, y, x1, y + 3 * S(50) + S(8) };
    FillRoundRect(cv, box, Sf(12), T.card);
    for (int i = 0; i < 3; ++i)
    {
        int ry = box.top + S(8) + i * S(50);
        if (i) HLine(cv, box.left + S(14), box.right - S(14), ry, T.line);
        RECT lr = { box.left + S(14), ry + S(7), box.right - S(14), ry + S(23) };
        Text(cv, rows[i].label, lr, g_fTiny, T.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        RECT vr = { box.left + S(14), ry + S(24), box.right - S(14), ry + S(44) };
        Text(cv, rows[i].value, vr, g_fSmall, rows[i].warn ? C_RED : T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);
    }
    y = box.bottom + S(24);

    // notes
    SectionLabel(cv, x0, y, x1, L"NOTES");
    y += S(22);
    std::wstring notes = g.notes.empty() ? L"No notes have been added. Edit this game to include helpful details, controls or mod information."
                                         : NormalizeNewlines(g.notes, true);
    int th = TextHeight(cv.dc, g_fSmall, notes, x1 - x0 - S(28), DT_WORDBREAK | DT_EDITCONTROL);
    RECT nb = { x0, y, x1, y + th + S(28) };
    FillRoundRect(cv, nb, Sf(12), T.card);
    RECT nt = { nb.left + S(14), nb.top + S(14), nb.right - S(14), nb.bottom - S(14) };
    Text(cv, notes, nt, g_fSmall, g.notes.empty() ? T.faint : T.text, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_EDITCONTROL);
    y = nb.bottom + S(28);
    return y - top;
}

static int PaintOverviewPanel(Canvas& cv, int top, const RECT& clip)
{
    int x0 = g_rcPanel.left + S(24), x1 = g_rcPanel.right - S(24), y = top + S(8);
    RECT t = { x0, y, x1, y + S(30) };
    Text(cv, L"Your library", t, g_fH1, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    y += S(30);
    RECT st = { x0, y, x1, y + S(20) };
    Text(cv, g_games.empty() ? L"Add a game to begin building your library." : L"Select a game to view its details and launch options.", st, g_fSmall, T.muted,
         DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    y += S(36);

    long long total = 0, sessions = 0;
    for (size_t i = 0; i < g_games.size(); ++i) { total += g_games[i].playSeconds; sessions += g_games[i].playCount; }
    int sw = ((x1 - x0) - S(10)) / 2;
    RECT s1 = { x0, y, x0 + sw, y + S(66) }, s2 = { x1 - sw, y, x1, y + S(66) };
    StatTile(cv, s1, L"GAMES", ToWStr((long long)g_games.size()), T.text);
    StatTile(cv, s2, L"FAVORITES", ToWStr(CountFilter(F_FAV)), T.text);
    y += S(76);
    RECT s3 = { x0, y, x0 + sw, y + S(66) }, s4 = { x1 - sw, y, x1, y + S(66) };
    StatTile(cv, s3, L"TOTAL PLAY TIME", FormatDuration(total), T.text);
    StatTile(cv, s4, L"SESSIONS", ToWStr(sessions), T.text);
    y += S(66) + S(26);

    SectionLabel(cv, x0, y, x1, L"RECENTLY PLAYED");
    y += S(24);
    std::vector<int> recent;
    for (int i = 0; i < (int)g_games.size(); ++i) if (g_games[i].lastPlayed > 0) recent.push_back(i);
    std::sort(recent.begin(), recent.end(), [](int a, int b) { return g_games[a].lastPlayed > g_games[b].lastPlayed; });
    if (recent.empty())
    {
        RECT r = { x0, y, x1, y + S(20) };
        Text(cv, L"No recent activity to display.", r, g_fSmall, T.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        y += S(30);
    }
    for (size_t k = 0; k < recent.size() && k < 5; ++k)
    {
        const Game& g = g_games[recent[k]];
        RECT row = { x0 - S(8), y, x1 + S(8), y + S(62) };
        if (Hovered(H_P_RECENT, (int)g.uid)) FillRoundRect(cv, row, Sf(10), T.card);
        const CoverEntry& ce = GetCover(g, S(36), S(44));
        DrawBitmap(cv, ce.img, x0, y + S(9), Sf(5));
        RECT nr = { x0 + S(50), y + S(12), x1, y + S(32) };
        Text(cv, g.name, nr, g_fBodySemi, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        RECT dr = { x0 + S(50), y + S(32), x1, y + S(50) };
        Text(cv, FormatRelative(g.lastPlayed) + L"  |  " + FormatDuration(g.playSeconds), dr, g_fSmall, T.muted,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        AddHotClipped(row, clip, H_P_RECENT, (int)g.uid);
        y += S(64);
    }
    y += S(18);

    SectionLabel(cv, x0, y, x1, L"SHORTCUTS");
    y += S(24);
    const wchar_t* keys[][2] = { { L"Ctrl+F", L"Search" }, { L"Ctrl+N", L"Add a game" }, { L"Enter", L"Play selected" },
                                 { L"F2", L"Edit details" }, { L"F", L"Toggle favorite" }, { L"Del", L"Remove" },
                                 { L"F11", L"Fullscreen" }, { L"Ctrl+I", L"Show/hide this panel" }, { L"Ctrl+,", L"Settings" } };
    for (int i = 0; i < 9; ++i)
    {
        int kw = 0;
        KeyChip(cv, x0, y + S(2), keys[i][0], kw);
        RECT r = { x0 + S(70), y, x1, y + S(24) };
        Text(cv, keys[i][1], r, g_fSmall, T.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        y += S(28);
    }
    return y + S(24) - top;
}

static void PaintPanel(Canvas& cv)
{
    if (g_rcPanel.right <= g_rcPanel.left) { g_panelScroll.content = g_panelScroll.view = 0; return; }
    FillSolid(cv, g_rcPanel, T.side);
    VLine(cv, g_rcPanel.left, g_rcPanel.top, g_rcPanel.bottom, Mix(T.line, T.side, 0.4));
    RECT clip = { g_rcPanel.left + 1, g_rcPanel.top, g_rcPanel.right, g_rcPanel.bottom };
    cv.PushClip(clip);
    int top = g_rcPanel.top + S(24) - (int)g_panelScroll.pos;
    const Game* g = GameByUid(g_selUid);
    int h = g ? PaintGamePanel(cv, *g, top, clip) : PaintOverviewPanel(cv, top, clip);
    cv.PopClip();

    // close button (top-right, stays put while the panel scrolls)
    RECT x = { g_rcPanel.right - S(46), g_rcPanel.top + S(12), g_rcPanel.right - S(14), g_rcPanel.top + S(44) };
    bool xh = Hovered(H_PANEL_CLOSE);
    FillCircle(cv, (x.left + x.right) * 0.5f, (x.top + x.bottom) * 0.5f, S(16), xh ? T.raised : C_BLACK, xh ? 255 : 90);
    GlyphClose(cv, (x.left + x.right) * 0.5f, (x.top + x.bottom) * 0.5f, Sf(10), xh ? T.text : Mix(T.text, T.side, 0.25), Sf(1.6f));
    AddHot(x, H_PANEL_CLOSE);

    g_panelScroll.content = h + S(24);
    g_panelScroll.view = g_rcPanel.bottom - g_rcPanel.top;
    RECT track = { g_rcPanel.right - S(8), g_rcPanel.top + S(6), g_rcPanel.right - S(3), g_rcPanel.bottom - S(6) };
    Scrollbar(cv, track, g_panelScroll, H_PANEL_THUMB, 1);
}

// ===========================================================================
// Painting: toast and modal sheets
// ===========================================================================

static void PaintToast(Canvas& cv)
{
    if (g_toast.empty()) return;
    int tw = TextWidth(cv.dc, g_fBodySemi, g_toast);
    int available = (int)(g_rcGrid.right - g_rcGrid.left) - S(40);
    int w = std::min(tw + S(g_toastError ? 100 : 68), available);
    int h = S(g_toastError ? 52 : 46);
    int cx = (g_rcGrid.left + g_rcGrid.right) / 2;
    RECT r = { cx - w / 2, g_rcGrid.bottom - S(28) - h, cx + w / 2, g_rcGrid.bottom - S(28) };
    float radius = h * 0.5f;
    DropShadow(cv, r, radius, Sf(20), S(8), 160);
    COLORREF surface = g_toastError ? Mix(T.raised, C_RED, 0.075) : Mix(T.raised, C_WHITE, 0.04);
    COLORREF outline = g_toastError ? Mix(T.line, C_RED, 0.30) : Mix(T.line, C_WHITE, 0.08);
    FillRoundRect(cv, r, radius, surface);
    StrokeRoundRect(cv, r, radius, 1.0f, outline);

    float icy = (r.top + r.bottom) * 0.5f;
    if (!g_toastError)
    {
        float icx = r.left + Sf(26);
        FillCircle(cv, icx, icy, Sf(10), A);
        GlyphCheck(cv, icx, icy, Sf(10), A_INK);
        RECT tr = { r.left + S(44), r.top + S(2), r.right - S(24), r.bottom - S(2) };
        Text(cv, g_toast, tr, g_fBodySemi, T.text,
             DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    else
    {
        // Error messages have no leading icon, so their visual centre is the
        // exact centre of the toast rather than the centre of a shifted text area.
        RECT tr = { r.left + S(18), r.top + S(2), r.right - S(18), r.bottom - S(2) };
        Text(cv, g_toast, tr, g_fBodySemi, T.text,
             DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

static RECT SheetRect(int w, int h)
{
    RECT c;
    GetClientRect(g_hMain, &c);
    float p = g_overlayProgress;
    if (p < 0.0f) p = 0.0f;
    if (p > 1.0f) p = 1.0f;
    // Keep every setting control at its final size; only the complete sheet
    // eases upward a few pixels while its contents fade in.
    float inv = 1.0f - p;
    float ease = 1.0f - inv * inv * inv;
    h = std::min(h, (int)(c.bottom - c.top) - S(40));
    int cx = (c.left + c.right) / 2;
    int cy = (c.top + c.bottom) / 2 + (int)((1.0f - ease) * S(8));
    RECT r = { cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2 };
    return r;
}

static void Sheet(Canvas& cv, const RECT& r)
{
    DropShadow(cv, r, Sf(16), Sf(34), S(14), 150);
    FillRoundRect(cv, r, Sf(18), Mix(T.card, C_BLACK, 0.08));
}

static void PaintSettings(Canvas& cv)
{
    // Compact variant for short windows (e.g. 800x600 screens): tighter spacing, no descriptions.
    const bool c = g_shortH;
    const int labelGap = c ? S(14) : S(19), sectionGap = c ? S(6) : S(12);
    RECT cl;
    GetClientRect(g_hMain, &cl);
    RECT r = SheetRect(std::min(S(700), (int)(cl.right - cl.left) - S(24)), c ? S(680) : S(940));
    Sheet(cv, r);
    AddHot(r, H_OV_PANEL, 0, false);
    int pad = c ? S(24) : S(34);
    int x0 = r.left + pad, x1 = r.right - pad, y = r.top + (c ? S(18) : S(26));

    RECT t = { x0, y, x1, y + S(30) };
    Text(cv, L"Settings", t, g_fH1, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    RECT close = { r.right - S(52), y - S(2), r.right - S(18), y + S(32) };
    if (Hovered(H_OV_CLOSE)) FillRoundRect(cv, close, Sf(9), T.raised);
    GlyphClose(cv, (close.left + close.right) * 0.5f, (close.top + close.bottom) * 0.5f, Sf(11), T.muted, Sf(1.6f));
    AddHot(close, H_OV_CLOSE);
    y += c ? S(36) : S(46);

    // accent colour
    SectionLabel(cv, x0, y, x1, L"ACCENT COLOUR");
    y += labelGap;
    float step = (x1 - x0) / 9.0f;
    float sr = c ? Sf(12) : Sf(14);
    for (int i = 0; i < ACCENT_COUNT; ++i)
    {
        float cx = x0 + step * (i + 0.5f), cy = y + sr + Sf(3);
        bool sel = g_set.accent == i, h = Hovered(H_SET_ACCENT, i);
        if (sel || h) Ring(cv, cx, cy, sr + Sf(5), Sf(2), sel ? kAccents[i].color : T.line);
        FillCircle(cv, cx, cy, sr, kAccents[i].color);
        if (sel) GlyphCheck(cv, cx, cy, Sf(11), A_INK);
        RECT hit = { (int)(cx - sr - Sf(6)), (int)(cy - sr - Sf(6)), (int)(cx + sr + Sf(6)), (int)(cy + sr + Sf(6)) };
        AddHot(hit, H_SET_ACCENT, i);
    }
    {
        bool sel = g_set.accent == ACCENT_COUNT, h = Hovered(H_SET_ACCENT, ACCENT_COUNT);
        float cx = x0 + step * (ACCENT_COUNT + 0.5f), cy = y + sr + Sf(3);
        if (sel || h) Ring(cv, cx, cy, sr + Sf(5), Sf(2), sel ? A : T.line);
        FillCircle(cv, cx, cy, sr, FromDw((DWORD)g_set.customAccent));
        if (sel) GlyphCheck(cv, cx, cy, Sf(10), A_INK);
        RECT hit = { (int)(cx - sr - Sf(6)), (int)(cy - sr - Sf(6)), (int)(cx + sr + Sf(6)), (int)(cy + sr + Sf(6)) };
        AddHot(hit, H_SET_ACCENT, ACCENT_COUNT);
    }
    y += (int)(2 * sr) + S(5) + (c ? S(8) : S(11));

    // custom hue selector
    g_accentSlider.left = x0;
    g_accentSlider.right = x1;
    g_accentSlider.top = y;
    g_accentSlider.bottom = y + S(18);
    int hueWidth = g_accentSlider.right - g_accentSlider.left;
    float trackCy = (g_accentSlider.top + g_accentSlider.bottom) * 0.5f;
    float trackRadius = (g_accentSlider.bottom - g_accentSlider.top) * 0.5f;
    int capInset = (int)(trackRadius + 0.5f);
    int innerLeft = g_accentSlider.left + capInset;
    int innerRight = g_accentSlider.right - capInset;
    const int hueSteps = 180;
    int innerWidth = innerRight - innerLeft;
    // Keep square spectrum segments inside the end caps so the outer silhouette
    // is genuinely pill-shaped rather than being covered by circles afterward.
    for (int k = 0; k < hueSteps; ++k)
    {
        int segLeft = innerLeft + innerWidth * k / hueSteps;
        int segRight = innerLeft + innerWidth * (k + 1) / hueSteps + 1;
        RECT hr = { segLeft, g_accentSlider.top, segRight, g_accentSlider.bottom };
        double hueAt = 360.0 * (segLeft - g_accentSlider.left) / (double)hueWidth;
        FillSolid(cv, hr, HueColor(hueAt));
    }
    FillCircle(cv, (float)innerLeft, trackCy, trackRadius,
               HueColor(360.0 * capInset / (double)hueWidth));
    FillCircle(cv, (float)innerRight, trackCy, trackRadius,
               HueColor(360.0 * (hueWidth - capInset) / (double)hueWidth));
    COLORREF cc = FromDw((DWORD)g_set.customAccent);
    double hue = HueFromColor(cc);
    int markerOffset = (int)((g_accentSlider.right - g_accentSlider.left) * hue / 360.0 + 0.5);
    int markerX = g_accentSlider.left + ClampI(markerOffset, 0, g_accentSlider.right - g_accentSlider.left - 1);
    float markerY = (g_accentSlider.top + g_accentSlider.bottom) * 0.5f;
    FillCircle(cv, (float)markerX, markerY, Sf(10), Mix(T.base, C_BLACK, 0.35));
    FillCircle(cv, (float)markerX, markerY, Sf(8), C_WHITE);
    FillCircle(cv, (float)markerX, markerY, Sf(5), cc);
    RECT hueHit = { x0, y - S(7), x1, y + S(25) };
    AddHot(hueHit, H_SET_HUE);
    y += (c ? S(22) : S(29)) + sectionGap;

    SectionLabel(cv, x0, y, x1, L"APPEARANCE");
    y += labelGap;
    {
        RECT seg = { x0, y, x1, y + S(42) };
        FillRoundRect(cv, seg, Sf(11), T.raised);
        int half = (seg.right - seg.left - S(8)) / 2;
        for (int i = 0; i < 2; ++i) {
            RECT b = { seg.left + S(4) + i * half, seg.top + S(4),
                       seg.left + S(4) + (i + 1) * half, seg.bottom - S(4) };
            bool selected = g_set.theme == i, hot = Hovered(H_SET_THEME, i);
            if (selected) AccentFill(cv, b, Sf(8));
            else if (hot) FillRoundRect(cv, b, Sf(8), Mix(T.raised, C_WHITE, 0.07));
            Text(cv, i == 0 ? L"Midnight" : L"Light", b, g_fBodySemi,
                 selected ? A_INK : T.text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            AddHot(b, H_SET_THEME, i);
        }
    }
    y += S(42) + sectionGap;

    // cover size  |  details panel  (side by side)
    int halfW = ((x1 - x0) - S(16)) / 2;
    int segH = c ? S(34) : S(38);
    for (int part = 0; part < 2; ++part)
    {
        int sx0 = x0 + part * (halfW + S(16)), sx1 = sx0 + halfW;
        SectionLabel(cv, sx0, y, sx1, part == 0 ? L"COVER SIZE" : L"DETAILS PANEL");
        RECT seg = { sx0, y + labelGap, sx1, y + labelGap + segH };
        FillRoundRect(cv, seg, Sf(10), T.raised);
        int segW = (seg.right - seg.left - S(8)) / 3;
        for (int i = 0; i < 3; ++i)
        {
            RECT b = { seg.left + S(4) + i * segW, seg.top + S(4), seg.left + S(4) + (i + 1) * segW, seg.bottom - S(4) };
            int hotId = part == 0 ? H_SET_SIZE : H_SET_PANEL;
            bool sel = (part == 0 ? g_set.coverSize : g_set.panelMode) == i, h = Hovered(hotId, i);
            if (sel) AccentFill(cv, b, Sf(8));
            else if (h) FillRoundRect(cv, b, Sf(8), Mix(T.raised, C_WHITE, 0.06));
            Text(cv, part == 0 ? kCoverSizeNames[i] : kPanelModeNames[i], b, g_fSmallSemi,
                 sel ? A_INK : (h ? T.text : T.muted), DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            AddHot(b, hotId, i);
        }
    }
    y += labelGap + segH + sectionGap;

    // toggles
    SectionLabel(cv, x0, y, x1, L"BEHAVIOUR");
    y += c ? S(14) : S(18);
    int rowH = c ? S(25) : S(46);
    const wchar_t* names[4] = { L"Show titles under covers", L"Minimize while playing", L"Confirm before removing", L"Show search bar" };
    const wchar_t* descs[4] = { L"Display each game's title and last-played date beneath its cover",
                                L"Minimise Mitto when a game launches and restore it when the game closes",
                                L"Request confirmation before removing a game from your library",
                                L"Display the title-bar search field. Ctrl+F remains available when hidden" };
    bool vals[4] = { BehaviourToggleValue(0), BehaviourToggleValue(1), BehaviourToggleValue(2), BehaviourToggleValue(3) };
    for (int i = 0; i < 4; ++i)
    {
        RECT row = { x0 - S(10), y, x1 + S(10), y + rowH };
        bool h = Hovered(H_SET_TOGGLE, i);
        if (h) FillRoundRect(cv, row, Sf(10), Mix(T.raised, T.card, 0.5));
        if (c)
        {
            RECT nr = { x0, y, x1 - S(60), y + rowH };
            Text(cv, names[i], nr, g_fBodySemi, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        else
        {
            RECT nr = { x0, y + S(9), x1 - S(60), y + S(29) };
            Text(cv, names[i], nr, g_fBodySemi, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            RECT dr = { x0, y + S(29), x1 - S(60), y + S(47) };
            Text(cv, descs[i], dr, g_fSmall, T.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        RECT tg = { x1 - S(44), y + (rowH - S(22)) / 2, x1, y + (rowH - S(22)) / 2 + S(22) };
        Toggle(cv, tg, vals[i], h, i);
        AddHot(row, H_SET_TOGGLE, i);
        y += rowH + (c ? 0 : S(2));
    }

    // footer
    int fb = c ? S(12) : S(24), fh = c ? S(34) : S(40);
    RECT reset = { x0 - S(10), r.bottom - fb - fh, x0 + S(150), r.bottom - fb };
    Button(cv, reset, L"Reset to defaults", BS_GHOST, H_SET_RESET, 0, g_fSmallSemi);
    RECT done = { x1 - S(120), reset.top, x1, reset.bottom };
    Button(cv, done, L"Done", BS_ACCENT, H_SET_DONE);
}

static void PaintConfirm(Canvas& cv)
{
    const Game* g = GameByUid(g_confirmUid);
    if (!g) return;
    RECT r = SheetRect(S(440), S(190));
    Sheet(cv, r);
    AddHot(r, H_OV_PANEL, 0, false);
    int x0 = r.left + S(28), x1 = r.right - S(28);
    FillCircle(cv, x0 + Sf(20), r.top + Sf(48), Sf(20), Mix(C_RED, T.card, 0.8));
    GlyphWarning(cv, x0 + Sf(20), r.top + Sf(47), Sf(17), C_RED, Mix(C_RED, T.card, 0.8));
    RECT t = { x0 + S(54), r.top + S(30), x1, r.top + S(58) };
    Text(cv, L"Remove \"" + g->name + L"\"?", t, g_fH2, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    RECT d = { x0 + S(54), r.top + S(60), x1, r.top + S(120) };
    Text(cv, L"This removes the entry from your Mitto library only. The game and its files will remain installed.",
         d, g_fSmall, T.muted, DT_LEFT | DT_WORDBREAK);
    RECT ok = { x1 - S(110), r.bottom - S(24) - S(40), x1, r.bottom - S(24) };
    RECT cancel = { ok.left - S(10) - S(100), ok.top, ok.left - S(10), ok.bottom };
    Button(cv, cancel, L"Cancel", BS_SOFT, H_CONF_CANCEL);
    Button(cv, ok, L"Remove", BS_DANGER, H_CONF_OK);
}

static void PaintScene(Canvas& cv)
{
    g_hots.clear();
    g_tipText.clear();
    PaintTitleBar(cv);
    PaintSidebar(cv);
    PaintGrid(cv);
    PaintPanel(cv);
    PaintToast(cv);
    PaintTip(cv);
    if (g_themeFade > 0) {
        RECT all; GetClientRect(g_hMain, &all);
        Shade(cv, all, g_set.theme == 0 ? C_WHITE : C_BLACK, g_themeFade / 5);
    }
    if (g_modalShade)
    {
        RECT all;
        GetClientRect(g_hMain, &all);
        Shade(cv, all, C_BLACK, 118);
    }
    if (g_overlay == OV_SETTINGS)
    {
        // Keep the launcher as the real backdrop. Shade it first, then draw
        // only the floating Settings sheet above it; do not composite a
        // full-window settings frame over the launcher.
        RECT all;
        GetClientRect(g_hMain, &all);
        float overlayInv = 1.0f - g_overlayProgress;
        float overlayEase = 1.0f - overlayInv * overlayInv * overlayInv;
        // Dim the launcher immediately, just like Add Game. Only the sheet
        // itself needs animation; fading the whole backdrop forces full-window
        // repainting on every animation tick.
        Shade(cv, all, C_BLACK, 118);
        g_hots.clear();
        g_tipText.clear();
        AddHot(all, H_OV_BG, 0, false);

        // Render the Settings sheet on every frame, exactly like the
        // Add/Edit panel. The entrance uses the same time-based fade/pop;
        // no retained bitmap cache or stale control image is involved.
        RECT client;
        GetClientRect(g_hMain, &client);
        const bool compact = g_shortH;
        int sheetW = std::min(S(700), (int)(client.right - client.left) - S(24));
        int sheetH = compact ? S(680) : S(940);
        RECT panel = SheetRect(sheetW, sheetH);
        RECT paintRect = {
            std::max<LONG>(client.left, (LONG)panel.left - (LONG)S(56)),
            std::max<LONG>(client.top, (LONG)panel.top - (LONG)S(56)),
            std::min<LONG>(client.right, (LONG)panel.right + (LONG)S(56)),
            std::min<LONG>(client.bottom, (LONG)panel.bottom + (LONG)S(56))
        };
        // Once the entrance animation has finished the sheet is fully opaque, so there is
        // nothing to composite: paint it straight onto the frame, clipped to the sheet's
        // area. This avoids allocating a sheet-sized canvas (a 700x940 DIB, copied from the
        // frame and blitted back) on every hover, toggle and scroll over the open sheet.
        if (g_overlayProgress >= 1.0f)
        {
            cv.PushClip(paintRect);
            PaintSettings(cv);
            cv.PopClip();
            return;
        }
        Canvas sheet(NULL, paintRect, 0, 0);
        if (cv.px && sheet.px)
        {
            RECT overlap = {
                std::max<LONG>(paintRect.left, (LONG)cv.ox),
                std::max<LONG>(paintRect.top, (LONG)cv.oy),
                std::min<LONG>(paintRect.right, (LONG)cv.ox + (LONG)cv.w),
                std::min<LONG>(paintRect.bottom, (LONG)cv.oy + (LONG)cv.h)
            };
            if (overlap.right > overlap.left && overlap.bottom > overlap.top)
            {
                for (int y = overlap.top; y < overlap.bottom; ++y)
                {
                    DWORD* dst = sheet.px + (size_t)(y - sheet.oy) * sheet.w + (overlap.left - sheet.ox);
                    DWORD* src = cv.px + (size_t)(y - cv.oy) * cv.w + (overlap.left - cv.ox);
                    memcpy(dst, src, (size_t)(overlap.right - overlap.left) * sizeof(DWORD));
                }
            }
            PaintSettings(sheet);
            int alpha = (int)(255.0f * overlayEase + 0.5f);
            const unsigned invAlpha = 255u - (unsigned)alpha;
            RECT blend = {
                std::max<LONG>(paintRect.left, (LONG)cv.ox),
                std::max<LONG>(paintRect.top, (LONG)cv.oy),
                std::min<LONG>(paintRect.right, (LONG)cv.ox + (LONG)cv.w),
                std::min<LONG>(paintRect.bottom, (LONG)cv.oy + (LONG)cv.h)
            };
            if (!BlendCanvases(cv, blend.left, blend.top,
                               blend.right - blend.left, blend.bottom - blend.top,
                               sheet, blend.left, blend.top, (BYTE)alpha))
            {
                for (int y = blend.top; y < blend.bottom; ++y)
                {
                    DWORD* dst = cv.px + (size_t)(y - cv.oy) * cv.w + (blend.left - cv.ox);
                    DWORD* src = sheet.px + (size_t)(y - sheet.oy) * sheet.w + (blend.left - sheet.ox);
                    for (int x = blend.left; x < blend.right; ++x, ++src, ++dst)
                    {
                        unsigned rb = (((*src & 0x00FF00FFu) * (unsigned)alpha) +
                                       ((*dst & 0x00FF00FFu) * invAlpha)) >> 8;
                        unsigned g = (((*src & 0x0000FF00u) * (unsigned)alpha) +
                                      ((*dst & 0x0000FF00u) * invAlpha)) >> 8;
                        *dst = (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
                    }
                }
            }
        }
    }
    else if (g_overlay == OV_EDIT)
    {
        PaintEditOverlay(cv);
    }
    else if (g_overlay != OV_NONE)
    {
        RECT all;
        GetClientRect(g_hMain, &all);
        Shade(cv, all, C_BLACK, (int)(150.0f * g_overlayProgress));
        AddHot(all, H_OV_BG, 0, false);
        PaintConfirm(cv);
    }
}

// ===========================================================================
// Add / Edit game dialog (borderless, dark, with a cover picker)
// ===========================================================================

struct DlgField
{
    const wchar_t* label;
    const wchar_t* helper;
    bool required;
    RECT labelRc, box, helperRc;
    HWND edit;
};

enum { DB_BROWSE_EXE = 1, DB_BROWSE_DIR, DB_COVER, DB_COVER_AUTO, DB_CANCEL, DB_SAVE, DB_CLOSE, DB_COVER_IMG };

struct DlgBtn { RECT r; int id; std::wstring label; int style; };

enum { ID_NAME = 200, ID_EXE, ID_ARGS, ID_DIR, ID_GENRE, ID_DEV, ID_NOTES };

struct EditDlgState
{
    Game working;
    Game* game;
    unsigned originalUid;
    int x, y;
    Game  preview;           // copy used to render the live cover preview
    bool  isNew, ok, done, missingConfirmed, compact, animating;
    int   width, height, hover, press, animX, animY, animStartY;
    DWORD animStartTick;
    HWND  hName, hExe, hArgs, hDir, hGenre, hDev, hNotes;
    std::vector<DlgField> fields;
    std::vector<DlgBtn> buttons;
    RECT  coverRc, captionRc, footer;
    std::wstring pendingCover;   // newly chosen image (absolute path)
    bool  coverCleared;
    std::wstring error;

    EditDlgState() : game(&working), originalUid(0), x(0), y(0), isNew(false), ok(false), done(false), missingConfirmed(false), compact(false), animating(false),
                     width(0), height(0), hover(0), press(0), animX(0), animY(0), animStartY(0), animStartTick(0),
                     hName(NULL), hExe(NULL), hArgs(NULL), hDir(NULL), hGenre(NULL),
                     hDev(NULL), hNotes(NULL), coverCleared(false)
    {
        SetRectEmpty(&coverRc);
        SetRectEmpty(&captionRc);
        SetRectEmpty(&footer);
    }
};

static HWND MakeEdit(HWND parent, int id, DWORD style)
{
    // Keep the EDIT hidden until the overlay has assigned its final
    // position. Showing it at the temporary 10x10 creation rectangle causes
    // Windows to retain an initial stale paint when the control is moved.
    HWND e = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_TABSTOP | style,
                             0, 0, 10, 10, parent, (HMENU)(INT_PTR)id, g_hInst, NULL);
    SendMessageW(e, WM_SETFONT, (WPARAM)g_fBody, TRUE);
    SendMessageW(e, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELONG(1, 1));
    return e;
}

static HWND AddDlgField(HWND h, EditDlgState* st, const wchar_t* label, bool required, const wchar_t* helper,
                        int x, int y, int w, int boxH, int id, bool multiline)
{
    DlgField f;
    f.label = label;
    f.helper = helper;
    f.required = required;
    SetRect(&f.labelRc, x, y, x + w, y + S(18));
    SetRect(&f.box, x, y + S(24), x + w, y + S(24) + boxH);
    SetRect(&f.helperRc, x, f.box.bottom + S(6), x + w + S(110), f.box.bottom + S(24));
    if (multiline)
    {
        f.edit = MakeEdit(h, id, ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN);
        MoveWindow(f.edit, x + S(12), f.box.top + S(10), w - S(24), boxH - S(20), FALSE);
    }
    else
    {
        f.edit = MakeEdit(h, id, ES_AUTOHSCROLL);
        // Let the native edit control occupy the full inset area of the
        // custom-drawn field. A font-height-only child leaves a narrow,
        // visibly rectangular paint strip behind the text on some Windows
        // themes/DPI settings.
        MoveWindow(f.edit, x + S(12), f.box.top + (boxH - g_bodyFontH) / 2,
                   w - S(24), g_bodyFontH, FALSE);
    }
    st->fields.push_back(f);
    return f.edit;
}

static void AddDlgBtn(EditDlgState* st, int id, int x, int y, int w, int h, const wchar_t* label, int style)
{
    DlgBtn b;
    SetRect(&b.r, x, y, x + w, y + h);
    b.id = id;
    b.label = label;
    b.style = style;
    st->buttons.push_back(b);
}

static void BuildEditDlg(HWND h, EditDlgState* st)
{
    // Compact variant for small screens (800x600): smaller cover, no helper lines, tighter rows.
    const bool c = st->compact;
    const int W = c ? S(740) : S(820), pad = c ? S(22) : S(28);
    const int coverW = c ? S(150) : S(208), coverH = c ? S(185) : S(257);
    const int fx = pad + coverW + (c ? S(22) : S(30)), fw = W - fx - pad, half = (fw - S(16)) / 2;
    const int boxH = c ? S(36) : S(40), browseW = S(92), gap = S(10);
    const int rowPlain = S(24) + boxH + (c ? S(12) : S(18)), rowHelp = c ? rowPlain : rowPlain + S(22);
    const int notesH = c ? S(64) : S(92), footerH = c ? S(96) : S(104);
    int top = c ? S(64) : S(76);

    SetRect(&st->coverRc, pad, top, pad + coverW, top + coverH);
    SetRect(&st->captionRc, pad, st->coverRc.bottom + S(10), pad + coverW, st->coverRc.bottom + S(30));
    AddDlgBtn(st, DB_COVER, pad, st->captionRc.bottom + S(10), coverW, S(38), L"Choose image...", BS_SOFT);
    AddDlgBtn(st, DB_COVER_AUTO, pad, st->captionRc.bottom + S(54), coverW, S(32), L"Use automatic cover", BS_GHOST);

    int y = top;
    st->hName = AddDlgField(h, st, L"Name", true, NULL, fx, y, fw, boxH, ID_NAME, false);
    y += rowPlain;
    st->hExe = AddDlgField(h, st, L"Executable", true, c ? NULL : L"The file or link used to launch the game (.exe, .bat or steam://)",
                           fx, y, fw - browseW - gap, boxH, ID_EXE, false);
    AddDlgBtn(st, DB_BROWSE_EXE, fx + fw - browseW, y + S(24), browseW, boxH, L"Browse", BS_SOFT);
    y += rowHelp;
    st->hArgs = AddDlgField(h, st, L"Launch arguments", false, c ? NULL : L"Optional, e.g. -windowed", fx, y, half, boxH, ID_ARGS, false);
    st->hDir = AddDlgField(h, st, c ? L"Start in (optional)" : L"Start in", false, c ? NULL : L"Optional. Defaults to the executable's directory.",
                           fx + half + S(16), y, half - browseW - gap, boxH, ID_DIR, false);
    AddDlgBtn(st, DB_BROWSE_DIR, fx + fw - browseW, y + S(24), browseW, boxH, L"Browse", BS_SOFT);
    y += rowHelp;
    st->hGenre = AddDlgField(h, st, L"Genre", false, NULL, fx, y, half, boxH, ID_GENRE, false);
    st->hDev = AddDlgField(h, st, L"Developer", false, NULL, fx + half + S(16), y, half, boxH, ID_DEV, false);
    y += rowPlain;
    st->hNotes = AddDlgField(h, st, L"Notes", false, NULL, fx, y, fw, notesH, ID_NOTES, true);
    y += S(24) + notesH + (c ? S(16) : S(26));
    y = std::max(y, (int)st->captionRc.bottom + S(100));

    SetRect(&st->footer, 0, y, W, y + footerH);
    int by = y + footerH - S(48);
    AddDlgBtn(st, DB_SAVE, W - pad - S(140), by, S(140), S(40), st->isNew ? L"Add to library" : L"Save changes", BS_ACCENT);
    AddDlgBtn(st, DB_CANCEL, W - pad - S(140) - S(10) - S(100), by, S(100), S(40), L"Cancel", BS_SOFT);
    AddDlgBtn(st, DB_CLOSE, W - S(52), S(18), S(34), S(34), L"", BS_GHOST);

    st->width = W;
    st->height = y + footerH;

    const Game& g = *st->game;
    SetWindowTextW(st->hName, g.name.c_str());
    SetWindowTextW(st->hExe, g.exe.c_str());
    SetWindowTextW(st->hArgs, g.args.c_str());
    SetWindowTextW(st->hDir, g.workDir.c_str());
    SetWindowTextW(st->hGenre, g.genre.c_str());
    SetWindowTextW(st->hDev, g.developer.c_str());
    SetWindowTextW(st->hNotes, NormalizeNewlines(g.notes, true).c_str());
}

static void PaintEditDlg(HWND h, EditDlgState* st, Canvas& cv)
{
    RECT all = { 0, 0, st->width, st->height };
    DropShadow(cv, all, Sf(16), Sf(34), S(14), 150);
    FillRoundRect(cv, all, Sf(18), T.card);
    StrokeRoundRect(cv, all, Sf(18), 1.0f, T.line);
    const int pad = S(28);
    RECT t = { pad, S(20), st->width - S(80), S(56) };
    Text(cv, st->isNew ? L"Add a game" : L"Edit game", t, g_fH1, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // cover preview
    int kind = COVER_AUTO;
    FindCoverSource(st->preview, kind);
    const CoverEntry& ce = GetCover(st->preview, st->coverRc.right - st->coverRc.left, st->coverRc.bottom - st->coverRc.top);
    DropShadow(cv, st->coverRc, Sf(12), Sf(18), S(8), 150);
    DrawBitmap(cv, ce.img, st->coverRc.left, st->coverRc.top, Sf(12));
    if (st->hover == DB_COVER_IMG)
    {
        FadeRoundRect(cv, st->coverRc, Sf(12), C_BLACK, 130, 170);
        GlyphImage(cv, (st->coverRc.left + st->coverRc.right) * 0.5f, (st->coverRc.top + st->coverRc.bottom) * 0.5f - Sf(12), Sf(26), C_WHITE);
        RECT lr = { st->coverRc.left, (st->coverRc.top + st->coverRc.bottom) / 2 + S(10), st->coverRc.right, (st->coverRc.top + st->coverRc.bottom) / 2 + S(32) };
        Text(cv, L"Choose or drop an image", lr, g_fSmallSemi, C_WHITE, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    bool c = st->compact;
    std::wstring caption = !st->pendingCover.empty() ? (c ? L"New image (unsaved)" : L"New image - saved when you press Save")
                         : kind == COVER_CUSTOM ? L"Custom cover"
                         : kind == COVER_FOUND ? (c ? L"From the game folder" : L"Found in the game's folder")
                         : (c ? L"Automatic cover" : L"Generated from the game's icon");
    Text(cv, caption, st->captionRc, g_fSmall, T.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    HWND focus = GetFocus();
    for (size_t i = 0; i < st->fields.size(); ++i)
    {
        const DlgField& f = st->fields[i];
        Text(cv, f.label, f.labelRc, g_fSmallSemi, T.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        if (f.required)
        {
            RECT a = f.labelRc;
            a.left += TextWidth(cv.dc, g_fSmallSemi, f.label) + S(3);
            Text(cv, L"*", a, g_fSmallSemi, A, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
        bool foc = focus == f.edit;
        if (foc)
        {
            RECT halo = f.box;
            InflateRect(&halo, S(3), S(3));
            FillRoundRect(cv, halo, Sf(12), Mix(A, T.card, 0.72));
        }
        FillRoundRect(cv, f.box, Sf(9), T.base);
        StrokeRoundRect(cv, f.box, Sf(9), 1.0f, foc ? A : T.line);
        if (f.helper)
            Text(cv, f.helper, f.helperRc, g_fSmall, T.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    FillSolid(cv, st->footer, Mix(T.card, C_BLACK, 0.18));
    HLine(cv, st->footer.left, st->footer.right, st->footer.top, T.line);
    if (!st->error.empty())
    {
        // Give the validation message its own full-width row above the buttons.
        // This keeps it centred in the dialog rather than in the leftover space
        // to the left of Cancel and Save.
        RECT er = { pad, st->footer.top + S(5), st->width - pad, st->footer.top + S(40) };
        Text(cv, st->error, er, g_fSmallSemi, st->missingConfirmed ? C_GOLD : C_RED,
             DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    bool hasCustom = !st->pendingCover.empty() || (kind == COVER_CUSTOM);
    for (size_t i = 0; i < st->buttons.size(); ++i)
    {
        const DlgBtn& b = st->buttons[i];
        bool enabled = b.id != DB_COVER_AUTO || hasCustom;
        bool hov = enabled && st->hover == b.id, prs = hov && st->press == b.id;
        COLORREF fill = 0xFFFFFFFF, text = T.text;
        if (b.style == BS_ACCENT) { fill = prs ? Mix(A, C_BLACK, 0.2) : hov ? Mix(A, C_WHITE, 0.12) : A; text = A_INK; }
        else if (b.style == BS_SOFT) { fill = prs ? Mix(T.raised, C_BLACK, 0.15) : hov ? Mix(T.raised, C_WHITE, 0.07) : T.raised; }
        else { if (hov) fill = T.raised; text = !enabled ? T.faint : hov ? T.text : T.muted; }
        if (fill != 0xFFFFFFFF) if (b.style == BS_ACCENT && enabled)
        {
            COLORREF top = Mix(A, C_WHITE, prs ? 0.18 : (hov ? 0.34 : 0.25));
            COLORREF bottom = Mix(A, C_BLACK, prs ? 0.30 : (hov ? 0.14 : 0.22));
            FillRoundRect(cv, b.r, Sf(10), top, 255, bottom, 2);
        }
        else if (fill != 0xFFFFFFFF) FillRoundRect(cv, b.r, Sf(10), fill);
        if (b.id == DB_CLOSE)
            GlyphClose(cv, (b.r.left + b.r.right) * 0.5f, (b.r.top + b.r.bottom) * 0.5f, Sf(11), hov ? T.text : T.muted, Sf(1.6f));
        else
            Text(cv, b.label, b.r, b.style == BS_GHOST ? g_fSmallSemi : g_fButton, text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    (void)h;
}

static int DlgButtonAt(EditDlgState* st, POINT p)
{
    if (PtInRect(&st->coverRc, p)) return DB_COVER_IMG;
    for (size_t i = 0; i < st->buttons.size(); ++i)
        if (PtInRect(&st->buttons[i].r, p)) return st->buttons[i].id;
    return 0;
}

static void DlgSetCover(HWND h, EditDlgState* st, const std::wstring& path)
{
    Bitmap32 test;
    if (!LoadImageCover(path, 20, 30, test))
    {
        st->error = L"The image could not be opened. Choose a JPG, PNG or BMP file.";
        InvalidateRect(h, NULL, FALSE);
        return;
    }
    st->pendingCover = path;
    st->coverCleared = false;
    st->preview.cover = path;
    st->error.clear();
    PurgeCovers(st->preview.uid);
    InvalidateRect(h, NULL, FALSE);
}

static bool PickImage(HWND owner, std::wstring& path)
{
    wchar_t buf[MAX_PATH * 4] = L"";
    OPENFILENAMEW ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Images (*.jpg;*.jpeg;*.png;*.bmp;*.gif)\0*.jpg;*.jpeg;*.png;*.bmp;*.gif\0All files (*.*)\0*.*\0\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH * 4;
    ofn.lpstrTitle = L"Select cover artwork (portrait images are recommended)";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn)) return false;
    path = buf;
    return true;
}

static bool BrowseForExe(HWND owner, std::wstring& path)
{
    wchar_t buf[MAX_PATH * 4] = L"";
    lstrcpynW(buf, path.c_str(), MAX_PATH * 4);
    std::wstring initialDir = DirOf(path);
    OPENFILENAMEW ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Programs (*.exe;*.bat;*.cmd)\0*.exe;*.bat;*.cmd\0All files (*.*)\0*.*\0\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH * 4;
    ofn.lpstrInitialDir = initialDir.empty() ? NULL : initialDir.c_str();
    ofn.lpstrTitle = L"Select the game's executable";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn)) return false;
    path = buf;
    return true;
}

static bool BrowseForFolder(HWND owner, std::wstring& path)
{
    BROWSEINFOW bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.hwndOwner = owner;
    bi.lpszTitle = L"Select the working directory for this game:";
    bi.ulFlags = BIF_RETURNONLYFSDIRS;
    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return false;
    wchar_t buf[MAX_PATH] = L"";
    bool ok = SHGetPathFromIDListW(pidl, buf) != FALSE;
    IMalloc* m = NULL;
    if (SUCCEEDED(SHGetMalloc(&m)) && m) { m->Free(pidl); m->Release(); }
    if (ok) path = buf;
    return ok;
}

static void DlgSyncPreview(EditDlgState* st)
{
    std::wstring name = Trim(GetText(st->hName)), exe = CleanPath(GetText(st->hExe));
    st->preview.name = name.empty() ? StemOf(exe) : name;
    st->preview.exe = exe;
    st->preview.genre = Trim(GetText(st->hGenre));
    st->preview.developer = Trim(GetText(st->hDev));
    PurgeCovers(st->preview.uid);
    PurgeIcons(st->preview);
}

static bool AcceptEditDlg(HWND h, EditDlgState* st)
{
    std::wstring name = Trim(GetText(st->hName));
    std::wstring exe = CleanPath(GetText(st->hExe));
    std::wstring dir = CleanPath(GetText(st->hDir));

    if (exe.empty())
    {
        st->error = L"Choose the game's executable first.";
        SetFocus(st->hExe);
        InvalidateRect(h, NULL, FALSE);
        return false;
    }
    if (name.empty()) name = StemOf(exe);
    if (!st->missingConfirmed && ((!IsUri(exe) && !FileExists(exe)) || (!dir.empty() && !DirExists(dir))))
    {
        st->error = (!IsUri(exe) && !FileExists(exe)) ? L"The selected executable could not be found. Select Save again to keep this path."
                                                      : L"The selected working directory could not be found. Select Save again to keep this path.";
        st->missingConfirmed = true;
        InvalidateRect(h, NULL, FALSE);
        return false;
    }

    Game& g = *st->game;
    if (!st->pendingCover.empty())
    {
        std::wstring rel = CopyCoverIntoLibrary(st->pendingCover, name);
        if (rel.empty())
        {
            st->error = L"Couldn't copy the image into the launcher's covers folder.";
            InvalidateRect(h, NULL, FALSE);
            return false;
        }
        DeleteOwnedCover(g.cover);
        g.cover = rel;
    }
    else if (st->coverCleared)
    {
        DeleteOwnedCover(g.cover);
        g.cover.clear();
    }
    g.name = name;
    g.exe = exe;
    g.args = Trim(GetText(st->hArgs));
    g.workDir = dir;
    g.genre = Trim(GetText(st->hGenre));
    g.developer = Trim(GetText(st->hDev));
    g.notes = Trim(NormalizeNewlines(GetText(st->hNotes), false));
    return true;
}

static void DlgCommand(HWND h, EditDlgState* st, int id)
{
    switch (id)
    {
    case DB_BROWSE_EXE:
    {
        std::wstring path = CleanPath(GetText(st->hExe));
        if (BrowseForExe(h, path))
        {
            SetWindowTextW(st->hExe, path.c_str());
            if (Trim(GetText(st->hName)).empty()) SetWindowTextW(st->hName, StemOf(path).c_str());
            DlgSyncPreview(st);
            InvalidateRect(h, NULL, FALSE);
        }
        break;
    }
    case DB_BROWSE_DIR:
    {
        std::wstring path;
        if (BrowseForFolder(h, path)) SetWindowTextW(st->hDir, path.c_str());
        break;
    }
    case DB_COVER:
    case DB_COVER_IMG:
    {
        std::wstring path;
        if (PickImage(h, path)) DlgSetCover(h, st, path);
        break;
    }
    case DB_COVER_AUTO:
        st->pendingCover.clear();
        st->coverCleared = true;
        st->preview.cover.clear();
        PurgeCovers(st->preview.uid);
        InvalidateRect(h, NULL, FALSE);
        break;
    case DB_SAVE:
        if (AcceptEditDlg(h, st)) { st->ok = true; CloseEditOverlay(true); }
        break;
    case DB_CANCEL:
    case DB_CLOSE:
        CloseEditOverlay(false);
        break;
    }
}

static void PositionEditOverlay()
{
    if (!g_editDlg || !g_hMain) return;
    EditDlgState* st = g_editDlg;
    RECT rc;
    GetClientRect(g_hMain, &rc);
    st->x = (rc.right - st->width) / 2;
    int finalY = (rc.bottom - st->height) / 2;
    if (st->x < S(12)) st->x = S(12);
    if (finalY < S(12)) finalY = S(12);
    // Settings keeps its sheet stationary and fades it in. Do the same
    // here: moving this panel while invalidating only its current bounds leaves
    // the previous frame exposed underneath, producing visible trails/flicker.
    st->y = finalY;
    for (size_t i = 0; i < st->fields.size(); ++i)
    {
        DlgField& f = st->fields[i];
        int editX = st->x + f.box.left + S(12);
        int editY = st->y + f.box.top + (f.edit == st->hNotes ? S(10) : S(5));
        int editW = (f.box.right - f.box.left) - S(24);
        int editH = f.edit == st->hNotes ? (f.box.bottom - f.box.top) - S(20)
                                         : (f.box.bottom - f.box.top) - S(10);
        // Repaint the native EDIT immediately whenever its animated position
        // changes. Moving it with repaint disabled leaves stale pixels from its
        // previous location until focus or typing causes another paint.
        // Give EDIT enough vertical room for its complete font metrics and
        // native internal leading; a font-height-sized window clips its erase
        // and text bands on some Windows builds.
        if (f.edit != st->hNotes)
            editH = (f.box.bottom - f.box.top) - S(10);
        MoveWindow(f.edit, editX, editY, editW, editH, TRUE);
    }
}

static void PaintEditOverlay(Canvas& cv)
{
    if (!g_editDlg) return;
    EditDlgState* st = g_editDlg;
    RECT all = { cv.ox, cv.oy, cv.ox + cv.w, cv.oy + cv.h };
    Shade(cv, all, C_BLACK, 118);
    const int margin = S(56);
    RECT local = { -margin, -margin, st->width + margin, st->height + margin };
    Canvas sheet(NULL, local, st->x - margin, st->y - margin);
    if (!sheet.px || !cv.px) return;
    // Seed the off-screen sheet with the already-dimmed launcher pixels so
    // rounded corners and the shadow blend cleanly into the real backdrop.
    RECT sheetScreen = { st->x - margin, st->y - margin,
                         st->x + st->width + margin, st->y + st->height + margin };
    RECT overlap = {
        std::max<LONG>(sheetScreen.left, (LONG)cv.ox),
        std::max<LONG>(sheetScreen.top, (LONG)cv.oy),
        std::min<LONG>(sheetScreen.right, (LONG)cv.ox + (LONG)cv.w),
        std::min<LONG>(sheetScreen.bottom, (LONG)cv.oy + (LONG)cv.h)
    };
    if (overlap.right > overlap.left && overlap.bottom > overlap.top)
    {
        for (int y = overlap.top; y < overlap.bottom; ++y)
        {
            DWORD* dst = sheet.px + (size_t)(y - sheetScreen.top) * sheet.w + (overlap.left - sheetScreen.left);
            DWORD* src = cv.px + (size_t)(y - cv.oy) * cv.w + (overlap.left - cv.ox);
            memcpy(dst, src, (size_t)(overlap.right - overlap.left) * sizeof(DWORD));
        }
    }
    PaintEditDlg(g_hMain, st, sheet);
    RECT dst = {
        std::max<LONG>(sheetScreen.left, (LONG)cv.ox),
        std::max<LONG>(sheetScreen.top, (LONG)cv.oy),
        std::min<LONG>(sheetScreen.right, (LONG)cv.ox + (LONG)cv.w),
        std::min<LONG>(sheetScreen.bottom, (LONG)cv.oy + (LONG)cv.h)
    };
    if (dst.right <= dst.left || dst.bottom <= dst.top) return;
    float t = g_overlayProgress;
    float inv = 1.0f - t;
    float ease = 1.0f - inv * inv * inv;
    int alpha = (int)(255.0f * ease + 0.5f);
    unsigned invAlpha = 255u - (unsigned)alpha;
    if (!BlendCanvases(cv, dst.left, dst.top, dst.right - dst.left, dst.bottom - dst.top,
                       sheet, dst.left - st->x, dst.top - st->y, (BYTE)alpha))
    {
        for (int y = dst.top; y < dst.bottom; ++y)
        {
            DWORD* src = sheet.px + (size_t)(y - sheetScreen.top) * sheet.w + (dst.left - sheetScreen.left);
            DWORD* out = cv.px + (size_t)(y - cv.oy) * cv.w + (dst.left - cv.ox);
            for (int x = dst.left; x < dst.right; ++x, ++src, ++out)
            {
                unsigned rb = (((*src & 0x00FF00FFu) * (unsigned)alpha) +
                               ((*out & 0x00FF00FFu) * invAlpha)) >> 8;
                unsigned gg = (((*src & 0x0000FF00u) * (unsigned)alpha) +
                               ((*out & 0x0000FF00u) * invAlpha)) >> 8;
                *out = (rb & 0x00FF00FFu) | (gg & 0x0000FF00u);
            }
        }
    }
}

static void CloseEditOverlay(bool save)
{
    if (!g_editDlg) return;
    EditDlgState* st = g_editDlg;
    KillTimer(g_hMain, 5);
    if (save && st->ok)
    {
        if (st->isNew)
        {
            st->working.uid = g_nextUid++;
            st->working.added = Now();
            g_games.push_back(st->working);
            SaveGames();
            SetWindowTextW(g_hSearch, L"");
            if (!InFilter(st->working, g_set.filter)) g_set.filter = F_ALL;
            RebuildView();
            Select(st->working.uid);
            ShowToast(L"Added " + st->working.name + L" to your library", false);
        }
        else
        {
            Game* original = GameByUid(st->originalUid);
            if (original)
            {
                PurgeIcons(*original);
                *original = st->working;
                original->launchState = -1;   // the path may have changed
                PurgeCovers(st->originalUid);
                SaveGames();
                RebuildView();
                ShowToast(L"Changes saved", false);
            }
        }
    }
    for (size_t i = 0; i < st->fields.size(); ++i)
        if (st->fields[i].edit) DestroyWindow(st->fields[i].edit);
    PurgeCovers(st->preview.uid);
    delete st;
    g_editDlg = NULL;
    g_overlay = OV_NONE;
    g_overlayProgress = 1.0f;
    UpdateSearchVisibility();
    Repaint();
}

static LRESULT CALLBACK EditControlSubProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    // Native EDIT controls can leave themed/transparent erase bands behind
    // when hosted over the alpha-composited custom dialog. Paint their entire
    // client area ourselves with the exact field colour before every text paint.
    if (msg == WM_ERASEBKGND)
    {
        HDC dc = (HDC)wp;
        RECT rc;
        GetClientRect(h, &rc);
        FillRect(dc, &rc, g_brBase ? g_brBase : (HBRUSH)GetStockObject(BLACK_BRUSH));
        return 1;
    }
    if (msg == WM_KEYDOWN && g_editDlg)
    {
        int id = GetDlgCtrlID(h);
        if (wp == VK_ESCAPE) { CloseEditOverlay(false); return 0; }
        if (wp == VK_RETURN && id != ID_NOTES)
        {
            DlgCommand(g_hMain, g_editDlg, DB_SAVE);
            return 0;
        }
    }
    return CallWindowProcW(g_oldDlgEditProc, h, msg, wp, lp);
}

static void StartEditOverlay(const Game& source, bool isNew)
{
    if (g_editDlg) CloseEditOverlay(false);
    EditDlgState* st = new EditDlgState();
    st->working = source;
    st->game = &st->working;
    st->originalUid = isNew ? 0 : source.uid;
    st->isNew = isNew;
    st->preview = source;
    st->preview.uid = g_nextUid++;
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    RECT client;
    GetClientRect(g_hMain, &client);
    st->compact = (client.bottom - client.top) < S(740) || (client.right - client.left) < S(880);
    g_editDlg = st;
    BuildEditDlg(g_hMain, st);
    for (size_t i = 0; i < st->fields.size(); ++i)
    {
        if (!g_oldDlgEditProc)
            g_oldDlgEditProc = (WNDPROC)GetWindowLongPtrW(st->fields[i].edit, GWLP_WNDPROC);
        SetWindowLongPtrW(st->fields[i].edit, GWLP_WNDPROC, (LONG_PTR)EditControlSubProc);
    }
    g_overlay = OV_EDIT;
    g_overlayProgress = 0.0f;
    PositionEditOverlay();
    // Native EDIT children cannot be alpha blended with the GDI+ sheet.
    // Keep them hidden until the sheet completes the same fade/pop as Settings.
    st->animating = true;
    g_overlayStartTick = GetTickCount();
    SetTimer(g_hMain, TIMER_ANIM, 10, NULL);
    ShowWindow(g_hSearch, SW_HIDE);
    Repaint();
    // Paint the parent overlay and every child EDIT immediately. This avoids
    // leaving the controls' pre-layout/creation pixels visible on first show.
    RedrawWindow(g_hMain, NULL, NULL,
                 RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    // Focus is assigned after the entrance animation reveals the controls.
}

// ===========================================================================
// Actions
// ===========================================================================

static void ShowToast(const std::wstring& text, bool error)
{
    g_toast = text;
    g_toastError = error;
    if (g_hMain)
    {
        SetTimer(g_hMain, TIMER_TOAST, error ? 4200 : 2800, NULL);
        Repaint();
    }
}

static void StartScrollAnim() { SetTimer(g_hMain, TIMER_SCROLL, 15, NULL); }

static void ScrollTo(Scroller& s, float target)
{
    float maxS = (float)std::max(0, s.content - s.view);
    s.target = target < 0 ? 0 : (target > maxS ? maxS : target);
    StartScrollAnim();
}

static int ViewIndexOf(unsigned uid)
{
    for (size_t i = 0; i < g_view.size(); ++i) if (g_games[g_view[i]].uid == uid) return (int)i;
    return -1;
}

static void EnsureVisible(unsigned uid)
{
    int i = ViewIndexOf(uid);
    if (i < 0) return;
    GridGeom G = ComputeGrid();
    int rowTop = S(8) + (i / G.cols) * G.cellH;
    int rowBottom = rowTop + G.ch + G.titleH + S(8);
    int viewH = g_rcGrid.bottom - G.view.top;
    if (rowTop - S(8) < g_gridScroll.target) ScrollTo(g_gridScroll, (float)(rowTop - S(8)));
    else if (rowBottom > g_gridScroll.target + viewH) ScrollTo(g_gridScroll, (float)(rowBottom - viewH + S(16)));
}

static void Select(unsigned uid)
{
    if (g_selUid != uid)
    {
        g_selUid = uid;
        g_panelScroll.pos = g_panelScroll.target = 0;
    }
    SyncPanel();                 // the grid may have just got wider or narrower
    if (uid) EnsureVisible(uid);
    Repaint();
}

static DWORD WINAPI WaitForGameThread(LPVOID p)
{
    RunningGame* rg = (RunningGame*)p;
    WaitForSingleObject(rg->proc, INFINITE);
    PostMessageW(g_hMain, WM_APP_EXITED, rg->uid, 0);
    delete rg;
    return 0;
}

static void LaunchGame(unsigned uid)
{
    Game* g = GameByUid(uid);
    if (!g) return;
    g->launchState = -1;   // decide on a fresh look, not on a cached answer
    if (!CanLaunch(*g))
    {
        ShowToast(L"Can't find " + FileNameOf(g->exe) + L" - use Edit to fix the path.", true);
        return;
    }
    if (IsRunning(uid))
    {
        ShowToast(g->name + L" is already running.");
        return;
    }
    std::wstring dir = g->workDir;
    if (dir.empty() && !IsUri(g->exe)) dir = DirOf(g->exe);

    SHELLEXECUTEINFOW sei;
    ZeroMemory(&sei, sizeof(sei));
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.hwnd = g_hMain;
    sei.lpVerb = L"open";
    sei.lpFile = g->exe.c_str();
    sei.lpParameters = g->args.empty() ? NULL : g->args.c_str();
    sei.lpDirectory = dir.empty() ? NULL : dir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei))
    {
        DWORD err = GetLastError();
        if (err == ERROR_CANCELLED) { ShowToast(L"Launch cancelled.", true); return; }
        wchar_t* msg = NULL;
        FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                       NULL, err, 0, (LPWSTR)&msg, 0, NULL);
        std::wstring why = msg ? Trim(msg) : L"error " + ToWStr(err);
        if (msg) LocalFree(msg);
        ShowToast(L"Couldn't start " + g->name + L": " + why, true);
        return;
    }

    g->playCount++;
    g->lastPlayed = Now();
    if (sei.hProcess)
    {
        RunningGame rg = { uid, sei.hProcess, Now() };
        g_running.push_back(rg);
        RunningGame* copy = new RunningGame(rg);
        HANDLE th = CreateThread(NULL, 0, WaitForGameThread, copy, 0, NULL);
        if (th) CloseHandle(th);
        else delete copy;
        SetTimer(g_hMain, TIMER_CLOCK, 30000, NULL);
    }
    SaveGames();
    RebuildView();
    ShowToast(L"Launching " + g->name);
    if (g_set.minimizeOnPlay && sei.hProcess)
    {
        g_minimizedForGame = true;
        ShowWindow(g_hMain, SW_MINIMIZE);
    }
}

static void OnGameExited(unsigned uid)
{
    for (size_t i = 0; i < g_running.size(); ++i)
    {
        if (g_running[i].uid != uid) continue;
        long long secs = Now() - g_running[i].start;
        CloseHandle(g_running[i].proc);
        g_running.erase(g_running.begin() + i);
        Game* g = GameByUid(uid);
        if (g)
        {
            g->playSeconds += secs;
            SaveGames();
            ShowToast(L"Finished " + g->name + L"  |  played " + FormatDuration(secs));
        }
        break;
    }
    if (g_running.empty()) KillTimer(g_hMain, TIMER_CLOCK);
    if (g_minimizedForGame && g_running.empty())
    {
        g_minimizedForGame = false;
        ShowWindow(g_hMain, SW_RESTORE);
        SetForegroundWindow(g_hMain);
    }
    Repaint();
}

static void AddGame(const std::wstring& exePath)
{
    Game g;
    if (!exePath.empty()) { g.exe = exePath; g.name = StemOf(exePath); }
    StartEditOverlay(g, true);
}

static void EditGame(unsigned uid)
{
    Game* g = GameByUid(uid);
    if (!g) return;
    StartEditOverlay(*g, false);
}

static void SetCoverFromFile(unsigned uid, const std::wstring& path)
{
    Game* g = GameByUid(uid);
    if (!g) return;
    Bitmap32 test;
    if (!LoadImageCover(path, 20, 30, test)) { ShowToast(L"That image couldn't be opened. Try a JPG, PNG or BMP.", true); return; }
    std::wstring rel = CopyCoverIntoLibrary(path, g->name);
    if (rel.empty()) { ShowToast(L"Couldn't copy the image into the covers folder.", true); return; }
    DeleteOwnedCover(g->cover);
    g->cover = rel;
    PurgeCovers(uid);
    SaveGames();
    Repaint();
    ShowToast(L"Cover updated for " + g->name);
}

static void ChangeCover(unsigned uid)
{
    std::wstring path;
    if (GameByUid(uid) && PickImage(g_hMain, path)) SetCoverFromFile(uid, path);
}

static void UseAutoCover(unsigned uid)
{
    Game* g = GameByUid(uid);
    if (!g || g->cover.empty()) return;
    DeleteOwnedCover(g->cover);
    g->cover.clear();
    PurgeCovers(uid);
    SaveGames();
    Repaint();
    ShowToast(L"Using the automatic cover");
}

static void ToggleFavorite(unsigned uid)
{
    Game* g = GameByUid(uid);
    if (!g) return;
    g->favorite = !g->favorite;
    SaveGames();
    std::wstring name = g->name;
    bool fav = g->favorite;
    RebuildView();
    ShowToast(fav ? L"Added " + name + L" to favorites" : L"Removed " + name + L" from favorites");
}

static void DoRemove(unsigned uid)
{
    int i = FindGame(uid);
    if (i < 0) return;
    std::wstring name = g_games[i].name;
    int vi = ViewIndexOf(uid);
    DeleteOwnedCover(g_games[i].cover);
    PurgeCovers(uid);
    PurgeIcons(g_games[i]);
    g_games.erase(g_games.begin() + i);
    SaveGames();
    if (g_selUid == uid) g_selUid = 0;
    RebuildView();
    if (vi >= 0 && !g_view.empty()) g_selUid = g_games[g_view[std::min(vi, (int)g_view.size() - 1)]].uid;
    ShowToast(L"Removed " + name);
}

static void RemoveGame(unsigned uid)
{
    if (!GameByUid(uid)) return;
    if (g_set.confirmRemove)
    {
        g_confirmUid = uid;
        g_overlay = OV_CONFIRM;
        g_overlayProgress = 0.0f;
        g_overlayStartTick = GetTickCount();
        SetTimer(g_hMain, TIMER_ANIM, 10, NULL);
        ShowWindow(g_hSearch, SW_HIDE);
        SetFocus(g_hMain);
        Repaint();
    }
    else DoRemove(uid);
}

static void ShowInFolder(unsigned uid)
{
    Game* g = GameByUid(uid);
    if (!g) return;
    if (FileExists(g->exe))
    {
        std::wstring args = L"/select,\"" + g->exe + L"\"";
        ShellExecuteW(g_hMain, L"open", L"explorer.exe", args.c_str(), NULL, SW_SHOWNORMAL);
    }
    else if (DirExists(DirOf(g->exe)))
        ShellExecuteW(g_hMain, L"open", DirOf(g->exe).c_str(), NULL, NULL, SW_SHOWNORMAL);
    else
        ShowToast(L"The game's directory could not be found.", true);
}

static void CopyText(const std::wstring& s)
{
    if (!OpenClipboard(g_hMain)) return;
    EmptyClipboard();
    size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem)
    {
        void* p = GlobalLock(mem);
        if (p)
        {
            memcpy(p, s.c_str(), bytes);
            GlobalUnlock(mem);
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        }
        else GlobalFree(mem);
    }
    CloseClipboard();
}

static void ShowGameMenu(unsigned uid, POINT screen, bool full)
{
    Game* g = GameByUid(uid);
    if (!g) return;
    g_menuUid = uid;
    HMENU m = CreatePopupMenu();
    if (full)
    {
        AppendMenuW(m, MF_STRING | (CanLaunch(*g) ? 0 : MF_GRAYED), CMD_PLAY, L"Play\tEnter");
        AppendMenuW(m, MF_STRING, CMD_EDIT, L"Edit details...\tF2");
        AppendMenuW(m, MF_STRING, CMD_FAV, g->favorite ? L"Remove from favorites\tF" : L"Add to favorites\tF");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        SetMenuDefaultItem(m, CMD_PLAY, FALSE);
    }
    AppendMenuW(m, MF_STRING, CMD_COVER, L"Change cover...");
    AppendMenuW(m, MF_STRING | (g->cover.empty() ? MF_GRAYED : 0), CMD_COVER_AUTO, L"Use automatic cover");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | (IsUri(g->exe) ? MF_GRAYED : 0), CMD_FOLDER, L"Show in folder");
    AppendMenuW(m, MF_STRING, CMD_COPY, L"Copy executable path");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, CMD_REMOVE, L"Remove from library...\tDel");
    TrackPopupMenu(m, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON, screen.x, screen.y, 0, g_hMain, NULL);
    DestroyMenu(m);
}

static void ShowSortMenu(const RECT& anchor)
{
    POINT pt = { anchor.left, anchor.bottom + S(6) };
    ClientToScreen(g_hMain, &pt);
    HMENU m = CreatePopupMenu();
    for (int i = 0; i < SORT_COUNT; ++i)
        AppendMenuW(m, MF_STRING | (i == g_set.sortMode ? MF_CHECKED : 0) | (g_set.filter == F_RECENT ? MF_GRAYED : 0),
                    CMD_SORT_FIRST + i, kSortNames[i]);
    TrackPopupMenu(m, TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, g_hMain, NULL);
    DestroyMenu(m);
}

static void OpenSettings()
{
    g_overlay = OV_SETTINGS;
    g_overlayProgress = 0.0f;
    g_overlayStartTick = GetTickCount();
    SetTimer(g_hMain, TIMER_ANIM, 10, NULL);
    ShowWindow(g_hSearch, SW_HIDE);
    SetFocus(g_hMain);
    Repaint();
}

static void CloseOverlay()
{
    g_overlay = OV_NONE;
    g_confirmUid = 0;
    UpdateSearchVisibility();
    Repaint();
}

static void SettingsChanged(bool coversToo)
{
    ApplyTheme();
    if (coversToo) ClearCovers();
    SaveSettings();
    UpdateWindowIcon();
    if (g_hSearch) InvalidateRect(g_hSearch, NULL, TRUE);
    Repaint();
}

static void PreviewCustomAccent()
{
    ApplyTheme();
    UpdateWindowIcon();
    if (g_hSearch) InvalidateRect(g_hSearch, NULL, TRUE);
    Repaint();
}
static void SetCustomHueAtX(int x)
{
    int width = g_accentSlider.right - g_accentSlider.left;
    if (width <= 1) return;
    int offset = ClampI(x - g_accentSlider.left, 0, width - 1);
    double hue = 360.0 * (double)offset / (double)width;
    g_set.customAccent = (int)ToDw(HueColor(hue));
    g_set.accent = ACCENT_COUNT;
    PreviewCustomAccent();
}

static void ToggleFullscreen()
{
    DWORD style = GetWindowLongW(g_hMain, GWL_STYLE);
    if (!g_fullscreen)
    {
        MONITORINFO mi;
        mi.cbSize = sizeof(mi);
        g_wpPrev.length = sizeof(g_wpPrev);
        if (GetWindowPlacement(g_hMain, &g_wpPrev) &&
            GetMonitorInfoW(MonitorFromWindow(g_hMain, MONITOR_DEFAULTTOPRIMARY), &mi))
        {
            g_fullscreen = true;
            SetWindowLongW(g_hMain, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
            SetWindowPos(g_hMain, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                         mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                         SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        }
    }
    else
    {
        g_fullscreen = false;
        SetWindowLongW(g_hMain, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(g_hMain, &g_wpPrev);
        SetWindowPos(g_hMain, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
}

// Header button / Ctrl+I: hide the panel, or bring it back in the mode it was in.
static void TogglePanel()
{
    if (PanelVisible())
    {
        if (g_set.panelMode != PANEL_HIDDEN) g_set.panelPrev = g_set.panelMode;
        g_set.panelMode = PANEL_HIDDEN;
    }
    else
    {
        g_set.panelMode = g_set.panelPrev == PANEL_ALWAYS ? PANEL_ALWAYS : PANEL_SELECTED;
        if (g_set.panelMode == PANEL_SELECTED && !GameByUid(g_selUid))
        {
            if (g_view.empty()) g_set.panelMode = PANEL_ALWAYS;   // nothing to select: show the overview
            else g_selUid = g_games[g_view[0]].uid;
        }
    }
    SaveSettings();
    Relayout();
    EnsureVisible(g_selUid);
}

static void OnClick(int id, int data, POINT pt)
{
    switch (id)
    {
    case H_ADD: case H_EMPTY_ADD: AddGame(L""); break;
    case H_NAV:
        g_set.filter = data;
        g_gridScroll.pos = g_gridScroll.target = 0;
        SaveSettings();
        RebuildView();
        break;
    case H_SETTINGS: OpenSettings(); break;
    case H_NOWPLAYING: Select((unsigned)data); break;
    case H_SORT:
    {
        for (size_t i = 0; i < g_hots.size(); ++i)
            if (g_hots[i].id == H_SORT) { ShowSortMenu(g_hots[i].r); break; }
        break;
    }
    case H_SIZE:
        if (g_set.coverSize != data) { g_set.coverSize = data; SettingsChanged(true); EnsureVisible(g_selUid); }
        break;
    case H_CARD: Select((unsigned)data); break;
    case H_CARD_PLAY: Select((unsigned)data); LaunchGame((unsigned)data); break;
    case H_CARD_FAV: ToggleFavorite((unsigned)data); break;
    case H_GRID_BG: Select(0); break;
    case H_CLEAR_SEARCH: SetWindowTextW(g_hSearch, L""); break;
    case H_P_PLAY: LaunchGame(g_selUid); break;
    case H_P_FAV: ToggleFavorite(g_selUid); break;
    case H_P_EDIT: EditGame(g_selUid); break;
    case H_P_FOLDER: ShowInFolder(g_selUid); break;
    case H_P_COVER: case H_P_SETCOVER: ChangeCover(g_selUid); break;
    case H_P_MORE:
    {
        POINT s = pt;
        ClientToScreen(g_hMain, &s);
        ShowGameMenu(g_selUid, s, false);
        break;
    }
    case H_P_RECENT: Select((unsigned)data); break;
    case H_PANEL_TOGGLE: TogglePanel(); break;
    case H_PANEL_CLOSE:
        if (g_set.panelMode == PANEL_SELECTED) Select(0);
        else TogglePanel();
        break;
    case H_SET_PANEL:
        g_set.panelMode = data;
        if (data != PANEL_HIDDEN) g_set.panelPrev = data;
        SettingsChanged(false);
        Relayout();
        break;
    case H_OV_BG: if (g_overlay == OV_SETTINGS || g_overlay == OV_CONFIRM) CloseOverlay(); break;
    case H_OV_CLOSE: case H_SET_DONE: CloseOverlay(); break;
    case H_SET_ACCENT: g_set.accent = data; SettingsChanged(true); break;
    case H_SET_HUE:
    {
        int width = g_accentSlider.right - g_accentSlider.left;
        if (width > 0)
        {
            double hue = 360.0 * (double)ClampI(pt.x - g_accentSlider.left, 0, width) / width;
            g_set.customAccent = (int)ToDw(HueColor(hue));
            g_set.accent = ACCENT_COUNT;
            PreviewCustomAccent();
        }
        break;
    }
    case H_SET_THEME:
        if (g_set.theme != data) {
            g_set.theme = data; SettingsChanged(true);
            g_themeFade = 150; SetTimer(g_hMain, TIMER_ANIM, 15, NULL);
        }
        break;
    case H_SET_SIZE: g_set.coverSize = data; SettingsChanged(true); break;
    case H_SET_TOGGLE:
        if (data < 0 || data >= 4) break;
        if (g_togglePosition[data] < 0.0f)
            g_togglePosition[data] = BehaviourToggleValue(data) ? 1.0f : 0.0f;
        SetBehaviourToggleValue(data, !BehaviourToggleValue(data));
        SetTimer(g_hMain, TIMER_ANIM, 15, NULL);
        SettingsChanged(false);
        break;
    case H_SET_RESET:
    {
        Settings d;
        DefaultSettings(d);
        // Keep each switch aligned with the live value, then animate toward defaults.
        for (int i = 0; i < 4; ++i)
            if (g_togglePosition[i] < 0.0f)
                g_togglePosition[i] = BehaviourToggleValue(i) ? 1.0f : 0.0f;
        d.winX = g_set.winX; d.winY = g_set.winY; d.winW = g_set.winW; d.winH = g_set.winH; d.winMax = g_set.winMax;
        d.filter = g_set.filter;
        g_set = d;
        SetTimer(g_hMain, TIMER_ANIM, 15, NULL);
        SettingsChanged(true);
        RebuildView();
        break;
    }
    case H_CONF_CANCEL: CloseOverlay(); break;
    case H_CONF_OK: { unsigned uid = g_confirmUid; CloseOverlay(); DoRemove(uid); break; }
    }
}

// ===========================================================================
// Main window procedure
// ===========================================================================

// The area a settings / edit sheet (with its shadow) can touch. Used to invalidate just
// that region while the sheet animates instead of the whole window.
static bool OverlayDirtyRect(RECT& out)
{
    if (!g_hMain) return false;
    RECT client;
    GetClientRect(g_hMain, &client);
    RECT panel;
    const int margin = S(56);
    if (g_overlay == OV_EDIT && g_editDlg)
    {
        panel.left = g_editDlg->x;
        panel.top = g_editDlg->y;
        panel.right = panel.left + g_editDlg->width;
        panel.bottom = panel.top + g_editDlg->height;
    }
    else if (g_overlay == OV_SETTINGS)
    {
        panel = SheetRect(std::min(S(700), (int)(client.right - client.left) - S(24)),
                          g_shortH ? S(680) : S(940));
    }
    else return false;
    out.left   = std::max<LONG>(client.left,   (LONG)panel.left   - (LONG)margin);
    out.top    = std::max<LONG>(client.top,    (LONG)panel.top    - (LONG)margin);
    out.right  = std::min<LONG>(client.right,  (LONG)panel.right  + (LONG)margin);
    out.bottom = std::min<LONG>(client.bottom, (LONG)panel.bottom + (LONG)margin);
    return out.right > out.left && out.bottom > out.top;
}

static void UpdateHover(POINT p)
{
    const Hot* h = HotAt(p);
    int id = h ? h->id : H_NONE, data = h ? h->data : -1;
    if (id == g_hoverId && data == g_hoverData) return;
    for (size_t i = 0; i < g_hots.size(); ++i)
        if ((g_hots[i].id == g_hoverId && g_hots[i].data == g_hoverData) || (g_hots[i].id == id && g_hots[i].data == data))
            RepaintRect(g_hots[i].vis);
    g_hoverId = id;
    g_hoverData = data;
    if (id != H_NONE) { g_buttonAnimId = id; g_buttonAnimData = data; }
    SetTimer(g_hMain, TIMER_ANIM, 15, NULL);
}

static void ClearHover()
{
    if (g_hoverId == H_NONE) return;
    for (size_t i = 0; i < g_hots.size(); ++i)
        if (g_hots[i].id == g_hoverId && g_hots[i].data == g_hoverData) RepaintRect(g_hots[i].vis);
    g_hoverId = H_NONE;
    g_hoverData = -1;
    SetTimer(g_hMain, TIMER_ANIM, 15, NULL);
}

static void MoveSelection(int delta)
{
    if (g_view.empty()) return;
    int i = ViewIndexOf(g_selUid);
    int n = (int)g_view.size();
    if (i < 0) i = 0;
    else i = ClampI(i + delta, 0, n - 1);
    Select(g_games[g_view[i]].uid);
}

static void SetCaptionHover(int code)
{
    if (code == g_capHover) return;
    g_capHover = code;
    InvalidateRect(g_hMain, &g_rcTitle, FALSE);
}

static LRESULT CALLBACK SearchSubProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_KEYDOWN:
        if (wp == VK_DOWN || wp == VK_RETURN || wp == VK_TAB)
        {
            SetFocus(g_hMain);
            if (!g_view.empty() && (wp != VK_TAB || !g_selUid) && ViewIndexOf(g_selUid) < 0) Select(g_games[g_view[0]].uid);
            return 0;
        }
        if (wp == VK_ESCAPE)
        {
            if (GetWindowTextLengthW(h) > 0) SetWindowTextW(h, L"");
            else SetFocus(g_hMain);
            return 0;
        }
        break;
    case WM_CHAR:
        if (wp == L'\r' || wp == 27 || wp == L'\t') return 0;   // no beep
        break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    {
        LRESULT r = CallWindowProcW(g_oldSearchProc, h, msg, wp, lp);
        InvalidateRect(h, NULL, TRUE);
        RepaintRect(g_rcSearch);
        if (msg == WM_KILLFOCUS && !g_set.showSearch && GetWindowTextLengthW(h) == 0) UpdateSearchVisibility();
        return r;
    }
    case WM_PAINT:
    {
        LRESULT r = CallWindowProcW(g_oldSearchProc, h, msg, wp, lp);
        if (GetWindowTextLengthW(h) == 0)
        {
            HDC dc = GetDC(h);
            RECT rc;
            GetClientRect(h, &rc);
            rc.left += 1;
            HGDIOBJ old = SelectObject(dc, g_fBody);
            SetTextColor(dc, T.faint);
            SetBkMode(dc, TRANSPARENT);
            DrawTextW(dc, L"Search your library", -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, old);
            ReleaseDC(h, dc);
        }
        return r;
    }
    }
    return CallWindowProcW(g_oldSearchProc, h, msg, wp, lp);
}

static LRESULT CALLBACK MainProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_CREATE:
    {
        g_hMain = h;
        StyleBorderless(h);
        g_hSearch = MakeEdit(h, 101, ES_AUTOHSCROLL);
        g_oldSearchProc = (WNDPROC)SetWindowLongPtrW(g_hSearch, GWLP_WNDPROC, (LONG_PTR)SearchSubProc);
        UpdateSearchVisibility();
        DragAcceptFiles(h, TRUE);
        LoadGames();
        RebuildView();
        UpdateWindowIcon();
        SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        return 0;
    }

    case WM_NCCALCSIZE:
        if (wp)
        {
            NCCALCSIZE_PARAMS* p = (NCCALCSIZE_PARAMS*)lp;
            if (IsZoomed(h) && !g_fullscreen)
            {
                int fx = GetSystemMetrics(SM_CXFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
                int fy = GetSystemMetrics(SM_CYFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
                p->rgrc[0].left += fx;
                p->rgrc[0].right -= fx;
                p->rgrc[0].top += fy;
                p->rgrc[0].bottom -= fy;
            }
            return 0;
        }
        break;

    case WM_NCACTIVATE:
        return DefWindowProcW(h, msg, wp, -1);

    case WM_NCHITTEST:
    {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(h, &p);
        if (g_overlay == OV_EDIT) return HTCLIENT;
        RECT rc;
        GetClientRect(h, &rc);
        if (!IsZoomed(h) && !g_fullscreen)
        {
            int b = S(6);
            bool l = p.x < b, r = p.x >= rc.right - b, t = p.y < b, bt = p.y >= rc.bottom - b;
            if (t && l) return HTTOPLEFT;
            if (t && r) return HTTOPRIGHT;
            if (bt && l) return HTBOTTOMLEFT;
            if (bt && r) return HTBOTTOMRIGHT;
            if (l) return HTLEFT;
            if (r) return HTRIGHT;
            if (t) return HTTOP;
            if (bt) return HTBOTTOM;
        }
        if (PtInRect(&g_rcClose, p)) return HTCLOSE;
        if (PtInRect(&g_rcMax, p)) return HTMAXBUTTON;
        if (PtInRect(&g_rcMin, p)) return HTMINBUTTON;
        if (p.y < S(TITLE_H) && !(SearchShown() && PtInRect(&g_rcSearch, p)) && g_overlay == OV_NONE && !g_fullscreen) return HTCAPTION;
        return HTCLIENT;
    }

    case WM_NCMOUSEMOVE:
    {
        int code = (int)wp;
        SetCaptionHover(code == HTMINBUTTON || code == HTMAXBUTTON || code == HTCLOSE ? code : 0);
        ClearHover();
        TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE | TME_NONCLIENT, h, 0 };
        TrackMouseEvent(&t);
        if (g_capHover) return 0;
        break;
    }
    case WM_NCMOUSELEAVE:
        SetCaptionHover(0);
        g_capPressed = 0;
        return 0;
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
        if (wp == HTMINBUTTON || wp == HTMAXBUTTON || wp == HTCLOSE)
        {
            g_capPressed = (int)wp;
            InvalidateRect(h, &g_rcTitle, FALSE);
            return 0;
        }
        break;
    case WM_NCLBUTTONUP:
        if (wp == HTMINBUTTON || wp == HTMAXBUTTON || wp == HTCLOSE)
        {
            int code = (int)wp;
            bool fire = g_capPressed == code;
            g_capPressed = 0;
            InvalidateRect(h, &g_rcTitle, FALSE);
            if (fire)
            {
                if (code == HTMINBUTTON) ShowWindow(h, SW_MINIMIZE);
                else if (code == HTMAXBUTTON)
                {
                    if (g_fullscreen) ToggleFullscreen();
                    else ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE);
                }
                else PostMessageW(h, WM_CLOSE, 0, 0);
            }
            return 0;
        }
        break;

    case WM_SIZE:
        if (wp != SIZE_MINIMIZED)
        {
            Layout(LOWORD(lp), HIWORD(lp));
            if (g_editDlg) PositionEditOverlay();
            Repaint();
            if (g_hSearch) InvalidateRect(g_hSearch, NULL, TRUE);
        }
        return 0;

    case WM_GETMINMAXINFO:
    {
        MINMAXINFO* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = S(720);    // fits an 800x600 screen with room to spare
        mm->ptMinTrackSize.y = S(520);
        // Maximise exactly onto the work area (plus the hidden frame that WM_NCCALCSIZE
        // trims off), so the taskbar stays visible and nothing hangs off-screen.
        MONITORINFO mi;
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi))
        {
            int fx = GetSystemMetrics(SM_CXFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
            int fy = GetSystemMetrics(SM_CYFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
            mm->ptMaxPosition.x = mi.rcWork.left - mi.rcMonitor.left - fx;
            mm->ptMaxPosition.y = mi.rcWork.top - mi.rcMonitor.top - fy;
            mm->ptMaxSize.x = (mi.rcWork.right - mi.rcWork.left) + 2 * fx;
            mm->ptMaxSize.y = (mi.rcWork.bottom - mi.rcWork.top) + 2 * fy;
        }
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        ++g_coverClock;   // covers requested from here on are protected from eviction this frame
        BeginCoverBudget();
        g_coverPending = false;
        {
            Canvas cv(hdc, ps.rcPaint, ps.rcPaint.left, ps.rcPaint.top);
            PaintScene(cv);
        }
        EndPaint(h, &ps);
        if (g_coverPending) SetTimer(h, TIMER_COVERS, 16, NULL);   // finish deferred covers next frame
        return 0;
    }

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == g_hSearch)
        {
            SetTextColor((HDC)wp, T.text);
            SetBkColor((HDC)wp, T.raised);
            SetBkMode((HDC)wp, OPAQUE);
            return (LRESULT)g_brRaised;
        }
        if (g_editDlg)
        {
            // The edit controls are real child windows over a custom-painted
            // rounded field. Force an opaque, theme-matched background for
            // every native text-control paint so Windows cannot leave its
            // default/system-colour strips behind during repaint/focus changes.
            SetTextColor((HDC)wp, T.text);
            SetBkColor((HDC)wp, T.base);
            SetBkMode((HDC)wp, OPAQUE);
            return (LRESULT)g_brBase;
        }
        break;

    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && (HWND)wp == h)
        {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(h, &p);
            if (g_editDlg)
            {
                POINT local = { p.x - g_editDlg->x, p.y - g_editDlg->y };
                SetCursor(LoadCursor(NULL, DlgButtonAt(g_editDlg, local) ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            const Hot* ht = HotAt(p);
            SetCursor(LoadCursor(NULL, ht && ht->hand ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;

    case WM_MOUSEMOVE:
    {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        SetCaptionHover(0);
        if (g_editDlg)
        {
            int hv = DlgButtonAt(g_editDlg, POINT{ p.x - g_editDlg->x, p.y - g_editDlg->y });
            if (hv != g_editDlg->hover)
            {
                g_editDlg->hover = hv;
                Repaint();
            }
            TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, h, 0 };
            TrackMouseEvent(&track);
            return 0;
        }
        if (g_accentDrag)
        {
            SetCustomHueAtX(p.x);
            return 0;
        }
        if (g_drag)
        {
            Scroller& s = g_drag == 1 ? g_gridScroll : g_panelScroll;
            float maxS = (float)std::max(0, s.content - s.view);
            float v = g_dragPos0 + (p.y - g_dragY0) * g_dragScale[g_drag - 1];
            s.pos = s.target = v < 0 ? 0 : (v > maxS ? maxS : v);
            InvalidateRect(h, g_drag == 1 ? &g_rcGrid : &g_rcPanel, FALSE);
            return 0;
        }
        UpdateHover(p);
        TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, h, 0 };
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (!g_drag) ClearHover();
        return 0;

    case WM_LBUTTONDOWN:
    {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (g_editDlg)
        {
            EditDlgState* st = g_editDlg;
            POINT local = { p.x - st->x, p.y - st->y };
            st->press = DlgButtonAt(st, local);
            if (st->press) { SetCapture(h); Repaint(); }
            for (size_t i = 0; i < st->fields.size(); ++i)
                if (PtInRect(&st->fields[i].box, local)) { SetFocus(st->fields[i].edit); break; }
            return 0;
        }
        if (SearchShown() && PtInRect(&g_rcSearch, p) && g_overlay == OV_NONE) { SetFocus(g_hSearch); return 0; }
        SetFocus(h);
        const Hot* ht = HotAt(p);
        if (!ht) return 0;
        if (ht->id == H_SET_HUE)
        {
            g_accentDrag = true;
            SetCapture(h);
            SetCustomHueAtX(p.x);
            return 0;
        }
        if (ht->id == H_GRID_THUMB || ht->id == H_PANEL_THUMB)
        {
            g_drag = ht->id == H_GRID_THUMB ? 1 : 2;
            g_dragY0 = p.y;
            g_dragPos0 = (g_drag == 1 ? g_gridScroll : g_panelScroll).pos;
            SetCapture(h);
            return 0;
        }
        g_pressId = ht->id;
        g_pressData = ht->data;
        SetCapture(h);
        RepaintRect(ht->vis);
        return 0;
    }
    case WM_LBUTTONUP:
    {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (g_editDlg)
        {
            if (!g_editDlg->press) return 0;
            EditDlgState* st = g_editDlg;
            int id = st->press;
            st->press = 0;
            if (GetCapture() == h) ReleaseCapture();
            POINT local = { p.x - st->x, p.y - st->y };
            if (DlgButtonAt(st, local) == id)
            {
                bool hasCustom = !st->pendingCover.empty();
                int kind = COVER_AUTO;
                FindCoverSource(st->preview, kind);
                if (id != DB_COVER_AUTO || hasCustom || kind == COVER_CUSTOM)
                    DlgCommand(h, st, id);
            }
            Repaint();
            return 0;
        }
        if (g_accentDrag) { g_accentDrag = false; ReleaseCapture(); ClearCovers(); SaveSettings(); Repaint(); return 0; }
        if (g_drag) { g_drag = 0; ReleaseCapture(); Repaint(); return 0; }
        int id = g_pressId, data = g_pressData;
        g_pressId = H_NONE;
        g_pressData = -1;
        if (GetCapture() == h) ReleaseCapture();
        const Hot* ht = HotAt(p);
        if (id != H_NONE && ht && ht->id == id && ht->data == data) OnClick(id, data, p);
        Repaint();
        return 0;
    }
    case WM_LBUTTONDBLCLK:
    {
        if (g_editDlg) return 0;
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        const Hot* ht = HotAt(p);
        if (ht && ht->id == H_CARD) LaunchGame((unsigned)ht->data);
        else if (ht && ht->id == H_P_COVER) ChangeCover(g_selUid);
        else if (p.y < S(TITLE_H) && !PtInRect(&g_rcSearch, p)) ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE);
        else SendMessageW(h, WM_LBUTTONDOWN, wp, lp);
        return 0;
    }
    case WM_RBUTTONUP:
    {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (g_overlay != OV_NONE) return 0;
        const Hot* ht = HotAt(p);
        unsigned uid = 0;
        if (ht && (ht->id == H_CARD || ht->id == H_CARD_PLAY || ht->id == H_CARD_FAV)) uid = (unsigned)ht->data;
        else if (PtInRect(&g_rcPanel, p)) uid = g_selUid;
        if (uid)
        {
            Select(uid);
            UpdateWindow(h);
            POINT s = p;
            ClientToScreen(h, &s);
            ShowGameMenu(uid, s, true);
        }
        return 0;
    }
    case WM_MOUSEWHEEL:
    {
        if (g_overlay != OV_NONE) return 0;
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(h, &p);
        float delta = -(float)GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA * S(110);
        if (PtInRect(&g_rcPanel, p)) ScrollTo(g_panelScroll, g_panelScroll.target + delta);
        else ScrollTo(g_gridScroll, g_gridScroll.target + delta);
        return 0;
    }

    case WM_KEYDOWN:
    {
        if (g_editDlg)
        {
            if (wp == VK_ESCAPE) CloseEditOverlay(false);
            else if (wp == VK_RETURN) DlgCommand(h, g_editDlg, DB_SAVE);
            return 0;
        }
        if (g_overlay != OV_NONE)
        {
            if (wp == VK_ESCAPE) CloseOverlay();
            else if (wp == VK_RETURN && g_overlay == OV_CONFIRM) { unsigned uid = g_confirmUid; CloseOverlay(); DoRemove(uid); }
            return 0;
        }
        switch (wp)
        {
        case VK_LEFT:  MoveSelection(-1); break;
        case VK_RIGHT: MoveSelection(1); break;
        case VK_UP:    MoveSelection(-g_gridCols); break;
        case VK_DOWN:  MoveSelection(g_gridCols); break;
        case VK_HOME:  if (!g_view.empty()) Select(g_games[g_view[0]].uid); break;
        case VK_END:   if (!g_view.empty()) Select(g_games[g_view.back()].uid); break;
        case VK_PRIOR: ScrollTo(g_gridScroll, g_gridScroll.target - g_gridScroll.view * 0.85f); break;
        case VK_NEXT:  ScrollTo(g_gridScroll, g_gridScroll.target + g_gridScroll.view * 0.85f); break;
        case VK_RETURN: LaunchGame(g_selUid); break;
        case VK_DELETE: RemoveGame(g_selUid); break;
        case VK_F2: case 'E': EditGame(g_selUid); break;
        case 'F': ToggleFavorite(g_selUid); break;
        case VK_TAB: SetFocus(g_hSearch); break;
        case VK_ESCAPE:
            if (GetWindowTextLengthW(g_hSearch) > 0) SetWindowTextW(g_hSearch, L"");
            else Select(0);
            break;
        }
        return 0;
    }

    case WM_COMMAND:
    {
        int id = LOWORD(wp);
        if (g_editDlg)
        {
            if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS)
            {
                Repaint();
                return 0;
            }
            if (HIWORD(wp) == EN_CHANGE)
            {
                if (id == ID_EXE || id == ID_DIR) g_editDlg->missingConfirmed = false;
                if (!g_editDlg->error.empty() && id == ID_EXE) g_editDlg->error.clear();
                if (id == ID_NAME || id == ID_EXE || id == ID_GENRE || id == ID_DEV)
                    SetTimer(h, 5, 350, NULL);
                Repaint();
                return 0;
            }
            if (id == IDOK) { DlgCommand(h, g_editDlg, DB_SAVE); return 0; }
            if (id == IDCANCEL) { CloseEditOverlay(false); return 0; }
            return 0; // ignore launcher commands while the editor is modal
        }
        if (id == 101 && HIWORD(wp) == EN_CHANGE)
        {
            g_gridScroll.pos = g_gridScroll.target = 0;
            RebuildView();
            return 0;
        }
        if (id >= CMD_SORT_FIRST && id < CMD_SORT_FIRST + SORT_COUNT)
        {
            g_set.sortMode = id - CMD_SORT_FIRST;
            SaveSettings();
            RebuildView();
            return 0;
        }
        unsigned uid = g_menuUid ? g_menuUid : g_selUid;
        switch (id)
        {
        case CMD_PLAY: LaunchGame(uid); break;
        case CMD_EDIT: EditGame(g_selUid); break;     // also used by automation: edits the selection
        case CMD_COVER: ChangeCover(uid); break;
        case CMD_COVER_AUTO: UseAutoCover(uid); break;
        case CMD_FAV: ToggleFavorite(uid); break;
        case CMD_FOLDER: ShowInFolder(uid); break;
        case CMD_COPY:
        {
            Game* g = GameByUid(uid);
            if (g) { CopyText(g->exe); ShowToast(L"Path copied to clipboard"); }
            break;
        }
        case CMD_REMOVE: RemoveGame(uid); break;
        case CMD_ADD: AddGame(L""); break;
        case CMD_SETTINGS: OpenSettings(); break;
        case CMD_TOGGLE_PANEL: TogglePanel(); break;
        }
        g_menuUid = 0;
        return 0;
    }

    case WM_TIMER:
        if (wp == TIMER_COVERS)
        {
            KillTimer(h, TIMER_COVERS);
            InvalidateRect(h, NULL, FALSE);
        }
        else if (wp == TIMER_TOAST)
        {
            KillTimer(h, TIMER_TOAST);
            g_toast.clear();
            Repaint();
        }
        else if (wp == TIMER_SCROLL)
        {
            bool moving = false;
            Scroller* ss[2] = { &g_gridScroll, &g_panelScroll };
            for (int i = 0; i < 2; ++i)
            {
                Scroller& s = *ss[i];
                float d = s.target - s.pos;
                if (std::fabs(d) < 0.6f) { if (s.pos != s.target) { s.pos = s.target; InvalidateRect(h, i ? &g_rcPanel : &g_rcGrid, FALSE); } continue; }
                s.pos += d * 0.28f;
                moving = true;
                InvalidateRect(h, i ? &g_rcPanel : &g_rcGrid, FALSE);
            }
            if (!moving) KillTimer(h, TIMER_SCROLL);
        }
        else if (wp == TIMER_CLOCK) Repaint();
        else if (wp == 5 && g_editDlg)
        {
            KillTimer(h, 5);
            DlgSyncPreview(g_editDlg);
            Repaint();
        }
        else if (wp == TIMER_ANIM) {
            // Each tick used to end in Repaint(), i.e. a full-window invalidate, even for
            // a button hover that only moves one control by a pixel (about 7 full repaints
            // per hover change). Now every animation reports what it dirtied and only that
            // is invalidated.
            bool active = false, full = false, sheet = false, hoverAnim = false;
            float hoverTarget = g_hoverId == H_NONE ? 0.0f : 1.0f;
            float hoverDelta = hoverTarget - g_buttonHoverProgress;
            if (std::fabs(hoverDelta) > 0.025f) {
                g_buttonHoverProgress += hoverDelta * 0.48f;
                active = true;
                hoverAnim = true;
            } else if (g_buttonHoverProgress != hoverTarget) {
                g_buttonHoverProgress = hoverTarget;
                hoverAnim = true;      // one last frame at the settled value
            }
            if (g_themeFade > 0) { g_themeFade = std::max(0, g_themeFade - 18); active = true; full = true; }
            if (g_overlay != OV_NONE && g_overlayProgress < 1.0f) {
                if (g_overlay == OV_SETTINGS || g_overlay == OV_EDIT) sheet = true;
                else full = true;      // the confirm dialog fades the whole backdrop
                // Time-based easing stays smooth even when timer messages are delayed.
                float t = (float)(GetTickCount() - g_overlayStartTick) / 190.0f;
                if (t > 1.0f) t = 1.0f;
                g_overlayProgress = t;
                if (g_editDlg) PositionEditOverlay();
                if (t >= 1.0f && g_editDlg && g_editDlg->animating) {
                    // Reveal editable controls only after the sheet is fully
                    // opaque, preventing the controls from floating above a
                    // partially faded dialog.
                    g_editDlg->animating = false;
                    for (size_t i = 0; i < g_editDlg->fields.size(); ++i) {
                        ShowWindow(g_editDlg->fields[i].edit, SW_SHOW);
                        UpdateWindow(g_editDlg->fields[i].edit);
                    }
                    SetFocus(g_editDlg->isNew && g_editDlg->working.exe.empty()
                             ? g_editDlg->hExe : g_editDlg->hName);
                }
                active = true;
            }
            for (int i = 0; i < 4; ++i) if (g_togglePosition[i] >= 0.0f) {
                bool target = BehaviourToggleValue(i);
                float goal = target ? 1.0f : 0.0f;
                float d = goal - g_togglePosition[i];
                if (std::fabs(d) < 0.008f)
                {
                    if (g_togglePosition[i] != goal) { g_togglePosition[i] = goal; sheet = true; }
                }
                else { g_togglePosition[i] += d * 0.34f; active = true; sheet = true; }
            }

            if (full) InvalidateRect(h, NULL, FALSE);
            else
            {
                RECT dirty;
                if (sheet && OverlayDirtyRect(dirty)) InvalidateRect(h, &dirty, FALSE);
                if (hoverAnim)
                    for (size_t i = 0; i < g_hots.size(); ++i)
                        if (g_hots[i].id == g_buttonAnimId && g_hots[i].data == g_buttonAnimData)
                            RepaintRect(g_hots[i].vis);
            }
            if (!active) KillTimer(h, TIMER_ANIM);
        }
        return 0;

    case WM_APP_EXITED:
        OnGameExited((unsigned)wp);
        return 0;

    case WM_DROPFILES:
    {
        HDROP drop = (HDROP)wp;
        if (g_editDlg)
        {
            wchar_t path[MAX_PATH * 4] = L"";
            if (DragQueryFileW(drop, 0, path, MAX_PATH * 4))
            {
                std::wstring file = path;
                if (IsImageFile(file)) DlgSetCover(h, g_editDlg, file);
                else if (FileExists(file))
                {
                    SetWindowTextW(g_editDlg->hExe, file.c_str());
                    if (Trim(GetText(g_editDlg->hName)).empty())
                        SetWindowTextW(g_editDlg->hName, StemOf(file).c_str());
                    DlgSyncPreview(g_editDlg);
                }
            }
            DragFinish(drop);
            return 0;
        }
        POINT pt;
        DragQueryPoint(drop, &pt);
        std::vector<std::wstring> files;
        UINT n = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);
        for (UINT i = 0; i < n; ++i)
        {
            wchar_t buf[MAX_PATH * 4];
            if (DragQueryFileW(drop, i, buf, MAX_PATH * 4) && FileExists(buf)) files.push_back(buf);
        }
        DragFinish(drop);
        const Hot* ht = HotAt(pt);
        unsigned target = 0;
        if (ht && (ht->id == H_CARD || ht->id == H_CARD_PLAY || ht->id == H_CARD_FAV)) target = (unsigned)ht->data;
        else if (PtInRect(&g_rcPanel, pt)) target = g_selUid;
        for (size_t i = 0; i < files.size(); ++i)
        {
            if (IsImageFile(files[i]))
            {
                if (target) SetCoverFromFile(target, files[i]);
                else ShowToast(L"Drop an image onto a game to set it as the cover artwork.", true);
            }
            else
            {
                AddGame(files[i]);
                break; // the in-app editor is modeless; open one dropped game at a time
            }
        }
        return 0;
    }

    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE) InvalidateLaunchCache(g_games);   // files may have moved while we were in the background
        if (!g_editDlg && LOWORD(wp) != WA_INACTIVE && GetFocus() != g_hSearch) SetFocus(h);
        Repaint();
        return 0;

    case WM_DESTROY:
    {
        if (g_editDlg) CloseEditOverlay(false);
        // credit play time for games still running, remember the window
        for (size_t i = 0; i < g_running.size(); ++i)
        {
            Game* g = GameByUid(g_running[i].uid);
            if (g) g->playSeconds += Now() - g_running[i].start;
        }
        if (!g_running.empty()) SaveGames();
        WINDOWPLACEMENT wp2;
        wp2.length = sizeof(wp2);
        if (g_fullscreen) wp2 = g_wpPrev;
        else GetWindowPlacement(h, &wp2);
        g_set.winX = wp2.rcNormalPosition.left;
        g_set.winY = wp2.rcNormalPosition.top;
        g_set.winW = wp2.rcNormalPosition.right - wp2.rcNormalPosition.left;
        g_set.winH = wp2.rcNormalPosition.bottom - wp2.rcNormalPosition.top;
        g_set.winMax = wp2.showCmd == SW_SHOWMAXIMIZED;
        SaveSettings();
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ===========================================================================
// Entry point
// ===========================================================================

static void EnableDpiAwareness()
{
    typedef BOOL (WINAPI *SetDpiAwareFn)(void);
    FARPROC p = GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDPIAware");
    SetDpiAwareFn fn = reinterpret_cast<SetDpiAwareFn>(reinterpret_cast<void*>(p));
    if (fn) fn();
}

static void CreateFonts()
{
    HDC dc = GetDC(NULL);
    g_dpi = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(NULL, dc);
    g_variableFont = FontExists(L"Segoe UI Variable Text") && FontExists(L"Segoe UI Variable Display");
    g_fBody      = MakeFont(10, FW_NORMAL);
    g_fBodySemi  = MakeFont(10, FW_SEMIBOLD);
    g_fSmall     = MakeFont(9, FW_NORMAL);
    g_fSmallSemi = MakeFont(9, FW_SEMIBOLD);
    g_fTiny      = MakeFont(7.5, FW_BOLD);
    g_fApp       = MakeFont(11, FW_SEMIBOLD, true);
    g_fH2        = MakeFont(13, FW_SEMIBOLD, true);
    g_fH1        = MakeFont(16, FW_BOLD, true);
    g_fTitle     = MakeFont(20, FW_BOLD, true);
    g_fStat      = MakeFont(14, FW_SEMIBOLD, true);
    g_fButton    = MakeFont(10.5, FW_SEMIBOLD);
    g_fTile      = MakeFont(12, FW_SEMIBOLD, true);
    dc = GetDC(NULL);
    HGDIOBJ old = SelectObject(dc, g_fBody);
    TEXTMETRICW tm;
    if (GetTextMetricsW(dc, &tm)) g_bodyFontH = tm.tmHeight;
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nShow)
{
    g_hInst = hInst;
    EnableDpiAwareness();

    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    wchar_t exePath[MAX_PATH * 4] = L"";
    GetModuleFileNameW(NULL, exePath, MAX_PATH * 4);
    g_appDir = DirOf(exePath);
    g_dataPath = g_appDir + L"\\games.dat";
    g_iniPath = g_appDir + L"\\settings.ini";

    LoadSettings();
    CreateFonts();
    ApplyTheme();
    EnableDarkMenus();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = MainProc;
    wc.lpszClassName = L"GameLauncherMain";
    RegisterClassExW(&wc);
    // Restore the last window position if it's still on a screen.
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int w = std::min(S(1400), (int)(work.right - work.left) - S(40));
    int h = std::min(S(880), (int)(work.bottom - work.top) - S(40));
    int x = work.left + ((work.right - work.left) - w) / 2;
    int y = work.top + ((work.bottom - work.top) - h) / 2;
    // Small screens (800x600, 1024x768): start maximised so nothing is wasted.
    bool smallScreen = (work.right - work.left) < S(1000) || (work.bottom - work.top) < S(700);
    bool maximise = g_set.winMax || (smallScreen && g_set.winW == 0);
    if (g_set.winW > 200 && g_set.winH > 200)
    {
        RECT saved = { g_set.winX, g_set.winY, g_set.winX + g_set.winW, g_set.winY + g_set.winH };
        if (MonitorFromRect(&saved, MONITOR_DEFAULTTONULL))
        {
            w = std::min(g_set.winW, (int)(work.right - work.left));
            h = std::min(g_set.winH, (int)(work.bottom - work.top));
        }
    }
    // Always open centred on the screen (keeping the last-used size).
    x = work.left + ((work.right - work.left) - w) / 2;
    y = work.top + ((work.bottom - work.top) - h) / 2;

    HWND hwnd = CreateWindowExW(0, L"GameLauncherMain", kAppTitle, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                x, y, w, h, NULL, NULL, hInst, NULL);
    if (!hwnd) return 1;
    ShowWindow(hwnd, maximise ? SW_SHOWMAXIMIZED : nShow);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0)
    {
        if (msg.message == WM_KEYDOWN && GetActiveWindow() == hwnd)
        {
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (msg.wParam == VK_F11) { ToggleFullscreen(); continue; }
            if (ctrl && msg.wParam == 'F' && g_overlay == OV_NONE)
            {
                ShowWindow(g_hSearch, SW_SHOW);
                SetFocus(g_hSearch);
                SendMessageW(g_hSearch, EM_SETSEL, 0, -1);
                InvalidateRect(hwnd, &g_rcTitle, FALSE);
                continue;
            }
            if (ctrl && msg.wParam == 'N') { PostMessageW(hwnd, WM_COMMAND, CMD_ADD, 0); continue; }
            if (ctrl && msg.wParam == VK_OEM_COMMA) { PostMessageW(hwnd, WM_COMMAND, CMD_SETTINGS, 0); continue; }
            if (ctrl && msg.wParam == 'I' && g_overlay == OV_NONE) { TogglePanel(); continue; }
            if (msg.wParam == VK_ESCAPE && g_overlay != OV_NONE)
            {
                if (g_editDlg) CloseEditOverlay(false);
                else CloseOverlay();
                continue;
            }
        }
        if (g_editDlg && IsDialogMessageW(hwnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}
