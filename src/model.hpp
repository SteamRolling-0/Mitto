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
    bool reduceMotion;   // snap instead of animating (also forced by the Windows animation setting)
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

// The existence check is cached: this is called for every visible card and for the
// whole library (the "Missing files" count) on every repaint, and a GetFileAttributesW
// per game per frame stalls on slow or network drives. RefreshLaunchCache() keeps the
// answers fresh; InvalidateLaunchCache() forces a new look (window activated, path edited).
static bool CanLaunch(const Game& g)
{
    if (g.launchState < 0)
    {
        g.launchState = IsUri(g.exe) || FileExists(g.exe) ? 1 : 0;
        g.launchTick = GetTickCount();
    }
    return g.launchState != 0;
}

// Called once per paint: re-checks answers older than a couple of seconds, a few games at
// a time. (They used to expire together, so one frame every 2.5 s hit the disk for the
// entire library - a visible hitch while scrolling.) Both the disk checks and the entries
// looked at are capped, so the cost per paint doesn't grow with the library; the cursor
// carries on from where the last paint stopped, so every game still gets its turn.
static void RefreshLaunchCache()
{
    static size_t cursor = 0;
    const DWORD now = GetTickCount();
    int checks = 32;
    for (size_t n = std::min<size_t>(g_games.size(), 256); n > 0 && checks > 0; --n)
    {
        if (cursor >= g_games.size()) cursor = 0;
        const Game& g = g_games[cursor++];
        if (g.launchState < 0 || (DWORD)(now - g.launchTick) < 2500) continue;
        g.launchState = -1;
        CanLaunch(g);
        --checks;
    }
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

// Every WritePrivateProfileString call rewrites the whole file, so values that are
// already on disk are skipped (a single toggle used to rewrite it 17 times).
static std::map<std::wstring, int> g_iniWritten;
static void IniPut(const wchar_t* key, int v)
{
    std::map<std::wstring, int>::iterator it = g_iniWritten.find(key);
    if (it != g_iniWritten.end() && it->second == v) return;
    if (WritePrivateProfileStringW(L"Launcher", key, ToWStr(v).c_str(), g_iniPath.c_str())) g_iniWritten[key] = v;
}

static void DefaultSettings(Settings& s)
{
    s.accent = 0; s.customAccent = (int)0x585BD8; s.theme = 0; s.coverSize = 1; s.sortMode = SORT_NAME; s.filter = F_ALL;
    s.panelMode = PANEL_SELECTED; s.panelPrev = PANEL_SELECTED;
    s.showTitles = true; s.minimizeOnPlay = false; s.confirmRemove = true; s.showSearch = true;
    s.reduceMotion = false;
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
    g_set.reduceMotion   = IniInt(L"ReduceMotion", 0) != 0;
    g_set.winX = IniInt(L"WinX", 0);
    g_set.winY = IniInt(L"WinY", 0);
    g_set.winW = IniInt(L"WinW", 0);
    g_set.winH = IniInt(L"WinH", 0);
    g_set.winMax = IniInt(L"WinMax", 0) != 0;
}

static void SaveSettings()
{
    if (!FileExists(g_iniPath)) g_iniWritten.clear();   // deleted while running: write everything again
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
    IniPut(L"ReduceMotion", g_set.reduceMotion);
    IniPut(L"WinX", g_set.winX);
    IniPut(L"WinY", g_set.winY);
    IniPut(L"WinW", g_set.winW);
    IniPut(L"WinH", g_set.winH);
    IniPut(L"WinMax", g_set.winMax);
}
