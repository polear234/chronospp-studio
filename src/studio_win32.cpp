// Chronospp Studio — Windows 桌面编辑器
// 纯 Win32 API 实现，无外部依赖，单个 exe。
//
// 编译（MinGW-w64）：
//   g++ -O2 -municode -mwindows -static -static-libgcc -static-libstdc++ \
//       src/studio_win32.cpp -o ChronosppStudio.exe \
//       -lcomctl32 -lshlwapi -lcomdlg32 -lgdi32 -luser32 -lshell32
//
// VS Code Dark+ 配色，支持语法高亮、行号、运行、编译。

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <windowsx.h>
#include <winhttp.h>
#include <urlmon.h>
#include <shellapi.h>
#include <commctrl.h>
#include <commdlg.h>
#include <richedit.h>
#include <shlwapi.h>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cstdio>
#include <cstring>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "urlmon.lib")

// 加载自定义字体文件（.ttf/.otf）。
// 用 AddFontResourceEx 把字体加载到当前进程，
// 不需要安装到系统，适合用户导入自己的字体。
bool LoadCustomFont(const std::wstring& path) {
    if (path.empty()) return false;
    // PRIVATE = 仅当前进程可见，不污染系统字体列表
    return AddFontResourceExW(path.c_str(), FR_PRIVATE, 0) != 0;
}

// ── 配色 ─────────────────────────────────
#define CLR_BG          RGB(30, 30, 30)
#define CLR_ACTIVITY    RGB(51, 51, 51)
#define CLR_SIDEBAR     RGB(37, 37, 38)   // #252526
#define CLR_TAB         RGB(45, 45, 45)   // #2D2D2D
#define CLR_TAB_ACTIVE  RGB(30, 30, 30)   // #1E1E1E
#define CLR_BORDER      RGB(60, 60, 60)   // #3C3C3C
#define CLR_SEL         RGB(38, 79, 120)  // #264F78
#define CLR_STATUS      RGB(0, 122, 204)
#define CLR_FG          RGB(204, 204, 204)
#define CLR_FG_DIM      RGB(133, 133, 133)
#define CLR_LINENUM     RGB(90, 90, 90)
#define CLR_CURLINE     RGB(40, 40, 40)
#define CLR_BRACKET     RGB(75, 75, 75)   // 括号匹配底色（对齐 GTK 版 #4B4B4B）
#define CLR_BG_OUT      RGB(30, 30, 30)   // 输出面板背景（与编辑区一致）
#define CLR_FG_EDIT     RGB(204, 204, 204) // 输出面板文字

#define CLR_KW          RGB(86, 156, 214)
#define CLR_STR         RGB(206, 145, 120)
#define CLR_NUM         RGB(181, 206, 168)
#define CLR_CMT         RGB(106, 153, 85)
#define CLR_FN          RGB(220, 220, 170)
#define CLR_TYPE        RGB(78, 201, 176)

// 尺寸与 Linux(GTK) 版逐项对齐
#define ACTIVITY_W      48      // 最左侧图标活动栏
#define SIDEBAR_W       220     // 文件树侧栏（不含活动栏）
#define GUTTER_W        52      // 行号栏
#define TABBAR_H        35      // 标签栏
#define TOOLBAR_H       36
#define STATUS_H        22
#define OUTPUT_H        160
#define PANELHEAD_H     26      // 输出面板标题栏（输出/问题/清空）
#define LINE_H_DEFAULT  19
// 实际行高按字体度量算，保证行号栏和 RichEdit 的正文严格对齐
int g_lineH = LINE_H_DEFAULT;

// ── 全局 ─────────────────────────────────
HINSTANCE g_hInst;
HWND g_hEdit;
HWND g_hMain;
HWND g_hOutput;
HFONT g_hFontMono;
HFONT g_hFontUI;
std::wstring g_filePath;
bool g_dirty = false;

// ── 多标签文档模型 ───────────────────────
struct DocW {
    std::wstring path;
    bool dirty = false;
    int cursor = 0;
    std::wstring name() const {
        if (path.empty()) return L"untitled";
        size_t p = path.find_last_of(L'\\');
        return (p == std::wstring::npos) ? path : path.substr(p + 1);
    }
};
std::vector<DocW*> g_docs;
int g_activeDoc = -1;

DocW* ActiveDoc() {
    if (g_activeDoc < 0 || g_activeDoc >= (int)g_docs.size()) return nullptr;
    return g_docs[g_activeDoc];
}

// 标签栏 / 文件树 / 查找框
HWND g_hTabBar;       // 自绘标签栏区域（用窗口接收点击）
HWND g_hSidebar;      // 文件树区域
HWND g_hFindBox;      // 查找框
std::wstring g_rootDir;
std::wstring g_lastFind, g_lastReplace;

// 错误行号
std::vector<int> g_errorLines;

// ── 设置 ────────────────────────────────
struct Settings {
    int lang = 0;              // 0=中文 1=英文
    int fontSize = 15;
    std::wstring fontFamily = L"Consolas";   // 等宽字体族名
    std::wstring customFontPath;             // 自定义字体文件路径（.ttf/.otf），留空用系统字体
    bool showLineNumbers = true;
    bool showStatusBar = true;
    bool wrapLines = false;
    bool autoSave = false;
    int tabWidth = 4;
    int theme = 0;             // 0=Dark+（VS Code 同款）1=浅色
    bool firstRun = true;      // 首启向导是否还没走过
};
Settings g_settings;

std::wstring ConfigPath() {
    wchar_t buf[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"APPDATA", buf, MAX_PATH);
    if (n == 0) return L"settings.ini";
    return std::wstring(buf) + L"\\ChronosppStudio\\settings.ini";
}

void SaveSettings() {
    std::wstring path = ConfigPath();
    // 建目录
    size_t slash = path.find_last_of(L'\\');
    if (slash != std::wstring::npos) {
        std::wstring dir = path.substr(0, slash);
        CreateDirectoryW(dir.c_str(), nullptr);
    }
    FILE* f = _wfopen(path.c_str(), L"w, ccs=UTF-8");
    if (!f) return;
    fwprintf(f, L"lang=%d\n", g_settings.lang);
    fwprintf(f, L"fontSize=%d\n", g_settings.fontSize);
    // 必须用 %ls（宽字符串）。MinGW 的 fwprintf 里 %s 指的是 char*，
    // 传 wchar_t* 会按单字节读，遇到第一个 \0 就截断——
    // 曾导致 "Consolas" 存成 "C"。glibc 把 %s 当宽字符，所以 Linux 上没暴露。
    fwprintf(f, L"fontFamily=%ls\n", g_settings.fontFamily.c_str());
    fwprintf(f, L"customFontPath=%ls\n", g_settings.customFontPath.c_str());
    fwprintf(f, L"showLineNumbers=%d\n", g_settings.showLineNumbers ? 1 : 0);
    fwprintf(f, L"showStatusBar=%d\n", g_settings.showStatusBar ? 1 : 0);
    fwprintf(f, L"wrapLines=%d\n", g_settings.wrapLines ? 1 : 0);
    fwprintf(f, L"autoSave=%d\n", g_settings.autoSave ? 1 : 0);
    fwprintf(f, L"tabWidth=%d\n", g_settings.tabWidth);
    fwprintf(f, L"theme=%d\n", g_settings.theme);
    fwprintf(f, L"firstRun=%d\n", g_settings.firstRun ? 1 : 0);
    fclose(f);
}

void LoadSettings() {
    std::wstring path = ConfigPath();
    FILE* f = _wfopen(path.c_str(), L"r, ccs=UTF-8");
    if (!f) return;
    wchar_t line[256];
    while (fgetws(line, 256, f)) {
        std::wstring l(line);
        size_t eq = l.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring k = l.substr(0, eq);
        int v = _wtoi(l.substr(eq+1).c_str());
        if (k == L"lang") g_settings.lang = v;
        else if (k == L"fontSize") g_settings.fontSize = v;
        else if (k == L"fontFamily") { size_t e2 = l.find_last_not_of(L"\r\n"); g_settings.fontFamily = l.substr(eq+1, e2-eq); }
        else if (k == L"customFontPath") { size_t e2 = l.find_last_not_of(L"\r\n"); g_settings.customFontPath = l.substr(eq+1, e2-eq); }
        else if (k == L"showLineNumbers") g_settings.showLineNumbers = (v == 1);
        else if (k == L"showStatusBar") g_settings.showStatusBar = (v == 1);
        else if (k == L"wrapLines") g_settings.wrapLines = (v == 1);
        else if (k == L"autoSave") g_settings.autoSave = (v == 1);
        else if (k == L"tabWidth") g_settings.tabWidth = v;
        else if (k == L"theme") g_settings.theme = v;
        else if (k == L"firstRun") g_settings.firstRun = (v == 1);
    }
    fclose(f);
}

const wchar_t* KEYWORDS[] = {
    L"let", L"const", L"fn", L"if", L"else", L"elif", L"while", L"for",
    L"in", L"return", L"break", L"continue", L"import", L"export", L"as",
    L"try", L"catch", L"throw", L"class", L"new", L"this", L"super",
    L"true", L"false", L"nil", L"null", L"and", L"or", L"not", L"traveller",
    nullptr
};
const wchar_t* TYPES[] = {
    L"int", L"float", L"string", L"str", L"bool", L"void", L"any",
    L"array", L"hash", nullptr
};

bool IsKeyword(const std::wstring& w) {
    for (int i = 0; KEYWORDS[i]; ++i) if (w == KEYWORDS[i]) return true;
    return false;
}
bool IsType(const std::wstring& w) {
    for (int i = 0; TYPES[i]; ++i) if (w == TYPES[i]) return true;
    return false;
}
bool IsIdentChar(wchar_t c) {
    return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
           (c >= L'0' && c <= L'9') || c == L'_' || c > 127;
}

// ── 文本读写 ─────────────────────────────
std::wstring GetEditText() {
    // RichEdit 用 WM_GETTEXT（GetWindowTextW 在跨进程和换行正规化上不可靠）
    int len = (int)SendMessageW(g_hEdit, WM_GETTEXTLENGTH, 0, 0);
    std::wstring buf(len + 1, 0);
    SendMessageW(g_hEdit, WM_GETTEXT, (WPARAM)(len + 1), (LPARAM)&buf[0]);
    buf.resize(len);
    return buf;
}

void ApplySyntaxColors();   // 前向声明

void SetEditText(const std::wstring& text) {
    SetWindowTextW(g_hEdit, text.c_str());
    g_dirty = false;
    // 换文档后立刻按新内容上色（字体格式会被 SetWindowTextW 重置）
    {
        CHARFORMAT2W cf = {};
        cf.cbSize = sizeof(cf);
        cf.dwMask = CFM_COLOR | CFM_FACE | CFM_SIZE;
        cf.crTextColor = CLR_FG;
        wcscpy_s(cf.szFaceName, L"Consolas");
        cf.yHeight = 10 * 20;   // 对齐 GTK 版 13px ≈ 10pt
        SendMessageW(g_hEdit, EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&cf);
    }
    ApplySyntaxColors();
}

void AppendOutput(const std::wstring& line) {
    int len = GetWindowTextLengthW(g_hOutput);
    SendMessageW(g_hOutput, EM_SETSEL, len, len);
    std::wstring s = line + L"\r\n";
    SendMessageW(g_hOutput, EM_REPLACESEL, FALSE, (LPARAM)s.c_str());
}

// 读文件（UTF-8 → UTF-16）
std::wstring LoadTextFile(const std::wstring& path) {
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f) return L"";
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (s.size() >= 3 && (unsigned char)s[0] == 0xEF &&
        (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) {
        s = s.substr(3);
    }
    if (s.empty()) return L"";
    int wlen = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(wlen, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], wlen);
    return w;
}

bool SaveTextFile(const std::wstring& path, const std::wstring& text) {
    if (text.empty()) {
        std::ofstream f(path.c_str(), std::ios::binary);
        return f.good();
    }
    int len = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(),
                                  nullptr, 0, nullptr, nullptr);
    std::string s(len, 0);
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), &s[0], len, nullptr, nullptr);
    std::ofstream f(path.c_str(), std::ios::binary);
    if (!f) return false;
    f.write(s.data(), s.size());
    return f.good();
}

// ── 括号匹配 ─────────────────────────────
// 按当前编辑字体重新计算行高（RichEdit 的单行高度）
void RecalcLineHeight() {
    if (!g_hEdit) return;
    HDC dc = GetDC(g_hEdit);
    HFONT old = (HFONT)SelectObject(dc, g_hFontMono);
    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(g_hEdit, dc);
    g_lineH = tm.tmHeight;
    if (g_lineH < 10) g_lineH = LINE_H_DEFAULT;
}

// ── 语法高亮 ─────────────────────────────
// 用 RichEdit 的字符格式上色，文字本身就是彩色的，
// 不再依赖「父窗口画彩色文字 + EDIT 文字隐形」那套做法。
void ApplySyntaxColors() {
    static bool busy = false;
    if (busy) return;      // 上色过程中会触发变更通知，先屏蔽掉
    busy = true;

    // 上色期间禁止重绘，避免闪烁
    SendMessageW(g_hEdit, WM_SETREDRAW, FALSE, 0);

    std::wstring text = GetEditText();
    int n = (int)text.size();

    CHARRANGE savedSel = {};
    SendMessageW(g_hEdit, EM_EXGETSEL, 0, (LPARAM)&savedSel);

    // 先把全文刷成默认前景色
    CHARFORMAT2W cf = {};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_COLOR;
    cf.crTextColor = CLR_FG;
    CHARRANGE all = {0, n};
    SendMessageW(g_hEdit, EM_EXSETSEL, 0, (LPARAM)&all);
    SendMessageW(g_hEdit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);

    auto paint = [&](int from, int to, COLORREF color) {
        if (to <= from) return;
        CHARRANGE cr = {from, to};
        cf.crTextColor = color;
        SendMessageW(g_hEdit, EM_EXSETSEL, 0, (LPARAM)&cr);
        SendMessageW(g_hEdit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    };

    int i = 0;
    while (i < n) {
        int start = i;
        COLORREF color = CLR_FG;
        bool colored = false;
        wchar_t c = text[i];

        if (c == L'/' && i + 1 < n && text[i + 1] == L'/') {
            while (i < n && text[i] != L'\n') ++i;
            color = CLR_CMT; colored = true;
        } else if (c == L'"' || c == L'\'') {
            wchar_t q = c;
            ++i;
            while (i < n) {
                if (text[i] == L'\\' && i + 1 < n) { i += 2; continue; }
                if (text[i] == q) { ++i; break; }
                if (text[i] == L'\n') break;
                ++i;
            }
            color = CLR_STR; colored = true;
        } else if (c >= L'0' && c <= L'9') {
            while (i < n && ((text[i] >= L'0' && text[i] <= L'9') ||
                   text[i] == L'.' || text[i] == L'e' || text[i] == L'E')) ++i;
            color = CLR_NUM; colored = true;
        } else if (IsIdentChar(c)) {
            while (i < n && IsIdentChar(text[i])) ++i;
            std::wstring word = text.substr(start, i - start);
            if (IsKeyword(word)) { color = CLR_KW; colored = true; }
            else if (IsType(word)) { color = CLR_TYPE; colored = true; }
            else if (i < n && text[i] == L'(') { color = CLR_FN; colored = true; }
        } else {
            ++i;
        }

        if (colored) paint(start, i, color);
    }

    // 恢复光标位置
    SendMessageW(g_hEdit, EM_EXSETSEL, 0, (LPARAM)&savedSel);
    SendMessageW(g_hEdit, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_hEdit, nullptr, FALSE);

    busy = false;
}

// ── 行号栏（在父窗口画，RichEdit 的左边留出 GUTTER_W）──
void DrawGutter(HDC hdc, RECT rc) {
    std::wstring text = GetEditText();

    CHARRANGE sel = {};
    SendMessageW(g_hEdit, EM_EXGETSEL, 0, (LPARAM)&sel);
    int caret = (int)sel.cpMin;
    if (caret > (int)text.size()) caret = (int)text.size();
    int curLine = (int)std::count(text.begin(), text.begin() + caret, L'\n');

    // 行号栏底色
    RECT g = rc;
    g.right = g.left + GUTTER_W;
    HBRUSH br = CreateSolidBrush(CLR_BG);
    FillRect(hdc, &g, br);
    DeleteObject(br);

    // 当前行高亮（行号栏里那一条）
    int lines = (int)std::count(text.begin(), text.end(), L'\n') + 1;
    if (curLine < lines) {
        RECT r = g;
        r.top = rc.top + curLine * g_lineH;
        r.bottom = r.top + g_lineH;
        HBRUSH cb = CreateSolidBrush(CLR_CURLINE);
        FillRect(hdc, &r, cb);
        DeleteObject(cb);
    }

    // 行号数字
    SetBkMode(hdc, TRANSPARENT);
    SelectObject(hdc, g_hFontMono);
    size_t pos = 0;
    for (int line = 0; line < lines && line < 100000; ++line) {
        wchar_t num[16];
        swprintf(num, 16, L"%d", line + 1);
        RECT nr = {g.left, rc.top + line * g_lineH, g.right - 12,
                   rc.top + (line + 1) * g_lineH};
        SetTextColor(hdc, line == curLine ? CLR_FG : CLR_LINENUM);
        DrawTextW(hdc, num, -1, &nr, DT_RIGHT | DT_TOP | DT_SINGLELINE);

        size_t nl = text.find(L'\n', pos);
        if (nl == std::wstring::npos) break;
        pos = nl + 1;
    }
}

// ── 标题 ─────────────────────────────────
void UpdateTitle() {
    std::wstring title = L"Chronospp Studio";
    if (!g_filePath.empty()) {
        size_t p = g_filePath.find_last_of(L"\\/");
        std::wstring name = (p == std::wstring::npos) ? g_filePath : g_filePath.substr(p + 1);
        title = name + L" — Chronospp Studio";
    }
    if (g_dirty) title = L"● " + title;
    SetWindowTextW(g_hMain, title.c_str());
}

// ── 文件对话框 ───────────────────────────
bool OpenDialog(HWND owner, std::wstring& out) {
    wchar_t buf[MAX_PATH] = L"";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Chronospp 源码\0*.chpp;*.chr;*.px\0所有文件\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return false;
    out = buf;
    return true;
}

bool SaveDialog(HWND owner, std::wstring& out) {
    wchar_t buf[MAX_PATH] = L"untitled.chpp";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Chronospp 源码\0*.chpp\0所有文件\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"chpp";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return false;
    out = buf;
    return true;
}

// ── 运行 / 编译 ──────────────────────────
std::wstring FindChpp() {
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring dir(self);
    size_t p = dir.find_last_of(L"\\/");
    if (p != std::wstring::npos) dir = dir.substr(0, p);

    std::wstring cand = dir + L"\\chpp.exe";
    if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) return cand;
    return L"chpp.exe";
}

// 同上，但只返回「确实存在」的路径；不存在返回空串。
// 给「缺 chpp 就自动下载」用，避免 FindChpp 的裸名回退掩盖缺失。
std::wstring FindChppExisting() {
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring dir(self);
    size_t p = dir.find_last_of(L"\\/");
    if (p != std::wstring::npos) dir = dir.substr(0, p);

    std::wstring cand = dir + L"\\chpp.exe";
    if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) return cand;
    return L"";
}

// Studio 自己所在目录（下载 chpp.exe 的落地位置）
std::wstring ExeDir() {
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring dir(self);
    size_t p = dir.find_last_of(L"\\/");
    if (p != std::wstring::npos) dir = dir.substr(0, p);
    return dir;
}

// ══════════════════════════════════════════
//  自更新
// ══════════════════════════════════════════

#define STUDIO_VERSION      L"1.6.0"
#define REPO_OWNER          L"polear234"
#define REPO_NAME           L"chronospp-studio"
#define UPDATE_API_URL      L"https://api.github.com/repos/polear234/chronospp-studio/releases/latest"
#define UPDATE_ASSET_NAME   L"ChronosppStudio.exe"

// 用 WinHTTP 发 GET，返回响应正文（UTF-8 转宽字符）
std::wstring HttpGet(const std::wstring& url, bool& ok) {
    ok = false;
    std::wstring result;

    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = L"";
    wchar_t path[2048] = L"";
    uc.lpszHostName = host;
    uc.dwHostNameLength = 255;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2047;

    if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc)) return result;

    HINTERNET hSession = WinHttpOpen(L"ChronosppStudio/1.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return result;

    HINTERNET hConnect = WinHttpConnect(hSession, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) { WinHttpCloseHandle(hSession); return result; }

    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path,
        nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return result;
    }

    // GitHub API 要求 User-Agent
    WinHttpAddRequestHeaders(hRequest, L"User-Agent: ChronosppStudio",
        (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
    WinHttpAddRequestHeaders(hRequest, L"Accept: application/vnd.github+json",
        (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);

    if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(hRequest, nullptr)) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return result;
    }

    DWORD statusCode = 0;
    DWORD size = sizeof(statusCode);
    WinHttpQueryHeaders(hRequest,
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &size, WINHTTP_NO_HEADER_INDEX);

    if (statusCode != 200) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return result;
    }

    std::string body;
    DWORD avail = 0;
    do {
        avail = 0;
        if (!WinHttpQueryDataAvailable(hRequest, &avail)) break;
        if (avail == 0) break;
        std::string buf(avail, 0);
        DWORD read = 0;
        if (!WinHttpReadData(hRequest, &buf[0], avail, &read)) break;
        body.append(buf.data(), read);
    } while (avail > 0);

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);

    // UTF-8 → 宽字符
    if (!body.empty()) {
        int wlen = MultiByteToWideChar(CP_UTF8, 0, body.c_str(), (int)body.size(), nullptr, 0);
        result.resize(wlen);
        MultiByteToWideChar(CP_UTF8, 0, body.c_str(), (int)body.size(), &result[0], wlen);
        ok = true;
    }
    return result;
}

// 从 JSON 里抠出某个字段的字符串值（简单实现，够用）
std::wstring JsonString(const std::wstring& json, const std::wstring& key) {
    std::wstring pat = L"\"" + key + L"\"";
    size_t p = json.find(pat);
    if (p == std::wstring::npos) return L"";
    p = json.find(L':', p);
    if (p == std::wstring::npos) return L"";
    p = json.find(L'"', p);
    if (p == std::wstring::npos) return L"";
    size_t e = p + 1;
    while (e < json.size()) {
        if (json[e] == L'\\') { e += 2; continue; }
        if (json[e] == L'"') break;
        e++;
    }
    return json.substr(p + 1, e - p - 1);
}

// 比较版本：返回 true 表示 remote 比 local 新
bool IsNewer(const std::wstring& remote, const std::wstring& local) {
    auto parse = [](const std::wstring& v) {
        std::vector<int> out;
        std::wstring s = v;
        if (!s.empty() && (s[0] == L'v' || s[0] == L'V')) s = s.substr(1);
        size_t i = 0;
        while (i < s.size()) {
            int n = 0;
            bool any = false;
            while (i < s.size() && s[i] >= L'0' && s[i] <= L'9') {
                n = n * 10 + (s[i] - L'0');
                i++;
                any = true;
            }
            out.push_back(any ? n : 0);
            while (i < s.size() && s[i] != L'.') i++;
            if (i < s.size()) i++;
        }
        return out;
    };
    auto r = parse(remote), l = parse(local);
    for (size_t i = 0; i < r.size() && i < l.size(); ++i) {
        if (r[i] != l[i]) return r[i] > l[i];
    }
    return r.size() > l.size();
}

// 下载文件到指定路径
bool DownloadFile(const std::wstring& url, const std::wstring& dest) {
    HRESULT hr = URLDownloadToFileW(nullptr, url.c_str(), dest.c_str(), 0, nullptr);
    return SUCCEEDED(hr);
}

// ══════════════════════════════════════════
//  GitHub 加速代理
// ══════════════════════════════════════════
//
// 国内直连 github.com / raw.githubusercontent.com 经常超时。
// 用户明确要求：版本号查 GitHub API，下载走 gh-proxy 加速。
//
// 策略：
//   - API 查询（api.github.com）直连，失败再走代理
//   - 二进制下载（github.com/.../releases/download/...）一律先走代理
//
// 代理只对 github 域名有意义，别把 api.github.com 以外的东西也套进去。
static const wchar_t* kGhProxyPrefix = L"https://gh-proxy.com/";

bool IsGithubUrl(const std::wstring& url) {
    return url.find(L"https://github.com/") == 0 ||
           url.find(L"https://raw.githubusercontent.com/") == 0 ||
           url.find(L"https://objects.githubusercontent.com/") == 0;
}

// 给 github URL 套上加速前缀；非 github 或已带前缀的原样返回
std::wstring WithGhProxy(const std::wstring& url) {
    if (url.find(kGhProxyPrefix) == 0) return url;
    if (!IsGithubUrl(url)) return url;
    return std::wstring(kGhProxyPrefix) + url;
}

// 下载：先直连，失败再走加速。keepDirectFirst=false 时先加速（gitHub release 二进制）。
bool DownloadFileAccel(const std::wstring& url, const std::wstring& dest,
                       bool keepDirectFirst) {
    if (!IsGithubUrl(url)) return DownloadFile(url, dest);

    auto exists = [&]() {
        WIN32_FILE_ATTRIBUTE_DATA fad;
        if (!GetFileAttributesExW(dest.c_str(), GetFileExInfoStandard, &fad)) return false;
        return (static_cast<unsigned long long>(fad.nFileSizeHigh) << 32 |
                fad.nFileSizeLow) > 0;
    };

    std::wstring proxied = WithGhProxy(url);

    if (keepDirectFirst) {
        if (DownloadFile(url, dest) && exists()) return true;
        DeleteFileW(dest.c_str());
    }
    if (DownloadFile(proxied, dest) && exists()) return true;
    DeleteFileW(dest.c_str());

    // 兜底：如果刚才没试过直连，最后再试一次
    if (!keepDirectFirst) {
        if (DownloadFile(url, dest) && exists()) return true;
        DeleteFileW(dest.c_str());
    }
    return false;
}

// ── 设置对话框 ──────────────────────────
// 用选项卡式对话框：编辑器 / 外观 / 语言 / 关于
static bool g_prefResult = false;

INT_PTR CALLBACK PrefDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_INITDIALOG: {
        // 填充当前值
        SetDlgItemTextW(hDlg, 2010, g_settings.fontFamily.c_str());
        SetDlgItemInt(hDlg, 2001, g_settings.fontSize, FALSE);
        SetDlgItemInt(hDlg, 2002, g_settings.tabWidth, FALSE);
        CheckDlgButton(hDlg, 2003, g_settings.wrapLines ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hDlg, 2004, g_settings.autoSave ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hDlg, 2005, g_settings.showLineNumbers ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hDlg, 2006, g_settings.showStatusBar ? BST_CHECKED : BST_UNCHECKED);
        CheckRadioButton(hDlg, 2007, 2008, g_settings.lang == 0 ? 2007 : 2008);
        return TRUE;
    }
    case WM_COMMAND: {
        int id = LOWORD(wParam);
        // 浏览按钮：选择自定义字体文件
        if (id == 2011) {
            wchar_t buf[MAX_PATH] = L"";
            OPENFILENAMEW ofn = {};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hDlg;
            ofn.lpstrFilter = L"字体文件 (*.ttf;*.otf)\0*.ttf;*.otf\0所有文件\0*.*\0";
            ofn.lpstrFile = buf;
            ofn.nMaxFile = MAX_PATH;
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
            if (GetOpenFileNameW(&ofn)) {
                // 加载字体并把族名填进输入框
                if (LoadCustomFont(buf)) {
                    g_settings.customFontPath = buf;
                    // 从字体文件获取族名（简单方式：用文件名去掉扩展名）
                    std::wstring name(buf);
                    size_t slash = name.find_last_of(L"\\/");
                    if (slash != std::wstring::npos) name = name.substr(slash + 1);
                    size_t dot = name.find_last_of(L'.');
                    if (dot != std::wstring::npos) name = name.substr(0, dot);
                    SetDlgItemTextW(hDlg, 2010, name.c_str());
                } else {
                    MessageBoxW(hDlg, L"字体文件加载失败", L"提示", MB_OK | MB_ICONWARNING);
                }
            }
            return TRUE;
        }
        if (id == IDOK) {
            // 读字体族名
            {
                wchar_t ff[128] = L"";
                GetDlgItemTextW(hDlg, 2010, ff, 128);
                if (ff[0]) g_settings.fontFamily = ff;
            }
            g_settings.fontSize = GetDlgItemInt(hDlg, 2001, nullptr, FALSE);
            g_settings.tabWidth = GetDlgItemInt(hDlg, 2002, nullptr, FALSE);
            g_settings.wrapLines = IsDlgButtonChecked(hDlg, 2003) == BST_CHECKED;
            g_settings.autoSave = IsDlgButtonChecked(hDlg, 2004) == BST_CHECKED;
            g_settings.showLineNumbers = IsDlgButtonChecked(hDlg, 2005) == BST_CHECKED;
            g_settings.showStatusBar = IsDlgButtonChecked(hDlg, 2006) == BST_CHECKED;
            g_settings.lang = IsDlgButtonChecked(hDlg, 2007) == BST_CHECKED ? 0 : 1;
            SaveSettings();
            g_prefResult = true;
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        if (id == IDCANCEL) {
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }
    }
    return FALSE;
}

// 用代码动态构建对话框模板（避免 .rc 文件）
void ShowPreferences(HWND owner) {
    // 构建内存里的 DLGTEMPLATE
    struct DlgBuilder {
        std::vector<BYTE> buf;
        void align() { while (buf.size() % 4) buf.push_back(0); }
        void word(WORD w) { buf.push_back(w & 0xFF); buf.push_back(w >> 8); }
        void dword(DWORD d) {
            for (int i = 0; i < 4; i++) buf.push_back((d >> (i * 8)) & 0xFF);
        }
        void wstr(const wchar_t* s) {
            if (!s) { word(0); return; }
            while (*s) { word((WORD)*s); s++; }
            word(0);
        }
        void item(int id, const wchar_t* cls, const wchar_t* text,
                  short x, short y, short cx, short cy, DWORD style) {
            align();
            dword(style);
            dword(0);
            short sx = x, sy = y, scx = cx, scy = cy;
            buf.insert(buf.end(), (BYTE*)&sx, (BYTE*)&sx + 2);
            buf.insert(buf.end(), (BYTE*)&sy, (BYTE*)&sy + 2);
            buf.insert(buf.end(), (BYTE*)&scx, (BYTE*)&scx + 2);
            buf.insert(buf.end(), (BYTE*)&scy, (BYTE*)&scy + 2);
            word((WORD)id);
            wstr(cls);
            wstr(text);
            word(0);
        }
    } b;

    // DLGTEMPLATE 头
    b.align();
    DWORD style = DS_MODALFRAME | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_SETFONT;
    b.dword(style);
    b.dword(0);
    b.word(8);      // 控件数
    b.word(0); b.word(0); b.word(340); b.word(300);  // x y cx cy
    b.wstr(nullptr);  // menu
    b.wstr(nullptr);  // class
    b.wstr(L"设置");
    b.word(9);        // 字体大小
    b.wstr(L"Microsoft YaHei UI");

    // 控件（单位：对话框单位）
    const DWORD WS_CHILD_VIS = WS_CHILD | WS_VISIBLE;
    b.item(0xFFFF, L"BUTTON", L"字体", 14, 12, 300, 10, WS_CHILD_VIS | SS_LEFT);
    b.item(0xFFFF, L"STATIC", L"字体族", 20, 28, 60, 10, WS_CHILD_VIS | SS_LEFT);
    b.item(2010, L"EDIT", L"Consolas", 90, 26, 160, 14, WS_CHILD_VIS | WS_BORDER);
    b.item(2011, L"BUTTON", L"浏览...", 256, 26, 60, 14, WS_CHILD_VIS | BS_PUSHBUTTON);
    b.item(0xFFFF, L"STATIC", L"字号", 20, 44, 60, 10, WS_CHILD_VIS | SS_LEFT);
    b.item(2001, L"EDIT", L"15", 90, 42, 50, 14, WS_CHILD_VIS | WS_BORDER | ES_NUMBER);
    b.item(2002, L"EDIT", L"4", 90, 58, 50, 14, WS_CHILD_VIS | WS_BORDER | ES_NUMBER);
    b.item(0xFFFF, L"STATIC", L"Tab 宽度", 20, 60, 60, 10, WS_CHILD_VIS | SS_LEFT);
    b.item(2003, L"BUTTON", L"自动换行", 20, 82, 150, 12, WS_CHILD_VIS | BS_AUTOCHECKBOX);
    b.item(2004, L"BUTTON", L"运行前自动保存", 20, 98, 150, 12, WS_CHILD_VIS | BS_AUTOCHECKBOX);
    b.item(2005, L"BUTTON", L"显示行号", 20, 118, 150, 12, WS_CHILD_VIS | BS_AUTOCHECKBOX);
    b.item(2006, L"BUTTON", L"显示状态栏", 20, 134, 150, 12, WS_CHILD_VIS | BS_AUTOCHECKBOX);
    b.item(2007, L"BUTTON", L"简体中文", 20, 156, 100, 12, WS_CHILD_VIS | BS_AUTORADIOBUTTON | WS_GROUP);
    b.item(2008, L"BUTTON", L"English", 130, 156, 100, 12, WS_CHILD_VIS | BS_AUTORADIOBUTTON);
    b.item(IDOK, L"BUTTON", L"确定", 180, 270, 70, 20, WS_CHILD_VIS | BS_DEFPUSHBUTTON | WS_TABSTOP);
    b.item(IDCANCEL, L"BUTTON", L"取消", 256, 270, 70, 20, WS_CHILD_VIS | WS_TABSTOP);

    // 修正控件数：必须等于上面 b.item(...) 的实际调用数（16）。
    // 写成 17 会让 Windows 多解析一个不存在的控件，读越界到缓冲区末尾之外。
    *(WORD*)(&b.buf[8]) = 16;

    g_prefResult = false;
    DialogBoxIndirectParamW(g_hInst, (LPDLGTEMPLATE)&b.buf[0], owner,
                            PrefDlgProc, 0);

    if (g_prefResult) {
        // 应用字体
        if (g_hFontMono) DeleteObject(g_hFontMono);
        g_hFontMono = CreateFontW(-g_settings.fontSize, 0, 0, 0, FW_NORMAL, 0, 0, 0,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN,
            g_settings.fontFamily.c_str());
        SendMessageW(g_hEdit, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);

        // RichEdit 的外观对齐深色主题
        SendMessageW(g_hEdit, EM_SETBKGNDCOLOR, 0, (LPARAM)CLR_BG);
        {
            CHARFORMAT2W cf = {};
            cf.cbSize = sizeof(cf);
            cf.dwMask = CFM_COLOR | CFM_FACE | CFM_SIZE;
            cf.crTextColor = CLR_FG;
            wcscpy_s(cf.szFaceName, L"Consolas");
            cf.yHeight = 10 * 20;   // 对齐 GTK 版 13px ≈ 10pt
            SendMessageW(g_hEdit, EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&cf);
        }
        // 编辑区不要默认的页边距
        // 对齐 GTK：left_margin 6 / right_margin 8
        SendMessageW(g_hEdit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                     MAKELPARAM(6, 8));
        SendMessageW(g_hOutput, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);
        InvalidateRect(owner, nullptr, TRUE);
    }
}

// ══════════════════════════════════════════
//  首启初始化向导
// ══════════════════════════════════════════
//
// 用户要求：第一次打开时引导选主题、字体、语言。
// 走完一次就把 firstRun 写进 settings.ini，之后不再打扰。
// 从「设置」菜单也能再次打开（当作完整设置面板用）。

static bool g_wizResult = false;

INT_PTR CALLBACK WizardDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_INITDIALOG: {
        CheckRadioButton(hDlg, 2101, 2102, g_settings.theme == 0 ? 2101 : 2102);
        CheckRadioButton(hDlg, 2103, 2104, g_settings.lang == 0 ? 2103 : 2104);
        SetDlgItemTextW(hDlg, 2105, g_settings.fontFamily.c_str());
        SetDlgItemInt(hDlg, 2106, g_settings.fontSize, FALSE);
        return TRUE;
    }
    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (id == IDOK) {
            // 主题
            g_settings.theme = IsDlgButtonChecked(hDlg, 2101) == BST_CHECKED ? 0 : 1;
            // 语言
            g_settings.lang = IsDlgButtonChecked(hDlg, 2103) == BST_CHECKED ? 0 : 1;
            // 字体族
            wchar_t buf[128] = L"";
            GetDlgItemTextW(hDlg, 2105, buf, 128);
            if (buf[0]) g_settings.fontFamily = buf;
            // 字号（夹到合理范围，防呆）
            BOOL okc = FALSE;
            int fs = (int)GetDlgItemInt(hDlg, 2106, &okc, FALSE);
            if (okc && fs >= 8 && fs <= 72) g_settings.fontSize = fs;

            g_settings.firstRun = false;
            SaveSettings();
            g_wizResult = true;
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        if (id == IDCANCEL) {
            // 取消也视为「不再提示」，否则每次启动都弹
            if (g_settings.firstRun) {
                g_settings.firstRun = false;
                SaveSettings();
            }
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

// 显示首启向导。返回 true 表示用户点了确定（设置已改）。
bool ShowFirstRunWizard(HWND owner, bool isFirstRun) {
    struct Builder {
        std::vector<BYTE> buf;
        void align() { while (buf.size() % 4) buf.push_back(0); }
        void word(WORD w) { buf.push_back(w & 0xFF); buf.push_back(w >> 8); }
        void dword(DWORD d) {
            for (int i = 0; i < 4; i++) buf.push_back((d >> (i * 8)) & 0xFF);
        }
        void wstr(const wchar_t* s) {
            if (!s) { word(0); return; }
            while (*s) { word((WORD)*s); s++; }
            word(0);
        }
        void item(int id, const wchar_t* cls, const wchar_t* text,
                  short x, short y, short cx, short cy, DWORD style) {
            align();
            dword(style);
            dword(0);
            short sx = x, sy = y, scx = cx, scy = cy;
            buf.insert(buf.end(), (BYTE*)&sx, (BYTE*)&sx + 2);
            buf.insert(buf.end(), (BYTE*)&sy, (BYTE*)&sy + 2);
            buf.insert(buf.end(), (BYTE*)&scx, (BYTE*)&scx + 2);
            buf.insert(buf.end(), (BYTE*)&scy, (BYTE*)&scy + 2);
            word((WORD)id);
            wstr(cls);
            wstr(text);
            word(0);
        }
    } b;

    b.align();
    DWORD style = DS_MODALFRAME | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_SETFONT;
    b.dword(style);
    b.dword(0);
    b.word(14);       // 控件数（必须与下面 b.item(...) 的调用次数一致，
                      // 不一致会导致对话框控件错位或截断）
    b.word(0); b.word(0); b.word(300); b.word(210);
    b.wstr(nullptr);
    b.wstr(nullptr);
    b.wstr(isFirstRun ? L"欢迎使用 Chronospp Studio" : L"外观与语言");
    b.word(9);
    b.wstr(L"Microsoft YaHei UI");

    const DWORD WS_CHILD_VIS = WS_CHILD | WS_VISIBLE;

    // 欢迎语
    b.item(0xFFFF, L"STATIC",
           isFirstRun ? L"第一次使用，先设一下外观和语言吧。" : L"调整外观与语言。",
           16, 12, 268, 12, WS_CHILD_VIS | SS_LEFT);

    // 主题
    b.item(0xFFFF, L"STATIC", L"主题", 16, 36, 60, 10, WS_CHILD_VIS | SS_LEFT);
    b.item(2101, L"BUTTON", L"深色（Dark+，推荐）", 80, 34, 190, 12,
           WS_CHILD_VIS | BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP);
    b.item(2102, L"BUTTON", L"浅色", 80, 50, 190, 12,
           WS_CHILD_VIS | BS_AUTORADIOBUTTON | WS_TABSTOP);

    // 字体
    b.item(0xFFFF, L"STATIC", L"字体", 16, 76, 60, 10, WS_CHILD_VIS | SS_LEFT);
    b.item(2105, L"EDIT", L"Consolas", 80, 74, 140, 14,
           WS_CHILD_VIS | WS_BORDER | WS_TABSTOP);
    b.item(0xFFFF, L"STATIC", L"字号", 232, 76, 28, 10, WS_CHILD_VIS | SS_LEFT);
    b.item(2106, L"EDIT", L"15", 258, 74, 30, 14,
           WS_CHILD_VIS | WS_BORDER | ES_NUMBER | WS_TABSTOP);
    b.item(0xFFFF, L"STATIC",
           L"等宽字体更好读。常用的：Consolas / Cascadia Mono / JetBrains Mono。",
           80, 92, 210, 20, WS_CHILD_VIS | SS_LEFT);

    // 语言
    b.item(0xFFFF, L"STATIC", L"语言", 16, 120, 60, 10, WS_CHILD_VIS | SS_LEFT);
    b.item(2103, L"BUTTON", L"简体中文", 80, 118, 100, 12,
           WS_CHILD_VIS | BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP);
    b.item(2104, L"BUTTON", L"English", 190, 118, 100, 12,
           WS_CHILD_VIS | BS_AUTORADIOBUTTON | WS_TABSTOP);

    // 提示
    b.item(0xFFFF, L"STATIC",
           isFirstRun ? L"如果同目录没有 chpp.exe，运行时会自动下载。" : L"",
           16, 146, 268, 12, WS_CHILD_VIS | SS_LEFT);

    // 按钮
    b.item(IDOK, L"BUTTON", isFirstRun ? L"开始使用" : L"确定",
           152, 176, 66, 22, WS_CHILD_VIS | BS_DEFPUSHBUTTON | WS_TABSTOP);
    b.item(IDCANCEL, L"BUTTON", isFirstRun ? L"用默认" : L"取消",
           224, 176, 60, 22, WS_CHILD_VIS | WS_TABSTOP);

    g_wizResult = false;
    DialogBoxIndirectParamW(g_hInst, (LPDLGTEMPLATE)&b.buf[0], owner,
                            WizardDlgProc, 0);
    return g_wizResult;
}

// 检查更新（异步友好版：同步执行，但显示进度）
void DoCheckUpdate() {
    AppendOutput(L"");
    AppendOutput(L"> 检查更新…");

    bool ok = false;
    std::wstring json = HttpGet(UPDATE_API_URL, ok);
    if (!ok || json.empty()) {
        AppendOutput(L"[错误] 无法连接 GitHub，检查网络");
        MessageBoxW(g_hMain,
            L"无法连接 GitHub。\n\n请检查网络，或手动访问：\n"
            L"https://github.com/polear234/chronospp-studio/releases",
            L"检查更新", MB_ICONWARNING);
        return;
    }

    std::wstring tag = JsonString(json, L"tag_name");
    if (tag.empty()) {
        AppendOutput(L"[错误] 无法解析版本信息");
        return;
    }

    std::wstring current = STUDIO_VERSION;
    AppendOutput(L"  当前版本: " + current);
    AppendOutput(L"  最新版本: " + tag);

    if (!IsNewer(tag, current)) {
        AppendOutput(L"  已是最新版本");
        MessageBoxW(g_hMain, L"当前已是最新版本。", L"检查更新", MB_ICONINFORMATION);
        return;
    }

    // 有新版本
    std::wstring msg = L"发现新版本 " + tag + L"\n\n当前版本: " + current +
                       L"\n\n是否现在下载并安装？";
    int r = MessageBoxW(g_hMain, msg.c_str(), L"发现更新",
                        MB_ICONQUESTION | MB_YESNO);
    if (r != IDYES) return;

    // 找下载链接
    std::wstring downloadUrl;
    size_t pos = 0;
    while ((pos = json.find(L"browser_download_url", pos)) != std::wstring::npos) {
        std::wstring u = JsonString(json.substr(pos - 2), L"browser_download_url");
        if (u.find(UPDATE_ASSET_NAME) != std::wstring::npos) {
            downloadUrl = u;
            break;
        }
        pos += 20;
    }

    if (downloadUrl.empty()) {
        AppendOutput(L"[错误] 找不到下载链接，请手动下载");
        MessageBoxW(g_hMain,
            L"找不到下载链接。\n\n请手动访问：\n"
            L"https://github.com/polear234/chronospp-studio/releases",
            L"检查更新", MB_ICONWARNING);
        return;
    }

    // 下载到临时目录
    wchar_t tmpDir[MAX_PATH];
    GetTempPathW(MAX_PATH, tmpDir);
    std::wstring tmpFile = std::wstring(tmpDir) + L"ChronosppStudio-new.exe";

    AppendOutput(L"  正在下载…");
    if (!DownloadFileAccel(downloadUrl, tmpFile, /*keepDirectFirst=*/false)) {
        AppendOutput(L"[错误] 下载失败");
        MessageBoxW(g_hMain, L"下载失败，请检查网络。", L"更新", MB_ICONERROR);
        return;
    }

    AppendOutput(L"  下载完成，准备替换…");

    // 拿到自己的路径
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);

    // 生成更新脚本：等本进程退出后替换，然后重启
    std::wstring batPath = std::wstring(tmpDir) + L"chronospp-update.bat";
    FILE* f = _wfopen(batPath.c_str(), L"w, ccs=UTF-8");
    if (!f) {
        AppendOutput(L"[错误] 无法创建更新脚本");
        return;
    }
    fwprintf(f,
        L"@echo off\r\n"
        L"chcp 65001 >nul\r\n"
        L"echo 正在更新 Chronospp Studio...\r\n"
        L"timeout /t 2 /nobreak >nul\r\n"
        L":retry\r\n"
        L"move /y \"%ls\" \"%ls\" >nul 2>&1\r\n"
        L"if errorlevel 1 (\r\n"
        L"  timeout /t 1 /nobreak >nul\r\n"
        L"  goto retry\r\n"
        L")\r\n"
        L"echo 更新完成，正在启动...\r\n"
        L"start \"\" \"%ls\"\r\n"
        L"del \"%%~f0\"\r\n",
        tmpFile.c_str(), self, self);
    fclose(f);

    AppendOutput(L"  即将重启完成更新…");

    // 启动脚本并退出
    ShellExecuteW(nullptr, L"open", batPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    PostMessageW(g_hMain, WM_CLOSE, 0, 0);
}

// ══════════════════════════════════════════
//  缺 chpp.exe 时自动下载
// ══════════════════════════════════════════
//
// 用户要求：版本号查 GitHub API，下载走 gh-proxy 加速。
// 流程：
//   1. 查 chronospp 主仓库 releases/latest 拿 tag
//   2. 拼出 chpp-<ver>-windows-amd64.exe（arm64 机器自动换）
//   3. 走加速下载到 Studio 同目录

#define CHPP_API_URL   L"https://api.github.com/repos/polear234/chronospp/releases/latest"

// 本机是不是 arm64
bool IsArm64() {
    SYSTEM_INFO si;
    GetNativeSystemInfo(&si);
    return si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64;
}

// 查主仓库最新版本，返回形如 "v2.3.0"；失败返回空串。
// 先直连 API，失败再走加速。
std::wstring FetchChppLatestTag() {
    bool ok = false;
    std::wstring json = HttpGet(CHPP_API_URL, ok);
    if (!ok || json.empty()) {
        json = HttpGet(WithGhProxy(CHPP_API_URL), ok);
    }
    if (!ok || json.empty()) return L"";

    std::wstring tag = JsonString(json, L"tag_name");
    // 去掉可能的引号残留
    while (!tag.empty() && (tag.front() == L'"' || tag.front() == L' ')) tag.erase(tag.begin());
    while (!tag.empty() && (tag.back() == L'"' || tag.back() == L' ')) tag.pop_back();
    return tag;
}

// 把 "v2.3.0" 转成 "2.3.0"
std::wstring StripV(const std::wstring& tag) {
    if (!tag.empty() && (tag[0] == L'v' || tag[0] == L'V')) return tag.substr(1);
    return tag;
}

// 确保 chpp.exe 存在；缺了就下载。成功返回完整路径，失败返回空串。
// quiet=true 时不弹成功提示（启动时自动调用用）。
std::wstring EnsureChpp(bool quiet) {
    std::wstring existing = FindChppExisting();
    if (!existing.empty()) return existing;

    AppendOutput(L"");
    AppendOutput(L"> 未找到 chpp.exe，正在自动获取…");

    std::wstring tag = FetchChppLatestTag();
    if (tag.empty()) {
        AppendOutput(L"[错误] 无法查询版本（GitHub API 不可达）");
        if (!quiet) {
            MessageBoxW(g_hMain,
                L"找不到 chpp.exe，且无法连接 GitHub 查询版本。\n\n"
                L"请手动下载后放到 Studio 同目录：\n"
                L"https://github.com/polear234/chronospp/releases",
                L"缺少 chpp.exe", MB_ICONWARNING);
        }
        return L"";
    }

    std::wstring ver = StripV(tag);
    std::wstring arch = IsArm64() ? L"arm64" : L"amd64";
    // 产物命名规则（见 chronospp README §9.6）：chpp-windows-<arch>.exe
    // 注意**不带版本号**，版本号只出现在 URL 的 tag 段。
    // 曾经写成 chpp-<ver>-windows-<arch>.exe，导致 404。
    std::wstring name = L"chpp-windows-" + arch + L".exe";
    std::wstring url = L"https://github.com/polear234/chronospp/releases/download/"
                       + tag + L"/" + name;

    std::wstring dest = ExeDir() + L"\\chpp.exe";
    AppendOutput(L"  版本: " + tag + L"  架构: " + arch);
    AppendOutput(L"  正在下载（走加速）…");

    // release 二进制优先走加速
    bool ok = DownloadFileAccel(url, dest, /*keepDirectFirst=*/false);
    if (!ok) {
        AppendOutput(L"[错误] 下载失败");
        if (!quiet) {
            MessageBoxW(g_hMain,
                (L"下载 chpp.exe 失败。\n\n请手动下载：\n" + url).c_str(),
                L"下载失败", MB_ICONERROR);
        }
        return L"";
    }

    // 校验确实是 PE 文件（前两字节 "MZ"），防止代理返回错误页被当成 exe
    HANDLE h = CreateFileW(dest.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        char mz[2] = {0, 0};
        DWORD read = 0;
        ReadFile(h, mz, 2, &read, nullptr);
        CloseHandle(h);
        if (!(read == 2 && mz[0] == 'M' && mz[1] == 'Z')) {
            DeleteFileW(dest.c_str());
            AppendOutput(L"[错误] 下载内容不是有效的 exe（可能被代理拦截）");
            if (!quiet) {
                std::wstring msg = L"下载到的文件不是有效的 exe，已删除。\n\n请手动下载：\n" + url;
                MessageBoxW(g_hMain, msg.c_str(), L"下载失败", MB_ICONERROR);
            }
            return L"";
        }
    }

    AppendOutput(L"  已保存到: " + dest);
    if (!quiet) {
        MessageBoxW(g_hMain,
            (L"chpp.exe 已下载（" + tag + L"）。").c_str(),
            L"完成", MB_ICONINFORMATION);
    }
    return dest;
}

void RunCapture(const std::wstring& cmdline) {
    SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, TRUE };
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) {
        AppendOutput(L"[错误] 无法创建管道");
        return;
    }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si = { sizeof(si) };
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi = {};

    std::wstring cmd = cmdline;
    BOOL ok = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        AppendOutput(L"[错误] 无法启动 chpp.exe（请确认它和本程序在同一目录）");
        return;
    }

    std::string out;
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(rd, buf, sizeof(buf) - 1, &n, nullptr) && n > 0) {
        buf[n] = 0;
        out += buf;
    }
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, 30000);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    if (!out.empty()) {
        int wlen = MultiByteToWideChar(CP_UTF8, 0, out.c_str(), (int)out.size(), nullptr, 0);
        std::wstring w(wlen, 0);
        MultiByteToWideChar(CP_UTF8, 0, out.c_str(), (int)out.size(), &w[0], wlen);
        AppendOutput(w);
    }
    if (code != 0) {
        wchar_t msg[64];
        swprintf(msg, 64, L"[退出码 %lu]", code);
        AppendOutput(msg);
    }
}

// ── 调试器 ──────────────────────────────
// 和 chpp 调试模式双向通信：后台线程读 stdout 追加到输出面板，
// 主线程通过 DbgSend 写命令到 stdin。

HANDLE g_dbgIn  = INVALID_HANDLE_VALUE;   // 我们写（子进程 stdin）
HANDLE g_dbgOut = INVALID_HANDLE_VALUE;   // 我们读（子进程 stdout/stderr）
HANDLE g_dbgProc = nullptr;
HANDLE g_dbgThread = nullptr;
volatile bool g_dbgActive = false;
HWND g_hDbgBar = nullptr;

struct DbgReadArg {
    HANDLE out;
};

DWORD WINAPI DbgReadThread(LPVOID param) {
    HANDLE out = ((DbgReadArg*)param)->out;
    delete (DbgReadArg*)param;

    char buf[4096];
    DWORD n = 0;
    std::string partial;
    while (ReadFile(out, buf, sizeof(buf) - 1, &n, nullptr) && n > 0) {
        buf[n] = 0;
        partial += std::string(buf, n);
        // 按行推进，避免长输出堵住
        size_t pos;
        while ((pos = partial.find('\n')) != std::string::npos) {
            std::string line = partial.substr(0, pos);
            partial.erase(0, pos + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            int wlen = MultiByteToWideChar(CP_UTF8, 0, line.c_str(), (int)line.size(), nullptr, 0);
            std::wstring w(wlen, 0);
            MultiByteToWideChar(CP_UTF8, 0, line.c_str(), (int)line.size(), &w[0], wlen);
            // 追加输出要走 UI 线程，这里直接发消息（WM_APP+10 处理）
            std::wstring* payload = new std::wstring(w);
            PostMessageW(g_hMain, WM_APP + 10, 0, (LPARAM)payload);
        }
    }
    if (!partial.empty()) {
        int wlen = MultiByteToWideChar(CP_UTF8, 0, partial.c_str(), (int)partial.size(), nullptr, 0);
        std::wstring w(wlen, 0);
        MultiByteToWideChar(CP_UTF8, 0, partial.c_str(), (int)partial.size(), &w[0], wlen);
        std::wstring* payload = new std::wstring(w);
        PostMessageW(g_hMain, WM_APP + 10, 0, (LPARAM)payload);
    }
    return 0;
}

void DbgSend(const char* cmd) {
    if (!g_dbgActive || g_dbgIn == INVALID_HANDLE_VALUE) return;
    std::string line = std::string(cmd) + "\n";
    DWORD written = 0;
    WriteFile(g_dbgIn, line.data(), (DWORD)line.size(), &written, nullptr);
}

void DbgStop() {
    if (g_dbgIn != INVALID_HANDLE_VALUE) {
        CloseHandle(g_dbgIn);
        g_dbgIn = INVALID_HANDLE_VALUE;
    }
    if (g_dbgOut != INVALID_HANDLE_VALUE) {
        CloseHandle(g_dbgOut);
        g_dbgOut = INVALID_HANDLE_VALUE;
    }
    if (g_dbgProc) {
        CloseHandle(g_dbgProc);
        g_dbgProc = nullptr;
    }
    if (g_dbgThread) {
        CloseHandle(g_dbgThread);
        g_dbgThread = nullptr;
    }
    g_dbgActive = false;
    if (g_hDbgBar) EnableWindow(g_hDbgBar, FALSE);
}

void DoDebug() {
    if (g_filePath.empty()) {
        MessageBoxW(g_hMain, L"请先保存文件再调试。", L"调试", MB_ICONINFORMATION);
        return;
    }
    if (g_dirty) SaveTextFile(g_filePath, GetEditText());
    DbgStop();

    AppendOutput(L"");
    AppendOutput(L"> 调试 " + g_filePath + L"（F6 继续 / F7 单步 / F8 进入）");

    SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, TRUE };
    HANDLE childInRd = INVALID_HANDLE_VALUE, childOutWr = INVALID_HANDLE_VALUE;
    if (!CreatePipe(&childInRd, &g_dbgIn, &sa, 0)) {
        AppendOutput(L"[错误] 无法创建输入管道");
        return;
    }
    if (!CreatePipe(&g_dbgOut, &childOutWr, &sa, 0)) {
        CloseHandle(childInRd);
        if (g_dbgIn != INVALID_HANDLE_VALUE) { CloseHandle(g_dbgIn); g_dbgIn = INVALID_HANDLE_VALUE; }
        AppendOutput(L"[错误] 无法创建输出管道");
        return;
    }
    SetHandleInformation(g_dbgIn, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(g_dbgOut, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si = { sizeof(si) };
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = childInRd;
    si.hStdOutput = childOutWr;
    si.hStdError = childOutWr;
    PROCESS_INFORMATION pi = {};

    std::wstring dbgChpp = EnsureChpp(false);
    if (dbgChpp.empty()) {
        DbgStop();
        AppendOutput(L"[错误] 缺少 chpp.exe，且自动获取失败");
        return;
    }
    std::wstring cmd = L"\"" + dbgChpp + L"\" run --debug \"" + g_filePath + L"\"";
    BOOL ok = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(childInRd);
    CloseHandle(childOutWr);
    if (!ok) {
        DbgStop();
        AppendOutput(L"[错误] 无法启动 chpp.exe（请确认它和本程序在同一目录）");
        return;
    }
    g_dbgProc = pi.hProcess;
    CloseHandle(pi.hThread);

    DbgReadArg* arg = new DbgReadArg{g_dbgOut};
    g_dbgThread = CreateThread(nullptr, 0, DbgReadThread, arg, 0, nullptr);

    g_dbgActive = true;
    if (g_hDbgBar) EnableWindow(g_hDbgBar, TRUE);
}

void DbgContinue() { DbgSend("c"); }
void DbgNext()     { DbgSend("n"); }
void DbgStep()     { DbgSend("s"); }
void DbgOut()      { DbgSend("o"); }
void DbgStack()    { DbgSend("bt"); }
void DbgLocals()   { DbgSend("l"); }
void DbgQuit()     { DbgSend("q"); DbgStop(); }

void DoRun() {
    if (g_filePath.empty()) {
        MessageBoxW(g_hMain, L"请先保存文件再运行。", L"运行", MB_ICONINFORMATION);
        return;
    }
    if (g_dirty) SaveTextFile(g_filePath, GetEditText());
    AppendOutput(L"");
    AppendOutput(L"> 运行 " + g_filePath);
    std::wstring chpp = EnsureChpp(false);
    if (chpp.empty()) {
        AppendOutput(L"[错误] 缺少 chpp.exe，且自动获取失败");
        return;
    }
    RunCapture(L"\"" + chpp + L"\" run \"" + g_filePath + L"\"");
}

void DoBuild() {
    if (g_filePath.empty()) {
        MessageBoxW(g_hMain, L"请先保存文件再编译。", L"编译", MB_ICONINFORMATION);
        return;
    }
    if (g_dirty) SaveTextFile(g_filePath, GetEditText());

    std::wstring exePath = g_filePath;
    size_t dot = exePath.find_last_of(L'.');
    size_t sep = exePath.find_last_of(L"\\/");
    if (dot != std::wstring::npos && (sep == std::wstring::npos || dot > sep)) {
        exePath = exePath.substr(0, dot);
    }
    exePath += L".exe";

    AppendOutput(L"");
    AppendOutput(L"> 编译 " + g_filePath);
    std::wstring bchpp = EnsureChpp(false);
    if (bchpp.empty()) {
        AppendOutput(L"[错误] 缺少 chpp.exe，且自动获取失败");
        return;
    }
    RunCapture(L"\"" + bchpp + L"\" build \"" + g_filePath + L"\" -o \"" + exePath + L"\"");
    AppendOutput(L"产物: " + exePath);
}

// ── 简易输入对话框 ──
struct InputBoxCtx {
    std::wstring title, prompt;
    wchar_t* out;
    int cap;
    bool ok = false;
    HWND edit;
};

LRESULT CALLBACK InputBoxProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    InputBoxCtx* ctx = (InputBoxCtx*)GetWindowLongPtrW(hWnd, GWLP_USERDATA);
    switch (msg) {
    case WM_CREATE: {
        CREATESTRUCTW* cs = (CREATESTRUCTW*)lParam;
        ctx = (InputBoxCtx*)cs->lpCreateParams;
        SetWindowLongPtrW(hWnd, GWLP_USERDATA, (LONG_PTR)ctx);

        CreateWindowExW(0, L"STATIC", ctx->prompt.c_str(),
            WS_CHILD | WS_VISIBLE, 12, 12, 320, 20, hWnd, nullptr, g_hInst, nullptr);
        ctx->edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", ctx->out,
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 12, 36, 320, 24,
            hWnd, (HMENU)1, g_hInst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"确定",
            WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, 180, 70, 72, 26,
            hWnd, (HMENU)IDOK, g_hInst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"取消",
            WS_CHILD | WS_VISIBLE, 260, 70, 72, 26,
            hWnd, (HMENU)IDCANCEL, g_hInst, nullptr);

        HFONT f = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
            0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        EnumChildWindows(hWnd, [](HWND c, LPARAM p) -> BOOL {
            SendMessageW(c, WM_SETFONT, (WPARAM)p, TRUE); return TRUE;
        }, (LPARAM)f);

        SetFocus(ctx->edit);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK) {
            GetWindowTextW(ctx->edit, ctx->out, ctx->cap);
            ctx->ok = true;
            DestroyWindow(hWnd);
        } else if (LOWORD(wParam) == IDCANCEL) {
            DestroyWindow(hWnd);
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(hWnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

bool InputBoxW(HWND parent, const wchar_t* title, const wchar_t* prompt,
               wchar_t* out, int cap) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = InputBoxProc;
        wc.hInstance = g_hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"ChronosInputBox";
        RegisterClassW(&wc);
        registered = true;
    }

    InputBoxCtx ctx;
    ctx.title = title;
    ctx.prompt = prompt;
    ctx.out = out;
    ctx.cap = cap;

    RECT pr;
    GetWindowRect(parent, &pr);
    int w = 360, h = 130;
    int x = pr.left + (pr.right - pr.left - w) / 2;
    int y = pr.top + (pr.bottom - pr.top - h) / 2;

    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"ChronosInputBox", title,
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        x, y, w, h, parent, nullptr, g_hInst, &ctx);

    ShowWindow(dlg, SW_SHOW);
    EnableWindow(parent, FALSE);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_QUIT) break;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);
    return ctx.ok;
}

// ══════════════════════════════════════════
//  新增功能（多标签 / 文件树 / 查找 / 错误定位）
// ══════════════════════════════════════════

// ── 多标签 ──
void SyncToDoc() {
    DocW* d = ActiveDoc();
    if (d) { d->path = g_filePath; d->dirty = g_dirty; }
}
void SyncFromDoc() {
    DocW* d = ActiveDoc();
    if (!d) { g_filePath.clear(); g_dirty = false; return; }
    g_filePath = d->path;
    g_dirty = d->dirty;
}

void SwitchToDoc(int idx);

void NewDocW(const std::wstring& path, const std::wstring& content) {
    DocW* d = new DocW();
    d->path = path;
    d->dirty = false;
    g_docs.push_back(d);
    SwitchToDoc((int)g_docs.size() - 1);
    SetEditText(content);
    d->dirty = false;
    g_dirty = false;
    SyncToDoc();
}

void SwitchToDoc(int idx) {
    if (idx < 0 || idx >= (int)g_docs.size()) return;

    DocW* cur = ActiveDoc();
    if (cur) {
        cur->cursor = (int)SendMessageW(g_hEdit, EM_GETSEL, 0, 0) & 0xFFFF;
        SyncToDoc();
    }

    g_activeDoc = idx;
    DocW* d = g_docs[idx];
    g_filePath = d->path;
    g_dirty = d->dirty;

    SetEditText(L"");
    if (!d->path.empty()) {
        std::ifstream f(d->path.c_str(), std::ios::binary);
        if (f) {
            std::string raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            if (raw.size() >= 3 && (unsigned char)raw[0]==0xEF && (unsigned char)raw[1]==0xBB && (unsigned char)raw[2]==0xBF)
                raw = raw.substr(3);
            int wlen = MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), (int)raw.size(), nullptr, 0);
            std::wstring w(wlen, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), (int)raw.size(), &w[0], wlen);
            SetEditText(w);
        }
    }
    SendMessageW(g_hEdit, EM_SETSEL, d->cursor, d->cursor);

    g_dirty = false;
    SyncToDoc();
    UpdateTitle();
    InvalidateRect(g_hMain, nullptr, TRUE);
}

void CloseDocW(int idx) {
    if (idx < 0 || idx >= (int)g_docs.size()) return;
    if (g_docs.size() == 1) {
        DocW* d = g_docs[0];
        d->path.clear(); d->dirty = false; d->cursor = 0;
        SetEditText(L"");
        SwitchToDoc(0);
        return;
    }
    DocW* d = g_docs[idx];
    g_docs.erase(g_docs.begin() + idx);
    if (g_activeDoc >= (int)g_docs.size()) g_activeDoc = (int)g_docs.size() - 1;
    else if (idx < g_activeDoc) g_activeDoc--;
    delete d;
    SwitchToDoc(g_activeDoc);
}

// ── 文件树 ──
bool IsSourceExtW(const std::wstring& n) {
    size_t d = n.find_last_of(L'.');
    if (d == std::wstring::npos) return false;
    std::wstring e = n.substr(d + 1);
    return e == L"chpp" || e == L"chr" || e == L"px";
}

struct FileRow {
    std::wstring name;
    std::wstring fullPath;
    bool isDir;
    int depth;
};
std::vector<FileRow> g_fileRows;

void ScanDirW(const std::wstring& dir, int depth) {
    if (depth > 5) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    std::vector<FileRow> dirs, files;
    do {
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (n[0] == L'.') continue;
        if (n == L"node_modules" || n == L"dist" || n == L"build") continue;

        FileRow r;
        r.name = n;
        r.fullPath = dir + L"\\" + n;
        r.isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        r.depth = depth;

        if (r.isDir) dirs.push_back(r);
        else if (IsSourceExtW(n)) files.push_back(r);
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    for (auto& d : dirs) { g_fileRows.push_back(d); ScanDirW(d.fullPath, depth + 1); }
    for (auto& f : files) g_fileRows.push_back(f);
}

void RebuildFileTree() {
    g_fileRows.clear();
    if (!g_filePath.empty()) {
        size_t p = g_filePath.find_last_of(L'\\');
        if (p != std::wstring::npos) g_rootDir = g_filePath.substr(0, p);
    }
    if (g_rootDir.empty()) {
        wchar_t cwd[MAX_PATH];
        if (GetCurrentDirectoryW(MAX_PATH, cwd)) g_rootDir = cwd;
    }
    ScanDirW(g_rootDir, 0);
}

void OpenPathW(const std::wstring& path) {
    for (int i = 0; i < (int)g_docs.size(); ++i) {
        if (g_docs[i]->path == path) { SwitchToDoc(i); return; }
    }
    NewDocW(path, L"");
}

// ── 查找 / 替换 ──
bool FindNextW(const std::wstring& needle, bool forward, bool fromCursor) {
    if (needle.empty()) return false;

    int selStart = 0, selEnd = 0;
    SendMessageW(g_hEdit, EM_GETSEL, (WPARAM)&selStart, (LPARAM)&selEnd);
    std::wstring text = GetEditText();

    int pos = -1;
    if (forward) {
        size_t start = fromCursor ? selEnd : 0;
        pos = (int)text.find(needle, start);
        if (pos == (int)std::wstring::npos && fromCursor) pos = (int)text.find(needle, 0);
    } else {
        size_t start = fromCursor ? selStart : text.size();
        pos = (int)text.rfind(needle, start);
        if (pos == (int)std::wstring::npos && fromCursor) pos = (int)text.rfind(needle, text.size());
    }
    if (pos < 0 || pos == (int)std::wstring::npos) return false;

    SendMessageW(g_hEdit, EM_SETSEL, pos, pos + (int)needle.size());
    SendMessageW(g_hEdit, EM_SCROLLCARET, 0, 0);
    SetFocus(g_hEdit);
    return true;
}

int ReplaceAllW(const std::wstring& needle, const std::wstring& repl) {
    if (needle.empty()) return 0;
    std::wstring text = GetEditText();
    int count = 0;
    size_t pos = 0;
    while ((pos = text.find(needle, pos)) != std::wstring::npos) {
        text.replace(pos, needle.size(), repl);
        pos += repl.size();
        ++count;
    }
    if (count > 0) {
        SetEditText(text);
        g_dirty = true;
        SyncToDoc();
        UpdateTitle();
    }
    return count;
}

// ── 错误定位 ──
int ExtractLineNoW(const std::wstring& line) {
    size_t p = line.find(L"line ");
    if (p != std::wstring::npos) {
        size_t i = p + 5;
        int n = 0; bool got = false;
        while (i < line.size() && line[i] >= L'0' && line[i] <= L'9') {
            n = n * 10 + (line[i] - L'0'); ++i; got = true;
        }
        if (got && n > 0) return n;
    }
    size_t c = line.find(L':');
    if (c != std::wstring::npos && c > 0 && c <= 6) {
        bool allDigit = true;
        for (size_t i = 0; i < c; ++i)
            if (line[i] < L'0' || line[i] > L'9') { allDigit = false; break; }
        if (allDigit) {
            int n = _wtoi(line.substr(0, c).c_str());
            if (n > 0) return n;
        }
    }
    return 0;
}

void GotoLineW(int lineNo) {
    if (lineNo <= 0) return;
    int idx = (int)SendMessageW(g_hEdit, EM_LINEINDEX, lineNo - 1, 0);
    if (idx < 0) idx = 0;
    int len = (int)SendMessageW(g_hEdit, EM_LINELENGTH, idx, 0);
    SendMessageW(g_hEdit, EM_SETSEL, idx, idx + len);
    SendMessageW(g_hEdit, EM_SCROLLCARET, 0, 0);
    SetFocus(g_hEdit);
}

// ── 自动缩进 / 括号配对（Win32）──
// 取当前行光标前的空白
std::wstring CurrentIndent() {
    int start = 0, end = 0;
    SendMessageW(g_hEdit, EM_GETSEL, (WPARAM)&start, (LPARAM)&end);
    int lineIdx = (int)SendMessageW(g_hEdit, EM_LINEINDEX, -1, 0);
    if (lineIdx < 0) lineIdx = 0;

    int len = start - lineIdx;
    if (len <= 0) return L"";
    std::wstring buf(len + 1, L'\0');
    SendMessageW(g_hEdit, EM_GETLINE, (WPARAM)(start > 0 ? 0 : 0), 0); // 不用
    // 直接取文本
    std::wstring all = GetEditText();
    std::wstring indent;
    for (int i = lineIdx; i < start && i < (int)all.size(); ++i) {
        if (all[i] == L' ' || all[i] == L'\t') indent += all[i];
        else break;
    }
    return indent;
}

// 光标前一个字符
wchar_t CharBeforeCursor() {
    int start = 0, end = 0;
    SendMessageW(g_hEdit, EM_GETSEL, (WPARAM)&start, (LPARAM)&end);
    if (start <= 0) return 0;
    std::wstring all = GetEditText();
    if (start - 1 < (int)all.size()) return all[start - 1];
    return 0;
}

// 自动缩进：Enter 后保持缩进，{ 后多加一级
bool HandleAutoIndentW() {
    std::wstring indent = CurrentIndent();
    wchar_t prev = CharBeforeCursor();

    bool extra = (prev == L'{' || prev == L'(' || prev == L'[');
    std::wstring add = L"\r\n" + indent;
    if (extra) add += std::wstring(g_settings.tabWidth, L' ');

    SendMessageW(g_hEdit, EM_REPLACESEL, TRUE, (LPARAM)add.c_str());
    return true;
}

// 自动配对：输入 ( [ { " ' 时补上闭合
bool HandleAutoPairW(wchar_t ch) {
    wchar_t close = 0;
    if (ch == L'(') close = L')';
    else if (ch == L'[') close = L']';
    else if (ch == L'{') close = L'}';
    else if (ch == L'"') close = L'"';
    else if (ch == L'\'') close = L'\'';
    else return false;

    // 有选中就包裹
    int selStart = 0, selEnd = 0;
    SendMessageW(g_hEdit, EM_GETSEL, (WPARAM)&selStart, (LPARAM)&selEnd);
    if (selEnd > selStart) {
        std::wstring all = GetEditText();
        std::wstring sel = all.substr(selStart, selEnd - selStart);
        std::wstring wrapped = std::wstring(1, ch) + sel + std::wstring(1, close);
        SendMessageW(g_hEdit, EM_REPLACESEL, TRUE, (LPARAM)wrapped.c_str());
        return true;
    }

    std::wstring pair = std::wstring(1, ch) + std::wstring(1, close);
    SendMessageW(g_hEdit, EM_REPLACESEL, TRUE, (LPARAM)pair.c_str());

    // 光标退回中间
    int start = 0, end = 0;
    SendMessageW(g_hEdit, EM_GETSEL, (WPARAM)&start, (LPARAM)&end);
    SendMessageW(g_hEdit, EM_SETSEL, start - 1, start - 1);
    return true;
}

// ── 自动补全（Win32）──
std::wstring WordBeforeCursorW() {
    int start = 0, end = 0;
    SendMessageW(g_hEdit, EM_GETSEL, (WPARAM)&start, (LPARAM)&end);
    std::wstring all = GetEditText();
    std::wstring w;
    int i = start - 1;
    while (i >= 0 && i < (int)all.size()) {
        wchar_t c = all[i];
        if (iswalnum(c) || c == L'_') { w = std::wstring(1, c) + w; --i; }
        else break;
    }
    return w;
}

void TriggerCompletionW() {
    std::wstring typed = WordBeforeCursorW();
    if (typed.empty()) return;

    std::wstring all = GetEditText();
    std::vector<std::wstring> cands;
    std::wstring cur;
    for (size_t i = 0; i <= all.size(); ++i) {
        wchar_t c = (i < all.size()) ? all[i] : L' ';
        if (iswalnum(c) || c == L'_') cur += c;
        else {
            if (cur.size() >= 2 && cur.size() > typed.size() &&
                cur.compare(0, typed.size(), typed) == 0) {
                if (std::find(cands.begin(), cands.end(), cur) == cands.end())
                    cands.push_back(cur);
            }
            cur.clear();
        }
        if (cands.size() >= 10) break;
    }

    if (cands.empty()) return;
    if (cands.size() == 1) {
        std::wstring rest = cands[0].substr(typed.size());
        SendMessageW(g_hEdit, EM_REPLACESEL, TRUE, (LPARAM)rest.c_str());
        return;
    }

    // 多个候选：弹菜单
    HMENU m = CreatePopupMenu();
    for (size_t i = 0; i < cands.size(); ++i)
        AppendMenuW(m, MF_STRING, 2000 + i, cands[i].c_str());

    POINT pt;
    GetCaretPos(&pt);
    ClientToScreen(g_hEdit, &pt);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN, pt.x, pt.y + 20, 0, g_hMain, nullptr);
    DestroyMenu(m);

    if (cmd >= 2000 && cmd < 2000 + (int)cands.size()) {
        std::wstring rest = cands[cmd - 2000].substr(typed.size());
        SendMessageW(g_hEdit, EM_REPLACESEL, TRUE, (LPARAM)rest.c_str());
    }
}

// ── 编辑框子类化：拦截自动缩进 / 配对 / 补全 ──
WNDPROC g_oldEditProc = nullptr;

// 编辑框子类化：自动缩进 / 自动配对 / 补全 / 语法着色
//
// 之前回车崩溃的根因：在 WM_CHAR 里直接 EM_REPLACESEL 修改内容，
// 会同步触发 EN_CHANGE → 我们又在里面读全文重绘 → 重入。
// 现在：所有内容修改都走一个统一入口，并带重入标记；
// 上色只在 EN_CHANGE 之后延迟做一次。
static bool g_inEdit = false;      // 正在执行编辑动作
static bool g_needColor = false;   // 文本变了，待上色

LRESULT CALLBACK EditSubclassProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_inEdit) {
        // 自己触发的消息直接放行，不再进下面的拦截逻辑，防止重入
        return CallWindowProcW(g_oldEditProc, hWnd, msg, wParam, lParam);
    }

    if (msg == WM_CHAR) {
        wchar_t ch = (wchar_t)wParam;

        if (ch == L'\r') {
            g_inEdit = true;
            HandleAutoIndentW();
            g_inEdit = false;
            g_needColor = true;
            return 0;
        }
        if (ch == L'(' || ch == L'[' || ch == L'{' || ch == L'"' || ch == L'\'') {
            g_inEdit = true;
            bool handled = HandleAutoPairW(ch);
            g_inEdit = false;
            if (handled) { g_needColor = true; return 0; }
        }
    }

    if (msg == WM_KEYDOWN) {
        if (wParam == VK_SPACE && (GetKeyState(VK_CONTROL) & 0x8000)) {
            g_inEdit = true;
            TriggerCompletionW();
            g_inEdit = false;
            return 0;
        }
    }

    LRESULT r = CallWindowProcW(g_oldEditProc, hWnd, msg, wParam, lParam);

    // 输入后重新着色。放在这里（消息处理完之后）而不是 WM_CHAR 里，
    // 避免在控件正要插入字符时改选区。
    if (msg == WM_CHAR || msg == WM_KEYUP || msg == WM_PASTE || msg == WM_CUT) {
        if (g_needColor) {
            g_needColor = false;
            ApplySyntaxColors();
        }
        InvalidateRect(hWnd, nullptr, FALSE);
    }
    if (msg == WM_KEYUP || msg == WM_LBUTTONUP) {
        // 光标动了，行号栏的当前行高亮要跟着变
        InvalidateRect(g_hMain, nullptr, FALSE);
    }

    return r;
}

// ── 窗口过程 ─────────────────────────────
LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        g_hEdit = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL |
            ES_AUTOHSCROLL | ES_WANTRETURN | WS_VSCROLL,
            0, 0, 100, 100, hWnd, (HMENU)1, g_hInst, nullptr);

        g_hFontMono = CreateFontW(-16, 0, 0, 0, FW_NORMAL, 0, 0, 0,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

        g_hFontUI = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");

        SendMessageW(g_hEdit, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);

        // 子类化：自动缩进 / 括号配对 / 补全
        g_oldEditProc = (WNDPROC)SetWindowLongPtrW(g_hEdit, GWLP_WNDPROC,
            (LONG_PTR)EditSubclassProc);

        g_hOutput = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY |
            ES_AUTOVSCROLL | WS_VSCROLL | WS_BORDER,
            0, 0, 100, 100, hWnd, (HMENU)2, g_hInst, nullptr);
        SendMessageW(g_hOutput, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);

        // 首个文档
        NewDocW(L"", L"");
        RebuildFileTree();

        UpdateTitle();
        return 0;
    }

    case WM_SIZE: {
        int w = LOWORD(lParam);
        int h = HIWORD(lParam);

        // 从下往上切：状态栏 → 输出面板 → 编辑区
        int statusY = h - STATUS_H;
        int outputH = OUTPUT_H;
        int minEdit = 60;
        int avail = h - TOOLBAR_H - TABBAR_H - STATUS_H;
        if (avail - outputH < minEdit) {
            outputH = avail - minEdit;
            if (outputH < 0) outputH = 0;
        }
        int panelTop = statusY - outputH;                 // 标题栏顶
        int outputY = panelTop + PANELHEAD_H;             // 输出控件顶
        int outputBoxH = outputH - PANELHEAD_H;
        if (outputBoxH < 0) outputBoxH = 0;
        int editH = panelTop - TOOLBAR_H - TABBAR_H;
        if (editH < minEdit) editH = minEdit;

        int editX = ACTIVITY_W + SIDEBAR_W + GUTTER_W;
        int editY = TOOLBAR_H + TABBAR_H;

        MoveWindow(g_hEdit, editX, editY, w - editX, editH, TRUE);
        // 输出面板从侧栏右边开始，不压住侧栏
        MoveWindow(g_hOutput, ACTIVITY_W + SIDEBAR_W, outputY,
                   w - ACTIVITY_W - SIDEBAR_W, outputBoxH, TRUE);

        InvalidateRect(hWnd, nullptr, TRUE);
        return 0;
    }

    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(lParam);
        int y = GET_Y_LPARAM(lParam);
        RECT rc;
        GetClientRect(hWnd, &rc);

        // ── 点侧栏：打开文件 ──
        if (x >= ACTIVITY_W && x < ACTIVITY_W + SIDEBAR_W && y > TOOLBAR_H + 28) {
            int idx = (y - (TOOLBAR_H + 28)) / 18;
            if (idx >= 0 && idx < (int)g_fileRows.size()) {
                const FileRow& r = g_fileRows[idx];
                if (!r.isDir) OpenPathW(r.fullPath);
            }
            return 0;
        }

        // ── 点标签栏：切换 / 关闭 ──
        if (y >= TOOLBAR_H && y < TOOLBAR_H + TABBAR_H &&
            x >= ACTIVITY_W + SIDEBAR_W) {
            int tx = ACTIVITY_W + SIDEBAR_W;
            for (size_t i = 0; i < g_docs.size(); ++i) {
                DocW* d = g_docs[i];
                std::wstring label = d->name();
                if (d->dirty) label = L"● " + label;
                label += L"  ✕";
                int tw = 20 + (int)label.size() * 8;

                if (x >= tx && x < tx + tw) {
                    // 右边缘 20px 是关闭按钮
                    if (x > tx + tw - 22) CloseDocW((int)i);
                    else SwitchToDoc((int)i);
                    return 0;
                }
                tx += tw;
            }
        }
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_APP + 10: {
        // 调试线程投递来的输出行
        std::wstring* payload = (std::wstring*)lParam;
        if (payload) {
            AppendOutput(*payload);
            delete payload;
        }
        return 0;
    }
    case WM_CLOSE:
        DbgStop();
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hWnd, &ps);
        (void)hdc;
        RECT rc;
        GetClientRect(hWnd, &rc);

        HDC memDC = CreateCompatibleDC(hdc);
        HBITMAP memBmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, memBmp);

        HBRUSH bg = CreateSolidBrush(CLR_BG);
        FillRect(memDC, &rc, bg);
        DeleteObject(bg);

        // 工具栏
        RECT tb = {0, 0, rc.right, TOOLBAR_H};
        HBRUSH tbBr = CreateSolidBrush(CLR_ACTIVITY);
        FillRect(memDC, &tb, tbBr);
        DeleteObject(tbBr);

        RECT logoR = {12, 8, 30, 28};
        HBRUSH logoBr = CreateSolidBrush(CLR_STATUS);
        FillRect(memDC, &logoR, logoBr);
        DeleteObject(logoBr);

        SelectObject(memDC, g_hFontUI);
        SetBkMode(memDC, TRANSPARENT);
        SetTextColor(memDC, CLR_FG);
        RECT nameR = {38, 9, 400, 29};
        DrawTextW(memDC, L"Chronospp Studio", -1, &nameR, DT_LEFT | DT_SINGLELINE | DT_VCENTER);

        SetTextColor(memDC, CLR_FG_DIM);
        RECT hintR = {rc.right - 320, 10, rc.right - 12, 28};
        DrawTextW(memDC, L"F5 运行   Ctrl+B 编译   Ctrl+S 保存", -1, &hintR,
                  DT_RIGHT | DT_SINGLELINE | DT_VCENTER);

        // 代码区
        int codeH = rc.bottom - TOOLBAR_H - STATUS_H - OUTPUT_H;
        if (codeH < 60) codeH = 60;
        RECT codeRc = {ACTIVITY_W + SIDEBAR_W, TOOLBAR_H + TABBAR_H,
                       rc.right, TOOLBAR_H + codeH};
        HRGN codeClip = CreateRectRgn(codeRc.left, codeRc.top, codeRc.right, codeRc.bottom);
        SelectClipRgn(memDC, codeClip);
        HBRUSH codeBr = CreateSolidBrush(CLR_BG);
        FillRect(memDC, &codeRc, codeBr);
        DeleteObject(codeBr);
        SelectClipRgn(memDC, nullptr);
        DeleteObject(codeClip);
        // 行号栏由父窗口画；正文由 RichEdit 自己渲染（真彩色文字）
        DrawGutter(memDC, codeRc);

        // ── 活动栏（最左侧图标条，和 GTK 版一致）──
        RECT actRc = {0, TOOLBAR_H, ACTIVITY_W, rc.bottom - STATUS_H - OUTPUT_H};
        HBRUSH actBr = CreateSolidBrush(CLR_ACTIVITY);
        FillRect(memDC, &actRc, actBr);
        DeleteObject(actBr);

        SelectObject(memDC, g_hFontUI);
        SetBkMode(memDC, TRANSPARENT);
        {
            // 三个图标：文件 / 菜单 / 设置，垂直排列，每个 40px 高
            const wchar_t* icons[3] = {L"\uE8B7", L"\uE700", L"\uE713"};
            const wchar_t* fallback[3] = {L"▤", L"☰", L"⚙"};
            for (int i = 0; i < 3; ++i) {
                RECT ir = {0, TOOLBAR_H + 6 + i * 40, ACTIVITY_W,
                           TOOLBAR_H + 6 + i * 40 + 40};
                SetTextColor(memDC, i == 0 ? CLR_FG : CLR_FG_DIM);
                const wchar_t* t = icons[i];
                SIZE sz = {0, 0};
                GetTextExtentPoint32W(memDC, t, (int)wcslen(t), &sz);
                if (sz.cx == 0) t = fallback[i];   // 图标字体不可用时退回符号
                DrawTextW(memDC, t, -1, &ir, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        }

        // ── 侧栏（文件树）──
        RECT sideRc = {ACTIVITY_W, TOOLBAR_H,
                       ACTIVITY_W + SIDEBAR_W, rc.bottom - STATUS_H - OUTPUT_H};
        HBRUSH sideBr = CreateSolidBrush(CLR_SIDEBAR);
        FillRect(memDC, &sideRc, sideBr);
        DeleteObject(sideBr);

        SelectObject(memDC, g_hFontUI);
        SetBkMode(memDC, TRANSPARENT);
        SetTextColor(memDC, CLR_FG_DIM);
        RECT sideTitle = {ACTIVITY_W + 14, TOOLBAR_H + 8,
                          ACTIVITY_W + SIDEBAR_W, TOOLBAR_H + 26};
        DrawTextW(memDC, L"资源管理器", -1, &sideTitle, DT_LEFT | DT_SINGLELINE);

        int fy = TOOLBAR_H + 28;
        for (size_t i = 0; i < g_fileRows.size() && fy < sideRc.bottom - 14; ++i) {
            const FileRow& r = g_fileRows[i];
            std::wstring label = (r.isDir ? L"▸ " : L"  ") + r.name;
            SetTextColor(memDC, r.isDir ? CLR_FG_DIM : CLR_FG);
            RECT fr = {ACTIVITY_W + 10 + r.depth * 12, fy,
                       ACTIVITY_W + SIDEBAR_W - 4, fy + 18};
            DrawTextW(memDC, label.c_str(), -1, &fr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            fy += 18;
        }

        // ── 标签栏 ──
        RECT tabRc = {ACTIVITY_W + SIDEBAR_W, TOOLBAR_H, rc.right, TOOLBAR_H + TABBAR_H};
        HBRUSH tabBr = CreateSolidBrush(CLR_TAB);
        FillRect(memDC, &tabRc, tabBr);
        DeleteObject(tabBr);

        int tx = ACTIVITY_W + SIDEBAR_W;
        for (size_t i = 0; i < g_docs.size(); ++i) {
            DocW* d = g_docs[i];
            bool active = ((int)i == g_activeDoc);
            std::wstring label = d->name();
            if (d->dirty) label = L"● " + label;
            label += L"  ✕";

            // 估算宽度
            int tw = 20 + (int)label.size() * 8;
            RECT tr = {tx, TOOLBAR_H, tx + tw, TOOLBAR_H + TABBAR_H};

            HBRUSH b = CreateSolidBrush(active ? CLR_TAB_ACTIVE : CLR_TAB);
            FillRect(memDC, &tr, b);
            DeleteObject(b);

            if (active) {
                RECT top = {tx, TOOLBAR_H, tx + tw, TOOLBAR_H + 1};
                HBRUSH ac = CreateSolidBrush(CLR_STATUS);
                FillRect(memDC, &top, ac);
                DeleteObject(ac);
            }

            SetTextColor(memDC, active ? RGB(231, 231, 231) : CLR_FG_DIM);   // #E7E7E7
            RECT lr = {tx + 10, TOOLBAR_H + 4, tx + tw - 6, TOOLBAR_H + TABBAR_H};
            DrawTextW(memDC, label.c_str(), -1, &lr, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
            tx += tw;
        }

        // ── 输出面板标题栏 ──
        {
            int panelTop = rc.bottom - STATUS_H - OUTPUT_H;
            int panelLeft = ACTIVITY_W + SIDEBAR_W;
            RECT phRc = {panelLeft, panelTop, rc.right, panelTop + PANELHEAD_H};
            HBRUSH phBr = CreateSolidBrush(CLR_SIDEBAR);
            FillRect(memDC, &phRc, phBr);
            DeleteObject(phBr);

            // 顶部分隔线
            RECT line = {panelLeft, panelTop, rc.right, panelTop + 1};
            HBRUSH lnBr = CreateSolidBrush(CLR_BORDER);
            FillRect(memDC, &line, lnBr);
            DeleteObject(lnBr);

            SelectObject(memDC, g_hFontUI);
            SetBkMode(memDC, TRANSPARENT);

            int cx = panelLeft + 18;
            // 「输出」高亮
            SetTextColor(memDC, CLR_FG);
            RECT outR = {cx, panelTop, cx + 40, panelTop + PANELHEAD_H};
            DrawTextW(memDC, L"输出", -1, &outR, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            cx += 46;
            // 「问题」灰色
            SetTextColor(memDC, CLR_FG_DIM);
            RECT probR = {cx, panelTop, cx + 40, panelTop + PANELHEAD_H};
            DrawTextW(memDC, L"问题", -1, &probR, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            // 「清空」靠右
            RECT clrR = {rc.right - 70, panelTop, rc.right - 18, panelTop + PANELHEAD_H};
            DrawTextW(memDC, L"清空", -1, &clrR, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }

        // 状态栏
        RECT sb = {0, rc.bottom - STATUS_H, rc.right, rc.bottom};
        HBRUSH sbBr = CreateSolidBrush(CLR_STATUS);
        FillRect(memDC, &sb, sbBr);
        DeleteObject(sbBr);
        SetTextColor(memDC, RGB(255, 255, 255));
        SelectObject(memDC, g_hFontUI);
        RECT stR = {12, rc.bottom - STATUS_H + 2, rc.right - 12, rc.bottom - 2};
        std::wstring st = g_filePath.empty() ? L"未打开文件" : g_filePath;
        DrawTextW(memDC, st.c_str(), -1, &stR, DT_LEFT | DT_SINGLELINE | DT_VCENTER);

        // 右侧版本标识，对齐 GTK 版
        RECT verR = {rc.right - 100, rc.bottom - STATUS_H + 2, rc.right - 12, rc.bottom - 2};
        DrawTextW(memDC, L"Chronospp", -1, &verR,
                  DT_RIGHT | DT_SINGLELINE | DT_VCENTER);

        BitBlt(hdc, 0, 0, rc.right, rc.bottom, memDC, 0, 0, SRCCOPY);
        SelectObject(memDC, oldBmp);
        DeleteObject(memBmp);
        DeleteDC(memDC);
        EndPaint(hWnd, &ps);
        return 0;
    }

    // 只读 EDIT（输出面板）发的是 WM_CTLCOLORSTATIC。编辑器是 RichEdit，
    // 背景由 EM_SETBKGNDCOLOR 管，不走这里。
    case WM_CTLCOLORSTATIC: {
        HDC hdc = (HDC)wParam;
        SetTextColor(hdc, CLR_FG_EDIT);
        SetBkColor(hdc, CLR_BG_OUT);
        static HBRUSH bgBrush = nullptr;
        if (!bgBrush) bgBrush = CreateSolidBrush(CLR_BG_OUT);
        return (LRESULT)bgBrush;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        switch (id) {
        case 1001: DoRun(); return 0;
        case 1020: DoDebug(); return 0;
        case 1021: if (g_dbgActive) DbgContinue(); return 0;
        case 1022: if (g_dbgActive) DbgNext(); return 0;
        case 1023: if (g_dbgActive) DbgStep(); return 0;
        case 1024: if (g_dbgActive) DbgOut(); return 0;
        case 1025: if (g_dbgActive) DbgStack(); return 0;
        case 1026: if (g_dbgActive) DbgLocals(); return 0;
        case 1027: if (g_dbgActive) DbgQuit(); return 0;
        case 1002: DoBuild(); return 0;
        case 1003: {
            std::wstring path;
            if (OpenDialog(hWnd, path)) {
                OpenPathW(path);          // 多标签：已打开就切换
                RebuildFileTree();
                InvalidateRect(hWnd, nullptr, TRUE);
            }
            return 0;
        }
        case 1004: {
            std::wstring path = g_filePath;
            if (path.empty() && !SaveDialog(hWnd, path)) return 0;
            if (SaveTextFile(path, GetEditText())) {
                g_filePath = path;
                g_dirty = false;
                SyncToDoc();
                UpdateTitle();
                InvalidateRect(hWnd, nullptr, TRUE);
            }
            return 0;
        }
        case 1005: {
            std::wstring path;
            if (SaveDialog(hWnd, path)) {
                if (SaveTextFile(path, GetEditText())) {
                    g_filePath = path;
                    g_dirty = false;
                    SyncToDoc();
                    UpdateTitle();
                    InvalidateRect(hWnd, nullptr, TRUE);
                }
            }
            return 0;
        }
        case 1006:
            SetWindowTextW(g_hOutput, L"");
            return 0;
        case 1007:
            NewDocW(L"", L"");
            UpdateTitle();
            InvalidateRect(hWnd, nullptr, TRUE);
            return 0;
        case 1011: {
            // 问题列表
            if (g_errorLines.empty()) {
                MessageBoxW(hWnd, L"没有发现问题。", L"问题", MB_OK | MB_ICONINFORMATION);
            } else {
                std::wstring msg;
                for (int ln : g_errorLines) {
                    if (ln > 0) {
                        wchar_t buf[64];
                        swprintf(buf, 64, L"第 %d 行\n", ln);
                        msg += buf;
                    }
                }
                MessageBoxW(hWnd, msg.c_str(), L"问题列表", MB_OK | MB_ICONINFORMATION);
            }
            return 0;
        }
        case 1012: {
            // 查找/替换（简单输入框）
            wchar_t findBuf[256] = L"";
            wcscpy(findBuf, g_lastFind.c_str());
            // 用简易对话框：先问查找内容
            if (InputBoxW(hWnd, L"查找", L"输入要查找的文字：", findBuf, 256)) {
                g_lastFind = findBuf;
                if (!FindNextW(g_lastFind, true, true))
                    MessageBoxW(hWnd, L"未找到。", L"查找", MB_OK);
            }
            return 0;
        }
        case 1008:
            DoCheckUpdate();
            return 0;
        case 1010:
            ShowPreferences(hWnd);
            return 0;
        case 1009:
            MessageBoxW(hWnd,
                L"Chronospp Studio 1.0.0\n\n"
                L"Chronospp 语言的轻量编辑器\n"
                L"纯 Win32 API 实现，无外部依赖\n\n"
                L"https://github.com/polear234/chronospp-studio\n\n"
                L"MIT License",
                L"关于", MB_ICONINFORMATION);
            return 0;
        }
        return 0;
    }

    case WM_KEYDOWN: {
        if (wParam == VK_F5) { DoRun(); return 0; }
        if (wParam == VK_F6) { DoDebug(); return 0; }
        if (wParam == VK_F7) { if (g_dbgActive) DbgNext(); return 0; }
        if (wParam == VK_F8) { if (g_dbgActive) DbgStep(); return 0; }
        if (GetKeyState(VK_CONTROL) & 0x8000) {
            switch (wParam) {
            case 'S': SendMessageW(hWnd, WM_COMMAND, 1004, 0); return 0;
            case 'B': SendMessageW(hWnd, WM_COMMAND, 1002, 0); return 0;
            case 'O': SendMessageW(hWnd, WM_COMMAND, 1003, 0); return 0;
            case 'N': SendMessageW(hWnd, WM_COMMAND, 1007, 0); return 0;
            case VK_OEM_COMMA: SendMessageW(hWnd, WM_COMMAND, 1010, 0); return 0;
            case 'F': SendMessageW(hWnd, WM_COMMAND, 1012, 0); return 0;
            }
        }
        break;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

// ── 入口 ─────────────────────────────────
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR lpCmdLine, int nCmdShow) {
    g_hInst = hInst;

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(CLR_BG);
    wc.lpszClassName = L"ChronosppStudio";
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    RegisterClassExW(&wc);

    LoadSettings();

    g_hMain = CreateWindowExW(0, L"ChronosppStudio", L"Chronospp Studio",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1000, 700,
        nullptr, nullptr, hInst, nullptr);
    if (!g_hMain) return 1;

    HMENU hMenu = CreateMenu();
    HMENU hFile = CreatePopupMenu();
    AppendMenuW(hFile, MF_STRING, 1007, L"新建(&N)\tCtrl+N");
    AppendMenuW(hFile, MF_STRING, 1003, L"打开(&O)\tCtrl+O");
    AppendMenuW(hFile, MF_STRING, 1004, L"保存(&S)\tCtrl+S");
    AppendMenuW(hFile, MF_STRING, 1005, L"另存为(&A)");
    AppendMenuW(hFile, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hFile, MF_STRING, 1001, L"运行(&R)\tF5");
    AppendMenuW(hFile, MF_STRING, 1020, L"调试(&D)\tF6");
    AppendMenuW(hFile, MF_STRING, 1002, L"编译(&B)\tCtrl+B");
    AppendMenuW(hFile, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hFile, MF_STRING, 1006, L"清空输出");
    AppendMenuW(hFile, MF_STRING, 1011, L"问题列表…");
    AppendMenuW(hFile, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hFile, MF_STRING, 1008, L"检查更新(&U)…");
    AppendMenuW(hFile, MF_STRING, 1010, L"首选项(&P)…\tCtrl+,");
    AppendMenuW(hFile, MF_STRING, 1009, L"关于(&A)…");
    AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hFile, L"文件(&F)");
    SetMenu(g_hMain, hMenu);

    if (lpCmdLine && *lpCmdLine) {
        std::wstring path = lpCmdLine;
        if (path.size() >= 2 && path.front() == L'"' && path.back() == L'"') {
            path = path.substr(1, path.size() - 2);
        }
        SetEditText(LoadTextFile(path));
        g_filePath = path;
        UpdateTitle();
    }

    ShowWindow(g_hMain, nCmdShow);
    UpdateWindow(g_hMain);
    SetFocus(g_hEdit);

    // 首启向导：只在第一次打开时弹，走完写进 settings.ini
    if (g_settings.firstRun) {
        ShowFirstRunWizard(g_hMain, /*isFirstRun=*/true);
        // 应用向导里选的字体
        if (g_hFontMono) DeleteObject(g_hFontMono);
        g_hFontMono = CreateFontW(-g_settings.fontSize, 0, 0, 0, FW_NORMAL, 0, 0, 0,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN,
            g_settings.fontFamily.c_str());
        SendMessageW(g_hEdit, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);
        SendMessageW(g_hOutput, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);
        UpdateTitle();
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}
