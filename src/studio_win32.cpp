// Chronospp Studio — Windows 桌面编辑器
// 纯 Win32 API 实现，无外部依赖，单个 exe。
//
// 编译（MinGW-w64）：
//   g++ -O2 -municode -mwindows -static -static-libgcc -static-libstdc++ \
//       src/studio_win32.cpp -o ChronosppStudio.exe \
//       -lcomctl32 -lshlwapi -lcomdlg32 -lgdi32 -luser32 -lshell32
//
// VS Code Dark+ 配色，支持语法高亮、行号、运行、编译。

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlwapi.h>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cstdio>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "comdlg32.lib")

// ── 配色 ─────────────────────────────────
#define CLR_BG          RGB(30, 30, 30)
#define CLR_ACTIVITY    RGB(51, 51, 51)
#define CLR_STATUS      RGB(0, 122, 204)
#define CLR_FG          RGB(204, 204, 204)
#define CLR_FG_DIM      RGB(133, 133, 133)
#define CLR_LINENUM     RGB(90, 90, 90)
#define CLR_CURLINE     RGB(40, 40, 40)

#define CLR_KW          RGB(86, 156, 214)
#define CLR_STR         RGB(206, 145, 120)
#define CLR_NUM         RGB(181, 206, 168)
#define CLR_CMT         RGB(106, 153, 85)
#define CLR_FN          RGB(220, 220, 170)
#define CLR_TYPE        RGB(78, 201, 176)

#define GUTTER_W        56
#define TOOLBAR_H       36
#define STATUS_H        22
#define OUTPUT_H        160
#define LINE_H          20

// ── 全局 ─────────────────────────────────
HINSTANCE g_hInst;
HWND g_hEdit;
HWND g_hMain;
HWND g_hOutput;
HFONT g_hFontMono;
HFONT g_hFontUI;
std::wstring g_filePath;
bool g_dirty = false;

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
    int len = GetWindowTextLengthW(g_hEdit);
    std::wstring buf(len + 1, 0);
    GetWindowTextW(g_hEdit, &buf[0], len + 1);
    buf.resize(len);
    return buf;
}

void SetEditText(const std::wstring& text) {
    SetWindowTextW(g_hEdit, text.c_str());
    g_dirty = false;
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

// ── 语法高亮 ─────────────────────────────
void DrawHighlight(HDC hdc, RECT rc) {
    std::wstring text = GetEditText();
    int lineCount = (int)std::count(text.begin(), text.end(), L'\n') + 1;

    DWORD selStart = 0, selEnd = 0;
    SendMessageW(g_hEdit, EM_GETSEL, (WPARAM)&selStart, (LPARAM)&selEnd);
    DWORD safeSel = (selStart > text.size()) ? (DWORD)text.size() : selStart;
    int curLine = (int)std::count(text.begin(), text.begin() + safeSel, L'\n');

    // 行号栏
    RECT gutter = rc;
    gutter.right = gutter.left + GUTTER_W;
    HBRUSH bgBr = CreateSolidBrush(CLR_BG);
    FillRect(hdc, &gutter, bgBr);
    DeleteObject(bgBr);

    // 当前行高亮
    if (curLine < lineCount) {
        RECT curRc = rc;
        curRc.top = rc.top + 4 + curLine * LINE_H;
        curRc.bottom = curRc.top + LINE_H;
        HBRUSH curBr = CreateSolidBrush(CLR_CURLINE);
        FillRect(hdc, &curRc, curBr);
        DeleteObject(curBr);
    }

    SetBkMode(hdc, TRANSPARENT);
    SelectObject(hdc, g_hFontMono);

    size_t pos = 0;
    int lineNo = 0;
    while (pos <= text.size() && lineNo < 10000) {
        size_t nl = text.find(L'\n', pos);
        std::wstring line = (nl == std::wstring::npos) ? text.substr(pos)
                                                       : text.substr(pos, nl - pos);
        int ly = rc.top + 4 + lineNo * LINE_H;

        // 行号
        wchar_t num[16];
        swprintf(num, 16, L"%d", lineNo + 1);
        RECT nr = {rc.left, ly, rc.left + GUTTER_W - 10, ly + LINE_H};
        SetTextColor(hdc, lineNo == curLine ? CLR_FG : CLR_LINENUM);
        DrawTextW(hdc, num, -1, &nr, DT_RIGHT | DT_TOP | DT_SINGLELINE);

        // 代码着色
        int x = rc.left + GUTTER_W + 8;
        size_t i = 0;
        while (i < line.size()) {
            size_t start = i;
            COLORREF color = CLR_FG;
            wchar_t c = line[i];

            if (c == L'/' && i + 1 < line.size() && line[i + 1] == L'/') {
                color = CLR_CMT;
                i = line.size();
            } else if (c == L'"' || c == L'\'') {
                wchar_t q = c;
                color = CLR_STR;
                ++i;
                while (i < line.size()) {
                    if (line[i] == L'\\' && i + 1 < line.size()) { i += 2; continue; }
                    if (line[i] == q) { ++i; break; }
                    ++i;
                }
            } else if (c >= L'0' && c <= L'9') {
                color = CLR_NUM;
                while (i < line.size() && ((line[i] >= L'0' && line[i] <= L'9') ||
                       line[i] == L'.' || line[i] == L'e' || line[i] == L'E')) ++i;
            } else if (IsIdentChar(c)) {
                while (i < line.size() && IsIdentChar(line[i])) ++i;
                std::wstring word = line.substr(start, i - start);
                if (IsKeyword(word)) color = CLR_KW;
                else if (IsType(word)) color = CLR_TYPE;
                else if (i < line.size() && line[i] == L'(') color = CLR_FN;
            } else {
                ++i;
            }

            std::wstring tok = line.substr(start, i - start);
            if (!tok.empty()) {
                SetTextColor(hdc, color);
                RECT tr = {x, ly, rc.right, ly + LINE_H};
                DrawTextW(hdc, tok.c_str(), (int)tok.size(), &tr,
                          DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOCLIP);
                SIZE sz;
                GetTextExtentPoint32W(hdc, tok.c_str(), (int)tok.size(), &sz);
                x += sz.cx;
            }
        }

        if (nl == std::wstring::npos) break;
        pos = nl + 1;
        ++lineNo;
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

void DoRun() {
    if (g_filePath.empty()) {
        MessageBoxW(g_hMain, L"请先保存文件再运行。", L"运行", MB_ICONINFORMATION);
        return;
    }
    if (g_dirty) SaveTextFile(g_filePath, GetEditText());
    AppendOutput(L"");
    AppendOutput(L"> 运行 " + g_filePath);
    RunCapture(L"\"" + FindChpp() + L"\" run \"" + g_filePath + L"\"");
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
    RunCapture(L"\"" + FindChpp() + L"\" build \"" + g_filePath + L"\" -o \"" + exePath + L"\"");
    AppendOutput(L"产物: " + exePath);
}

// ── 窗口过程 ─────────────────────────────
LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        g_hEdit = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL |
            ES_AUTOHSCROLL | ES_WANTRETURN | WS_VSCROLL,
            0, 0, 100, 100, hWnd, (HMENU)1, g_hInst, nullptr);

        g_hFontMono = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

        g_hFontUI = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");

        SendMessageW(g_hEdit, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);

        g_hOutput = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY |
            ES_AUTOVSCROLL | WS_VSCROLL | WS_BORDER,
            0, 0, 100, 100, hWnd, (HMENU)2, g_hInst, nullptr);
        SendMessageW(g_hOutput, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);

        UpdateTitle();
        return 0;
    }

    case WM_SIZE: {
        int w = LOWORD(lParam);
        int h = HIWORD(lParam);
        int editH = h - TOOLBAR_H - STATUS_H - OUTPUT_H;
        if (editH < 60) editH = 60;
        MoveWindow(g_hEdit, GUTTER_W, TOOLBAR_H, w - GUTTER_W, editH, TRUE);
        MoveWindow(g_hOutput, 0, h - STATUS_H - OUTPUT_H, w, OUTPUT_H, TRUE);
        InvalidateRect(hWnd, nullptr, TRUE);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hWnd, &ps);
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
        RECT codeRc = {0, TOOLBAR_H, rc.right, TOOLBAR_H + codeH};
        HRGN codeClip = CreateRectRgn(codeRc.left, codeRc.top, codeRc.right, codeRc.bottom);
        SelectClipRgn(memDC, codeClip);
        HBRUSH codeBr = CreateSolidBrush(CLR_BG);
        FillRect(memDC, &codeRc, codeBr);
        DeleteObject(codeBr);
        DrawHighlight(memDC, codeRc);
        SelectClipRgn(memDC, nullptr);
        DeleteObject(codeClip);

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

        BitBlt(hdc, 0, 0, rc.right, rc.bottom, memDC, 0, 0, SRCCOPY);
        SelectObject(memDC, oldBmp);
        DeleteObject(memBmp);
        DeleteDC(memDC);
        EndPaint(hWnd, &ps);
        return 0;
    }

    case WM_CTLCOLOREDIT: {
        HDC hdc = (HDC)wParam;
        HWND ctl = (HWND)lParam;
        if (ctl == g_hEdit) {
            // 文字透明：让下面的高亮层显示出来，只保留光标
            SetTextColor(hdc, CLR_BG);
            SetBkColor(hdc, CLR_BG);
        } else {
            SetTextColor(hdc, CLR_FG);
            SetBkColor(hdc, CLR_BG);
        }
        return (LRESULT)GetStockObject(BLACK_BRUSH);
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        switch (id) {
        case 1001: DoRun(); return 0;
        case 1002: DoBuild(); return 0;
        case 1003: {
            std::wstring path;
            if (OpenDialog(hWnd, path)) {
                SetEditText(LoadTextFile(path));
                g_filePath = path;
                UpdateTitle();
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
                UpdateTitle();
            }
            return 0;
        }
        case 1005: {
            std::wstring path;
            if (SaveDialog(hWnd, path)) {
                if (SaveTextFile(path, GetEditText())) {
                    g_filePath = path;
                    g_dirty = false;
                    UpdateTitle();
                }
            }
            return 0;
        }
        case 1006:
            SetWindowTextW(g_hOutput, L"");
            return 0;
        case 1007:
            SetEditText(L"");
            g_filePath.clear();
            g_dirty = false;
            UpdateTitle();
            return 0;
        }
        return 0;
    }

    case WM_KEYDOWN: {
        if (wParam == VK_F5) { DoRun(); return 0; }
        if (GetKeyState(VK_CONTROL) & 0x8000) {
            switch (wParam) {
            case 'S': SendMessageW(hWnd, WM_COMMAND, 1004, 0); return 0;
            case 'B': SendMessageW(hWnd, WM_COMMAND, 1002, 0); return 0;
            case 'O': SendMessageW(hWnd, WM_COMMAND, 1003, 0); return 0;
            case 'N': SendMessageW(hWnd, WM_COMMAND, 1007, 0); return 0;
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
    AppendMenuW(hFile, MF_STRING, 1002, L"编译(&B)\tCtrl+B");
    AppendMenuW(hFile, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hFile, MF_STRING, 1006, L"清空输出");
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

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}
