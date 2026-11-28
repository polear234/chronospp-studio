// Chronospp Studio — Linux 桌面编辑器
// 布局参考 VS Code：活动栏 + 侧栏 + 标签页 + 行号 + 底部面板 + 状态栏
//
// 编译：
//   g++ -O2 src/studio_gtk.cpp -o ChronosppStudio \
//       $(pkg-config --cflags --libs gtk+-3.0)

#include <gtk/gtk.h>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cstdio>
#include <unistd.h>
#include <sys/stat.h>
#include "logo_data.h"

// ── 配色（VS Code Dark+）──────────────────
#define HEX_BG          "#1E1E1E"
#define HEX_SIDEBAR     "#252526"
#define HEX_ACTIVITY    "#333333"
#define HEX_TAB         "#2D2D2D"
#define HEX_TAB_ACTIVE  "#1E1E1E"
#define HEX_STATUS      "#007ACC"
#define HEX_FG          "#CCCCCC"
#define HEX_FG_DIM      "#858585"
#define HEX_FG_BRIGHT   "#E7E7E7"
#define HEX_BORDER      "#3C3C3C"
#define HEX_LINENUM     "#5A5A5A"
#define HEX_CURLINE     "#282828"
#define HEX_SEL         "#264F78"

#define HEX_KW          "#569CD6"
#define HEX_STR         "#CE9178"
#define HEX_NUM         "#B5CEA8"
#define HEX_CMT         "#6A9955"
#define HEX_FN          "#DCDCAE"
#define HEX_TYPE        "#4EC9B0"

// ── 全局 ────────────────────────────────
GtkWidget *g_window, *g_textview, *g_output, *g_status_label;
GtkWidget *g_gutter, *g_tab_box, *g_file_box;
GtkTextBuffer *g_textbuffer, *g_output_buffer;
std::string g_filePath;
bool g_dirty = false, g_updating = false;

GtkTextTag *tag_kw, *tag_str, *tag_num, *tag_cmt, *tag_fn, *tag_type;

// 设置系统需要的界面引用
GtkWidget *g_gutterParent = nullptr;
GtkWidget *g_statusBarWidget = nullptr;
static int g_fontSize = 13;
void ApplyFontSize();

const char* KEYWORDS[] = {
    "let","const","fn","if","else","elif","while","for","in","return",
    "break","continue","import","export","as","try","catch","throw",
    "class","new","this","super","true","false","nil","null","and","or",
    "not","traveller", nullptr
};
const char* TYPES[] = {
    "int","float","string","str","bool","void","any","array","hash", nullptr
};

bool IsKeyword(const std::string& w) {
    for (int i = 0; KEYWORDS[i]; ++i) if (w == KEYWORDS[i]) return true;
    return false;
}
bool IsType(const std::string& w) {
    for (int i = 0; TYPES[i]; ++i) if (w == TYPES[i]) return true;
    return false;
}
bool IsIdentChar(char c) {
    return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||(unsigned char)c>127;
}

// ── 语法高亮 ────────────────────────────
void HighlightBuffer() {
    if (g_updating) return;
    g_updating = true;

    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(g_textbuffer, &start, &end);
    gtk_text_buffer_remove_all_tags(g_textbuffer, &start, &end);

    char* text = gtk_text_buffer_get_text(g_textbuffer, &start, &end, FALSE);
    std::string code(text ? text : "");
    g_free(text);

    int i = 0, n = (int)code.size();
    while (i < n) {
        int startOff = i;
        GtkTextTag* tag = nullptr;
        char c = code[i];

        if (c=='/' && i+1<n && code[i+1]=='/') {
            while (i<n && code[i]!='\n') ++i;
            tag = tag_cmt;
        } else if (c=='"' || c=='\'') {
            char q = c;
            ++i;
            while (i<n) {
                if (code[i]=='\\' && i+1<n) { i+=2; continue; }
                if (code[i]==q) { ++i; break; }
                if (code[i]=='\n') break;
                ++i;
            }
            tag = tag_str;
        } else if (c>='0' && c<='9') {
            while (i<n && ((code[i]>='0'&&code[i]<='9')||code[i]=='.'||code[i]=='e'||code[i]=='E')) ++i;
            tag = tag_num;
        } else if (IsIdentChar(c)) {
            while (i<n && IsIdentChar(code[i])) ++i;
            std::string w = code.substr(startOff, i-startOff);
            if (IsKeyword(w)) tag = tag_kw;
            else if (IsType(w)) tag = tag_type;
            else if (i<n && code[i]=='(') tag = tag_fn;
        } else {
            ++i;
        }

        if (tag && i>startOff) {
            GtkTextIter s, e;
            gtk_text_buffer_get_iter_at_offset(g_textbuffer, &s, startOff);
            gtk_text_buffer_get_iter_at_offset(g_textbuffer, &e, i);
            gtk_text_buffer_apply_tag(g_textbuffer, tag, &s, &e);
        }
    }
    g_updating = false;
}

// ── 行号栏 ──────────────────────────────
void UpdateGutter() {
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(g_textbuffer, &s, &e);
    int lines = gtk_text_buffer_get_line_count(g_textbuffer);

    // 当前行
    GtkTextMark* mark = gtk_text_buffer_get_insert(g_textbuffer);
    GtkTextIter cur;
    gtk_text_buffer_get_iter_at_mark(g_textbuffer, &cur, mark);
    int curLine = gtk_text_iter_get_line(&cur);

    std::string html = "<span font_family='DejaVu Sans Mono' font_size='10240'>";
    for (int i = 0; i < lines; ++i) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%d", i+1);
        if (i == curLine) {
            html += std::string("<span foreground='") + HEX_FG_BRIGHT + "'>" + buf + "</span>";
        } else {
            html += std::string("<span foreground='") + HEX_LINENUM + "'>" + buf + "</span>";
        }
        html += "\n";
    }
    html += "</span>";
    gtk_label_set_markup(GTK_LABEL(g_gutter), html.c_str());
}

// 当前行高亮
void UpdateCurrentLine() {
    static GtkTextTag* curTag = nullptr;
    if (!curTag) {
        curTag = gtk_text_buffer_create_tag(g_textbuffer, "curline",
            "paragraph-background", HEX_CURLINE, NULL);
    }
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(g_textbuffer, &s, &e);
    gtk_text_buffer_remove_tag(g_textbuffer, curTag, &s, &e);

    GtkTextMark* mark = gtk_text_buffer_get_insert(g_textbuffer);
    GtkTextIter it;
    gtk_text_buffer_get_iter_at_mark(g_textbuffer, &it, mark);
    int line = gtk_text_iter_get_line(&it);

    GtkTextIter ls, le;
    gtk_text_buffer_get_iter_at_line(g_textbuffer, &ls, line);
    le = ls;
    if (!gtk_text_iter_ends_line(&le)) gtk_text_iter_forward_to_line_end(&le);
    gtk_text_buffer_apply_tag(g_textbuffer, curTag, &ls, &le);
}

// ── 状态 / 标签 ─────────────────────────
void UpdateTabs();
void UpdateFileList();

void UpdateTitle() {
    std::string title = "Chronospp Studio";
    if (!g_filePath.empty()) {
        size_t p = g_filePath.find_last_of('/');
        std::string name = (p==std::string::npos) ? g_filePath : g_filePath.substr(p+1);
        title = name + " — Chronospp Studio";
    }
    if (g_dirty) title = "● " + title;
    gtk_window_set_title(GTK_WINDOW(g_window), title.c_str());

    std::string st = g_filePath.empty() ? "未打开文件" : g_filePath;
    gtk_label_set_text(GTK_LABEL(g_status_label), st.c_str());
    UpdateTabs();
}

void UpdateTabs() {
    // 清空
    GList* kids = gtk_container_get_children(GTK_CONTAINER(g_tab_box));
    for (GList* l = kids; l; l = l->next) gtk_widget_destroy(GTK_WIDGET(l->data));
    g_list_free(kids);

    std::string name = "untitled";
    if (!g_filePath.empty()) {
        size_t p = g_filePath.find_last_of('/');
        name = (p==std::string::npos) ? g_filePath : g_filePath.substr(p+1);
    }

    GtkWidget* tab = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_name(tab, "tabActive");
    GtkWidget* dot = gtk_label_new(g_dirty ? "●" : "");
    gtk_widget_set_name(dot, "tabDot");
    GtkWidget* lbl = gtk_label_new(name.c_str());
    gtk_widget_set_name(lbl, "tabLabel");
    gtk_box_pack_start(GTK_BOX(tab), dot, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tab), lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(g_tab_box), tab, FALSE, FALSE, 0);
    gtk_widget_show_all(tab);
}

void UpdateFileList() {
    GList* kids = gtk_container_get_children(GTK_CONTAINER(g_file_box));
    for (GList* l = kids; l; l = l->next) gtk_widget_destroy(GTK_WIDGET(l->data));
    g_list_free(kids);

    std::string name = "untitled.chpp";
    if (!g_filePath.empty()) {
        size_t p = g_filePath.find_last_of('/');
        name = (p==std::string::npos) ? g_filePath : g_filePath.substr(p+1);
    }
    GtkWidget* row = gtk_label_new(("  " + name).c_str());
    gtk_widget_set_name(row, "fileRow");
    gtk_widget_set_halign(row, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(g_file_box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
}

// ── 文本 ────────────────────────────────
std::string GetText() {
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(g_textbuffer, &s, &e);
    char* t = gtk_text_buffer_get_text(g_textbuffer, &s, &e, FALSE);
    std::string out(t ? t : "");
    g_free(t);
    return out;
}

void SetText(const std::string& text) {
    g_updating = true;
    gtk_text_buffer_set_text(g_textbuffer, text.c_str(), -1);
    g_updating = false;
    g_dirty = false;
    HighlightBuffer();
    UpdateGutter();
    UpdateCurrentLine();
}

void AppendOutput(const std::string& line) {
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(g_output_buffer, &end);
    std::string s = line + "\n";
    gtk_text_buffer_insert(g_output_buffer, &end, s.c_str(), -1);
}

// ── 文件 ────────────────────────────────
std::string ReadTextFile(const std::string& path) {
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f) return "";
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (s.size()>=3 && (unsigned char)s[0]==0xEF && (unsigned char)s[1]==0xBB && (unsigned char)s[2]==0xBF)
        s = s.substr(3);
    return s;
}
bool SaveTextFile(const std::string& path, const std::string& text) {
    std::ofstream f(path.c_str(), std::ios::binary);
    if (!f) return false;
    f.write(text.data(), text.size());
    return f.good();
}

// ── 运行 / 编译 ─────────────────────────
std::string FindChpp() {
    char exePath[4096];
    ssize_t len = readlink("/proc/self/exe", exePath, sizeof(exePath)-1);
    if (len > 0) {
        exePath[len] = 0;
        std::string dir(exePath);
        size_t p = dir.find_last_of('/');
        if (p != std::string::npos) dir = dir.substr(0, p);
        std::string cand = dir + "/chpp";
        if (access(cand.c_str(), X_OK) == 0) return cand;
    }
    return "chpp";
}

std::string RunCapture(const std::string& cmd) {
    std::string result;
    FILE* pipe = popen((cmd + " 2>&1").c_str(), "r");
    if (!pipe) return "[错误] 无法执行命令";
    char buf[4096];
    while (fgets(buf, sizeof(buf), pipe)) result += buf;
    pclose(pipe);
    return result;
}

void DoRun() {
    if (g_filePath.empty()) {
        GtkWidget* d = gtk_message_dialog_new(GTK_WINDOW(g_window),
            GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK, "请先保存文件再运行。");
        gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        return;
    }
    if (g_dirty) SaveTextFile(g_filePath, GetText());
    AppendOutput("");
    AppendOutput("> 运行 " + g_filePath);
    std::string out = RunCapture("\"" + FindChpp() + "\" run \"" + g_filePath + "\"");
    if (!out.empty()) AppendOutput(out);
}

void DoBuild() {
    if (g_filePath.empty()) {
        GtkWidget* d = gtk_message_dialog_new(GTK_WINDOW(g_window),
            GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK, "请先保存文件再编译。");
        gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        return;
    }
    if (g_dirty) SaveTextFile(g_filePath, GetText());
    std::string exePath = g_filePath;
    size_t dot = exePath.find_last_of('.'), sep = exePath.find_last_of('/');
    if (dot != std::string::npos && (sep == std::string::npos || dot > sep))
        exePath = exePath.substr(0, dot);
    AppendOutput("");
    AppendOutput("> 编译 " + g_filePath);
    std::string out = RunCapture("\"" + FindChpp() + "\" build \"" + g_filePath + "\" -o \"" + exePath + "\"");
    if (!out.empty()) AppendOutput(out);
    AppendOutput("产物: " + exePath);
}

// ── 回调 ────────────────────────────────
void OnChanged(GtkTextBuffer*, gpointer) {
    if (g_updating) return;
    g_dirty = true;
    HighlightBuffer();
    UpdateGutter();
    UpdateCurrentLine();
    UpdateTitle();
}

void OnMarkSet(GtkTextBuffer*, GtkTextIter*, GtkTextMark*, gpointer) {
    UpdateCurrentLine();
    UpdateGutter();
}

void OnOpen(GtkMenuItem*, gpointer) {
    GtkWidget* d = gtk_file_chooser_dialog_new("打开", GTK_WINDOW(g_window),
        GTK_FILE_CHOOSER_ACTION_OPEN,
        "_取消", GTK_RESPONSE_CANCEL, "_打开", GTK_RESPONSE_ACCEPT, NULL);
    GtkFileFilter* f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, "Chronospp 源码");
    gtk_file_filter_add_pattern(f, "*.chpp");
    gtk_file_filter_add_pattern(f, "*.chr");
    gtk_file_filter_add_pattern(f, "*.px");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
        char* p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
        if (p) {
            SetText(ReadTextFile(p));
            g_filePath = p;
            g_free(p);
            UpdateTitle();
            UpdateFileList();
        }
    }
    gtk_widget_destroy(d);
}

void OnSaveAs(GtkMenuItem*, gpointer) {
    GtkWidget* d = gtk_file_chooser_dialog_new("另存为", GTK_WINDOW(g_window),
        GTK_FILE_CHOOSER_ACTION_SAVE,
        "_取消", GTK_RESPONSE_CANCEL, "_保存", GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(d), TRUE);
    if (g_filePath.empty()) gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(d), "untitled.chpp");
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
        char* p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
        if (p) {
            if (SaveTextFile(p, GetText())) {
                g_filePath = p; g_dirty = false;
                UpdateTitle(); UpdateFileList();
            }
            g_free(p);
        }
    }
    gtk_widget_destroy(d);
}

void OnSave(GtkMenuItem*, gpointer) {
    if (g_filePath.empty()) { OnSaveAs(nullptr, nullptr); return; }
    if (SaveTextFile(g_filePath, GetText())) { g_dirty = false; UpdateTitle(); }
}

void OnNew(GtkMenuItem*, gpointer) {
    SetText(""); g_filePath.clear(); g_dirty = false;
    UpdateTitle(); UpdateFileList();
}

void OnRun(GtkMenuItem*, gpointer) { DoRun(); }
void OnBuild(GtkMenuItem*, gpointer) { DoBuild(); }
void OnClear(GtkMenuItem*, gpointer) { gtk_text_buffer_set_text(g_output_buffer, "", -1); }

// ── 编辑菜单回调 ────────────────────────
void on_undo(GtkWidget*, gpointer) {
    g_signal_emit_by_name(g_textbuffer, "undo");
}
void on_redo(GtkWidget*, gpointer) {
    g_signal_emit_by_name(g_textbuffer, "redo");
}
void on_cut(GtkWidget*, gpointer) {
    GtkClipboard* cb = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    gtk_text_buffer_cut_clipboard(g_textbuffer, cb, TRUE);
}
void on_copy(GtkWidget*, gpointer) {
    GtkClipboard* cb = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    gtk_text_buffer_copy_clipboard(g_textbuffer, cb);
}
void on_paste(GtkWidget*, gpointer) {
    GtkClipboard* cb = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    gtk_text_buffer_paste_clipboard(g_textbuffer, cb, NULL, TRUE);
}
void on_select_all(GtkWidget*, gpointer) {
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(g_textbuffer, &s, &e);
    gtk_text_buffer_select_range(g_textbuffer, &s, &e);
}

// ── 查看菜单回调 ────────────────────────
static GtkWidget* g_sidebarWidget = nullptr;
static GtkWidget* g_outputPanel = nullptr;

void OnToggleSidebar(GtkCheckMenuItem* item, gpointer) {
    if (g_sidebarWidget)
        gtk_widget_set_visible(g_sidebarWidget, gtk_check_menu_item_get_active(item));
}
void OnToggleOutput(GtkCheckMenuItem* item, gpointer) {
    if (g_outputPanel)
        gtk_widget_set_visible(g_outputPanel, gtk_check_menu_item_get_active(item));
}

void ApplyFontSize() {
    std::string css = "textview, textview text { font-size: " + std::to_string(g_fontSize) + "px; }";
    GtkCssProvider* p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, css.c_str(), -1, NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
        GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
    g_object_unref(p);
}
void OnZoomIn(GtkMenuItem*, gpointer) {
    if (g_fontSize < 28) { g_fontSize += 2; ApplyFontSize(); }
}
void OnZoomOut(GtkMenuItem*, gpointer) {
    if (g_fontSize > 8) { g_fontSize -= 2; ApplyFontSize(); }
}
void OnZoomReset(GtkMenuItem*, gpointer) {
    g_fontSize = 13;
    ApplyFontSize();
}

// ── 设置菜单回调 ────────────────────────
// ══════════════════════════════════════════
//  设置系统
// ══════════════════════════════════════════

// 语言
enum Lang { LANG_ZH = 0, LANG_EN = 1 };
static int g_lang = LANG_ZH;

// 设置项
struct Settings {
    int lang = LANG_ZH;
    int fontSize = 13;
    bool showLineNumbers = true;
    bool showStatusBar = true;
    bool wrapLines = false;
    bool autoSave = false;
    int tabWidth = 4;
};
static Settings g_settings;

// 配置文件路径
static std::string ConfigPath() {
    const char* home = getenv("HOME");
    if (!home) home = ".";
    return std::string(home) + "/.config/chronospp-studio/settings.conf";
}

// 保存设置
void SaveSettings() {
    std::string path = ConfigPath();
    // 建目录
    size_t slash = path.find_last_of('/');
    if (slash != std::string::npos) {
        std::string dir = path.substr(0, slash);
        std::string cmd = "mkdir -p \"" + dir + "\"";
        system(cmd.c_str());
    }
    std::ofstream f(path.c_str());
    if (!f) return;
    f << "# Chronospp Studio 设置\n";
    f << "lang=" << g_settings.lang << "\n";
    f << "fontSize=" << g_settings.fontSize << "\n";
    f << "showLineNumbers=" << (g_settings.showLineNumbers ? 1 : 0) << "\n";
    f << "showStatusBar=" << (g_settings.showStatusBar ? 1 : 0) << "\n";
    f << "wrapLines=" << (g_settings.wrapLines ? 1 : 0) << "\n";
    f << "autoSave=" << (g_settings.autoSave ? 1 : 0) << "\n";
    f << "tabWidth=" << g_settings.tabWidth << "\n";
}

// 读取设置
void LoadSettings() {
    std::ifstream f(ConfigPath().c_str());
    if (!f) return;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        if (k == "lang") g_settings.lang = atoi(v.c_str());
        else if (k == "fontSize") g_settings.fontSize = atoi(v.c_str());
        else if (k == "showLineNumbers") g_settings.showLineNumbers = (v == "1");
        else if (k == "showStatusBar") g_settings.showStatusBar = (v == "1");
        else if (k == "wrapLines") g_settings.wrapLines = (v == "1");
        else if (k == "autoSave") g_settings.autoSave = (v == "1");
        else if (k == "tabWidth") g_settings.tabWidth = atoi(v.c_str());
    }
    g_lang = g_settings.lang;
    g_fontSize = g_settings.fontSize;
}

// 应用设置到界面
void ApplySettings() {
    // 字体大小
    ApplyFontSize();

    // 行号栏
    if (g_gutterParent) {
        gtk_widget_set_visible(g_gutterParent, g_settings.showLineNumbers);
    }

    // 状态栏
    if (g_statusBarWidget) {
        gtk_widget_set_visible(g_statusBarWidget, g_settings.showStatusBar);
    }

    // 自动换行
    if (g_textview) {
        gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(g_textview),
            g_settings.wrapLines ? GTK_WRAP_WORD : GTK_WRAP_NONE);
    }
}

// ── 设置对话框（模板填充）────────────────
// 用 GtkNotebook 分页：编辑器 / 外观 / 语言 / 关于
void OnPreferences(GtkMenuItem*, gpointer) {
    GtkWidget* dlg = gtk_dialog_new_with_buttons(
        g_settings.lang == LANG_ZH ? "设置" : "Settings",
        GTK_WINDOW(g_window),
        (GtkDialogFlags)(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        g_settings.lang == LANG_ZH ? "取消" : "Cancel", GTK_RESPONSE_CANCEL,
        g_settings.lang == LANG_ZH ? "应用" : "Apply", GTK_RESPONSE_APPLY,
        g_settings.lang == LANG_ZH ? "确定" : "OK", GTK_RESPONSE_OK,
        NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 560, 460);

    GtkWidget* content = gtk_dialog_get_content_area(GTK_DIALOG(dlg));

    GtkWidget* notebook = gtk_notebook_new();
    gtk_box_pack_start(GTK_BOX(content), notebook, TRUE, TRUE, 0);

    // ── 页 1：编辑器 ──
    GtkWidget* pageEditor = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(pageEditor, 16);
    gtk_widget_set_margin_end(pageEditor, 16);
    gtk_widget_set_margin_top(pageEditor, 12);
    gtk_widget_set_margin_bottom(pageEditor, 12);

    GtkWidget* grp1 = gtk_frame_new(g_settings.lang == LANG_ZH ? "字体" : "Font");
    GtkWidget* box1 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box1, 12);
    gtk_widget_set_margin_end(box1, 12);
    gtk_widget_set_margin_top(box1, 8);
    gtk_widget_set_margin_bottom(box1, 8);
    gtk_container_add(GTK_CONTAINER(grp1), box1);

    GtkWidget* rowSize = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* lblSize = gtk_label_new(g_settings.lang == LANG_ZH ? "字号" : "Size");
    GtkWidget* spinSize = gtk_spin_button_new_with_range(8, 28, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spinSize), g_settings.fontSize);
    gtk_widget_set_size_request(spinSize, 80, -1);
    gtk_box_pack_start(GTK_BOX(rowSize), lblSize, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(rowSize), spinSize, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box1), rowSize, FALSE, FALSE, 0);

    GtkWidget* rowTab = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* lblTab = gtk_label_new(g_settings.lang == LANG_ZH ? "Tab 宽度" : "Tab width");
    GtkWidget* spinTab = gtk_spin_button_new_with_range(2, 8, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spinTab), g_settings.tabWidth);
    gtk_widget_set_size_request(spinTab, 80, -1);
    gtk_box_pack_start(GTK_BOX(rowTab), lblTab, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(rowTab), spinTab, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box1), rowTab, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(pageEditor), grp1, FALSE, FALSE, 0);

    GtkWidget* grp2 = gtk_frame_new(g_settings.lang == LANG_ZH ? "编辑" : "Editing");
    GtkWidget* box2 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box2, 12);
    gtk_widget_set_margin_end(box2, 12);
    gtk_widget_set_margin_top(box2, 8);
    gtk_widget_set_margin_bottom(box2, 8);
    gtk_container_add(GTK_CONTAINER(grp2), box2);

    GtkWidget* chkWrap = gtk_check_button_new_with_label(
        g_settings.lang == LANG_ZH ? "自动换行" : "Word wrap");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chkWrap), g_settings.wrapLines);
    gtk_box_pack_start(GTK_BOX(box2), chkWrap, FALSE, FALSE, 0);

    GtkWidget* chkAuto = gtk_check_button_new_with_label(
        g_settings.lang == LANG_ZH ? "运行前自动保存" : "Auto-save before run");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chkAuto), g_settings.autoSave);
    gtk_box_pack_start(GTK_BOX(box2), chkAuto, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(pageEditor), grp2, FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), pageEditor,
        gtk_label_new(g_settings.lang == LANG_ZH ? "编辑器" : "Editor"));

    // ── 页 2：外观 ──
    GtkWidget* pageView = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(pageView, 16);
    gtk_widget_set_margin_end(pageView, 16);
    gtk_widget_set_margin_top(pageView, 12);
    gtk_widget_set_margin_bottom(pageView, 12);

    GtkWidget* grp3 = gtk_frame_new(g_settings.lang == LANG_ZH ? "显示" : "Display");
    GtkWidget* box3 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box3, 12);
    gtk_widget_set_margin_end(box3, 12);
    gtk_widget_set_margin_top(box3, 8);
    gtk_widget_set_margin_bottom(box3, 8);
    gtk_container_add(GTK_CONTAINER(grp3), box3);

    GtkWidget* chkLines = gtk_check_button_new_with_label(
        g_settings.lang == LANG_ZH ? "显示行号" : "Show line numbers");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chkLines), g_settings.showLineNumbers);
    gtk_box_pack_start(GTK_BOX(box3), chkLines, FALSE, FALSE, 0);

    GtkWidget* chkStatus = gtk_check_button_new_with_label(
        g_settings.lang == LANG_ZH ? "显示状态栏" : "Show status bar");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chkStatus), g_settings.showStatusBar);
    gtk_box_pack_start(GTK_BOX(box3), chkStatus, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(pageView), grp3, FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), pageView,
        gtk_label_new(g_settings.lang == LANG_ZH ? "外观" : "Appearance"));

    // ── 页 3：语言 ──
    GtkWidget* pageLang = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(pageLang, 16);
    gtk_widget_set_margin_end(pageLang, 16);
    gtk_widget_set_margin_top(pageLang, 12);
    gtk_widget_set_margin_bottom(pageLang, 12);

    GtkWidget* grpLang = gtk_frame_new(g_settings.lang == LANG_ZH ? "界面语言" : "Language");
    GtkWidget* boxLang = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(boxLang, 12);
    gtk_widget_set_margin_end(boxLang, 12);
    gtk_widget_set_margin_top(boxLang, 8);
    gtk_widget_set_margin_bottom(boxLang, 8);
    gtk_container_add(GTK_CONTAINER(grpLang), boxLang);

    GtkWidget* radioZh = gtk_radio_button_new_with_label(NULL, "简体中文");
    GtkWidget* radioEn = gtk_radio_button_new_with_label_from_widget(
        GTK_RADIO_BUTTON(radioZh), "English");
    if (g_settings.lang == LANG_ZH)
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(radioZh), TRUE);
    else
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(radioEn), TRUE);
    gtk_box_pack_start(GTK_BOX(boxLang), radioZh, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(boxLang), radioEn, FALSE, FALSE, 0);

    GtkWidget* langHint = gtk_label_new(
        g_settings.lang == LANG_ZH
            ? "切换语言后需要重新打开设置才能看到完整效果。"
            : "Reopen Settings to see the full effect after switching.");
    gtk_widget_set_name(langHint, "settingsHint");
    gtk_label_set_line_wrap(GTK_LABEL(langHint), TRUE);
    gtk_widget_set_halign(langHint, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(boxLang), langHint, FALSE, FALSE, 6);

    gtk_box_pack_start(GTK_BOX(pageLang), grpLang, FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), pageLang,
        gtk_label_new(g_settings.lang == LANG_ZH ? "语言" : "Language"));

    // ── 页 4：关于 ──
    GtkWidget* pageAbout = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(pageAbout, 16);
    gtk_widget_set_margin_end(pageAbout, 16);
    gtk_widget_set_margin_top(pageAbout, 16);
    gtk_widget_set_margin_bottom(pageAbout, 12);

    GtkWidget* aboutTitle = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(aboutTitle),
        "<span size='x-large' weight='bold'>Chronospp Studio</span>");
    gtk_widget_set_halign(aboutTitle, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(pageAbout), aboutTitle, FALSE, FALSE, 0);

    GtkWidget* aboutVer = gtk_label_new("1.0.0");
    gtk_widget_set_name(aboutVer, "settingsHint");
    gtk_widget_set_halign(aboutVer, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(pageAbout), aboutVer, FALSE, FALSE, 0);

    GtkWidget* aboutDesc = gtk_label_new(
        g_settings.lang == LANG_ZH
            ? "Chronospp 语言的轻量编辑器\n纯 GTK3 实现，无外部依赖\nMIT 许可证"
            : "A lightweight editor for Chronospp\nPure GTK3, no external deps\nMIT License");
    gtk_label_set_line_wrap(GTK_LABEL(aboutDesc), TRUE);
    gtk_widget_set_halign(aboutDesc, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(pageAbout), aboutDesc, FALSE, FALSE, 8);

    GtkWidget* aboutLink = gtk_link_button_new_with_label(
        "https://github.com/polear234/chronospp-studio",
        "GitHub");
    gtk_widget_set_halign(aboutLink, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(pageAbout), aboutLink, FALSE, FALSE, 0);

    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), pageAbout,
        gtk_label_new(g_settings.lang == LANG_ZH ? "关于" : "About"));

    gtk_widget_show_all(content);

    // ── 处理结果 ──
    while (true) {
        int resp = gtk_dialog_run(GTK_DIALOG(dlg));
        if (resp == GTK_RESPONSE_APPLY || resp == GTK_RESPONSE_OK) {
            // 读取所有控件
            g_settings.fontSize = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(spinSize));
            g_settings.tabWidth = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(spinTab));
            g_settings.wrapLines = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chkWrap));
            g_settings.autoSave = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chkAuto));
            g_settings.showLineNumbers = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chkLines));
            g_settings.showStatusBar = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(chkStatus));
            g_settings.lang = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(radioZh)) ? LANG_ZH : LANG_EN;
            g_lang = g_settings.lang;

            SaveSettings();
            ApplySettings();

            if (resp == GTK_RESPONSE_OK) break;
            // Apply 后继续留在对话框
        } else {
            break;
        }
    }
    gtk_widget_destroy(dlg);
}

// ══════════════════════════════════════════
//  自更新（Linux 版）
// ══════════════════════════════════════════

#define STUDIO_VERSION "1.2.1"

// 用 curl 或 wget 取 URL 内容
std::string HttpFetch(const std::string& url) {
    // 试 curl
    std::string cmd = "curl -sSL --max-time 20 -H 'User-Agent: ChronosppStudio' "
                      "-H 'Accept: application/vnd.github+json' '" + url + "' 2>/dev/null";
    FILE* pipe = popen(cmd.c_str(), "r");
    if (pipe) {
        std::string out;
        char buf[4096];
        while (fgets(buf, sizeof(buf), pipe)) out += buf;
        int rc = pclose(pipe);
        if (rc == 0 && !out.empty()) return out;
    }
    // 回退 wget
    std::string cmd2 = "wget -q -O - --timeout=20 '" + url + "' 2>/dev/null";
    pipe = popen(cmd2.c_str(), "r");
    if (!pipe) return "";
    std::string out;
    char buf[4096];
    while (fgets(buf, sizeof(buf), pipe)) out += buf;
    pclose(pipe);
    return out;
}

// 从 JSON 抠字符串字段
std::string JsonString(const std::string& json, const std::string& key) {
    std::string pat = "\"" + key + "\"";
    size_t p = json.find(pat);
    if (p == std::string::npos) return "";
    p = json.find(':', p);
    if (p == std::string::npos) return "";
    p = json.find('"', p);
    if (p == std::string::npos) return "";
    size_t e = p + 1;
    while (e < json.size()) {
        if (json[e] == '\\') { e += 2; continue; }
        if (json[e] == '"') break;
        e++;
    }
    return json.substr(p + 1, e - p - 1);
}

// 版本比较
bool IsNewer(const std::string& remote, const std::string& local) {
    auto parse = [](const std::string& v) {
        std::vector<int> out;
        std::string s = v;
        if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s = s.substr(1);
        size_t i = 0;
        while (i < s.size()) {
            int n = 0;
            bool any = false;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
                n = n * 10 + (s[i] - '0');
                i++;
                any = true;
            }
            out.push_back(any ? n : 0);
            while (i < s.size() && s[i] != '.') i++;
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

void OnCheckUpdate(GtkMenuItem*, gpointer) {
    AppendOutput("");
    AppendOutput("> 检查更新…");

    std::string json = HttpFetch(
        "https://api.github.com/repos/polear234/chronospp-studio/releases/latest");
    if (json.empty()) {
        AppendOutput("[错误] 无法连接 GitHub");
        GtkWidget* d = gtk_message_dialog_new(GTK_WINDOW(g_window),
            GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_OK,
            "无法连接 GitHub，请检查网络。");
        gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        return;
    }

    std::string tag = JsonString(json, "tag_name");
    if (tag.empty()) {
        AppendOutput("[错误] 无法解析版本信息");
        return;
    }

    AppendOutput("  当前版本: " + std::string(STUDIO_VERSION));
    AppendOutput("  最新版本: " + tag);

    if (!IsNewer(tag, STUDIO_VERSION)) {
        AppendOutput("  已是最新版本");
        GtkWidget* d = gtk_message_dialog_new(GTK_WINDOW(g_window),
            GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK,
            "当前已是最新版本。");
        gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        return;
    }

    std::string msg = "发现新版本 " + tag + "\n\n当前版本: " + STUDIO_VERSION +
                      "\n\n是否打开下载页面？";
    GtkWidget* d = gtk_message_dialog_new(GTK_WINDOW(g_window),
        GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO, "%s", msg.c_str());
    int resp = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);

    if (resp == GTK_RESPONSE_YES) {
        std::string cmd = "xdg-open https://github.com/polear234/chronospp-studio/releases/latest &";
        int ignored = system(cmd.c_str());
        (void)ignored;
        AppendOutput("  已在浏览器打开下载页");
    }
}

void OnAbout(GtkMenuItem*, gpointer) {
    GtkWidget* d = gtk_about_dialog_new();
    gtk_about_dialog_set_program_name(GTK_ABOUT_DIALOG(d), "Chronospp Studio");
    gtk_about_dialog_set_version(GTK_ABOUT_DIALOG(d), STUDIO_VERSION);
    gtk_about_dialog_set_comments(GTK_ABOUT_DIALOG(d),
        "Chronospp 语言的轻量编辑器\n纯 GTK3 实现，无外部依赖");
    gtk_about_dialog_set_license_type(GTK_ABOUT_DIALOG(d), GTK_LICENSE_MIT_X11);
    gtk_about_dialog_set_website(GTK_ABOUT_DIALOG(d),
        "https://github.com/polear234/chronospp-studio");
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
}

void OnShortcuts(GtkMenuItem*, gpointer) {
    GtkWidget* d = gtk_message_dialog_new(GTK_WINDOW(g_window),
        GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK, "快捷键");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
        "F5          运行\n"
        "Ctrl+B      编译成可执行文件\n"
        "Ctrl+S      保存\n"
        "Ctrl+O      打开\n"
        "Ctrl+N      新建\n"
        "Ctrl+K      清空输出\n"
        "Ctrl++/-/0  缩放");
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
}

gboolean OnKey(GtkWidget*, GdkEventKey* ev, gpointer) {
    if (ev->keyval == GDK_KEY_F5) { DoRun(); return TRUE; }
    if (ev->state & GDK_CONTROL_MASK) {
        switch (ev->keyval) {
        case GDK_KEY_s: OnSave(nullptr, nullptr); return TRUE;
        case GDK_KEY_b: DoBuild(); return TRUE;
        case GDK_KEY_o: OnOpen(nullptr, nullptr); return TRUE;
        case GDK_KEY_n: OnNew(nullptr, nullptr); return TRUE;
        case GDK_KEY_comma: OnPreferences(nullptr, nullptr); return TRUE;
        }
    }
    return FALSE;
}

// ── 主函数 ──────────────────────────────
int main(int argc, char** argv) {
    gtk_init(&argc, &argv);

    GtkCssProvider* css = gtk_css_provider_new();
    const char* cssData =
        "* { outline: none; }"
        "window { background-color: " HEX_BG "; }"
        // 工具栏
        "#toolbar { background-color: " HEX_ACTIVITY "; padding: 0; }"
        "#toolbar label { color: " HEX_FG "; }"
        "#logo { background-color: " HEX_STATUS "; color: #FFFFFF; font-weight: bold;"
        "  padding: 2px 7px; border-radius: 3px; margin: 8px 8px 8px 12px; }"
        "#appname { color: " HEX_FG "; font-size: 12px; }"
        "#hint { color: " HEX_FG_DIM "; font-size: 11px; margin-right: 14px; }"
        // 活动栏
        "#activity { background-color: " HEX_ACTIVITY "; }"
        "#activity label { color: " HEX_FG_DIM "; font-size: 18px; padding: 10px 0; }"
        // 侧栏
        "#sidebar { background-color: " HEX_SIDEBAR "; }"
        "#sidebarTitle { color: " HEX_FG_DIM "; font-size: 11px; padding: 10px 16px 6px 16px; }"
        "#fileRow { color: " HEX_FG "; font-size: 13px; padding: 4px 16px; }"
        // 标签栏
        "#tabbar { background-color: " HEX_TAB "; }"
        "#tabActive { background-color: " HEX_TAB_ACTIVE ";"
        "  border-top: 1px solid " HEX_STATUS "; padding: 0 16px; }"
        "#tabLabel { color: " HEX_FG_BRIGHT "; font-size: 13px; padding: 8px 0; }"
        "#tabDot { color: " HEX_FG_BRIGHT "; font-size: 10px; }"
        // 行号栏
        "#gutter { background-color: " HEX_BG "; padding: 8px 12px 0 8px; }"
        "#gutter label { color: " HEX_LINENUM "; }"
        // 编辑区
        "#editor { background-color: " HEX_BG "; }"
        "textview, textview text { background-color: " HEX_BG "; color: " HEX_FG ";"
        "  font-family: 'DejaVu Sans Mono', monospace; font-size: 13px; }"
        "textview { padding: 8px 0 0 0; }"
        "textview text selection { background-color: " HEX_SEL "; color: " HEX_FG_BRIGHT "; }"
        // 输出面板
        "#panelHead { background-color: " HEX_SIDEBAR "; }"
        "#panelHead label { color: " HEX_FG_DIM "; font-size: 11px; padding: 6px 16px; }"
        "#panelHead label.active { color: " HEX_FG_BRIGHT "; }"
        "#output { background-color: " HEX_BG "; }"
        // 状态栏
        "#statusbar { background-color: " HEX_STATUS "; }"
        "#statusbar label { color: #FFFFFF; font-size: 11px; }"
        "#statusLabel { padding: 2px 12px; }"
        "paned > separator { background-color: " HEX_BORDER "; min-height: 1px; }"
        "scrolledwindow { border: none; }"
        // 对话框 / 设置
        "dialog, dialog .background, notebook, notebook > stack {"
        "  background-color: " HEX_SIDEBAR "; }"
        "notebook header { background-color: " HEX_ACTIVITY "; border: none; }"
        "notebook tab { background-color: " HEX_ACTIVITY "; color: " HEX_FG_DIM ";"
        "  padding: 6px 16px; border: none; }"
        "notebook tab:checked { background-color: " HEX_SIDEBAR "; color: " HEX_FG_BRIGHT ";"
        "  box-shadow: inset 0 -2px " HEX_STATUS "; }"
        "frame > border { border-color: " HEX_BORDER "; }"
        "frame > label { color: " HEX_FG_DIM "; }"
        "label { color: " HEX_FG "; }"
        "checkbutton, radiobutton { color: " HEX_FG "; }"
        "check, radio { background-color: " HEX_BG "; border-color: " HEX_BORDER "; }"
        "check:checked, radio:checked { background-color: " HEX_STATUS "; border-color: " HEX_STATUS "; }"
        "check:checked, radio:checked { color: #FFFFFF; }"
        "spinbutton { background-color: " HEX_BG "; color: " HEX_FG ";"
        "  border-color: " HEX_BORDER "; }"
        "spinbutton button { background-color: " HEX_TAB "; color: " HEX_FG "; }"
        "button, button.flat, dialog button {"
        "  background-image: none;"
        "  background-color: " HEX_TAB ";"
        "  color: " HEX_FG ";"
        "  border: 1px solid " HEX_BORDER ";"
        "  border-radius: 3px;"
        "  padding: 5px 18px;"
        "  box-shadow: none;"
        "  text-shadow: none; }"
        "button label { color: " HEX_FG "; }"
        "button:hover { background-color: #3E3E42; border-color: #505050; }"
        "button:active { background-color: #2A2D2E; }"
        "button:checked, button.suggested-action {"
        "  background-color: " HEX_STATUS "; border-color: " HEX_STATUS "; }"
        "button:checked label, button.suggested-action label { color: #FFFFFF; }"
        "entry { background-color: " HEX_BG "; color: " HEX_FG "; border-color: " HEX_BORDER "; }"
        "#settingsHint { color: " HEX_FG_DIM "; font-size: 11px; }"
        "menubar { background-color: " HEX_ACTIVITY "; }"
        "menubar menuitem { color: " HEX_FG "; }"
        "menubar menuitem:hover { background-color: #505050; }";
    gtk_css_provider_load_from_data(css, cssData, -1, NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    g_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_default_size(GTK_WINDOW(g_window), 1000, 700);
    gtk_window_set_title(GTK_WINDOW(g_window), "Chronospp Studio");
    g_signal_connect(g_window, "destroy", G_CALLBACK(gtk_main_quit), NULL);
    g_signal_connect(g_window, "key-press-event", G_CALLBACK(OnKey), NULL);

    GtkWidget* vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(g_window), vbox);

    // ── 工具栏 ──
    GtkWidget* toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_name(toolbar, "toolbar");
    gtk_box_pack_start(GTK_BOX(vbox), toolbar, FALSE, FALSE, 0);

    // logo：从内嵌 PNG 加载
    GtkWidget* logo = nullptr;
    {
        GdkPixbufLoader* loader = gdk_pixbuf_loader_new();
        GError* err = nullptr;
        if (gdk_pixbuf_loader_write(loader, kLogoPNG, kLogoPNG_len, &err) &&
            gdk_pixbuf_loader_close(loader, &err)) {
            GdkPixbuf* pb = gdk_pixbuf_loader_get_pixbuf(loader);
            if (pb) {
                GdkPixbuf* scaled = gdk_pixbuf_scale_simple(pb, 20, 20, GDK_INTERP_BILINEAR);
                logo = gtk_image_new_from_pixbuf(scaled);
                g_object_unref(scaled);
            }
        }
        if (err) g_error_free(err);
        g_object_unref(loader);
    }
    if (!logo) logo = gtk_label_new("C");
    gtk_widget_set_name(logo, "logo");
    gtk_box_pack_start(GTK_BOX(toolbar), logo, FALSE, FALSE, 0);

    GtkWidget* appname = gtk_label_new("Chronospp Studio");
    gtk_widget_set_name(appname, "appname");
    gtk_box_pack_start(GTK_BOX(toolbar), appname, FALSE, FALSE, 0);

    GtkWidget* sp1 = gtk_label_new("");
    gtk_box_pack_start(GTK_BOX(toolbar), sp1, TRUE, TRUE, 0);

    GtkWidget* hint = gtk_label_new("F5 运行   Ctrl+B 编译   Ctrl+S 保存");
    gtk_widget_set_name(hint, "hint");
    gtk_box_pack_end(GTK_BOX(toolbar), hint, FALSE, FALSE, 0);

    // ── 主体：活动栏 + 侧栏 + 编辑区 ──
    GtkWidget* hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_pack_start(GTK_BOX(vbox), hbox, TRUE, TRUE, 0);

    // 活动栏
    GtkWidget* activity = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(activity, "activity");
    gtk_widget_set_size_request(activity, 48, -1);
    gtk_box_pack_start(GTK_BOX(hbox), activity, FALSE, FALSE, 0);

    GtkWidget* a1 = gtk_label_new("📁");
    GtkWidget* a2 = gtk_label_new("☰");
    GtkWidget* a3 = gtk_label_new("⚙");
    gtk_box_pack_start(GTK_BOX(activity), a1, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(activity), a2, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(activity), a3, FALSE, FALSE, 0);

    // 侧栏
    GtkWidget* sidebar = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(sidebar, "sidebar");
    gtk_widget_set_size_request(sidebar, 220, -1);
    gtk_box_pack_start(GTK_BOX(hbox), sidebar, FALSE, FALSE, 0);
    g_sidebarWidget = sidebar;

    GtkWidget* sidebarTitle = gtk_label_new("资源管理器");
    gtk_widget_set_name(sidebarTitle, "sidebarTitle");
    gtk_widget_set_halign(sidebarTitle, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(sidebar), sidebarTitle, FALSE, FALSE, 0);

    g_file_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_pack_start(GTK_BOX(sidebar), g_file_box, FALSE, FALSE, 0);

    // 编辑区（标签栏 + 行号 + 文本 + 输出）
    GtkWidget* editorArea = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_pack_start(GTK_BOX(hbox), editorArea, TRUE, TRUE, 0);

    // 标签栏
    GtkWidget* tabbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_name(tabbar, "tabbar");
    gtk_widget_set_size_request(tabbar, -1, 35);
    gtk_box_pack_start(GTK_BOX(editorArea), tabbar, FALSE, FALSE, 0);

    g_tab_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_pack_start(GTK_BOX(tabbar), g_tab_box, FALSE, FALSE, 0);

    // 分割：代码 / 输出
    GtkWidget* paned = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
    gtk_box_pack_start(GTK_BOX(editorArea), paned, TRUE, TRUE, 0);

    // 代码区（行号 + 文本）
    GtkWidget* codeBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_name(codeBox, "editor");

    GtkWidget* gutterScroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(gutterScroll),
        GTK_POLICY_NEVER, GTK_POLICY_NEVER);
    gtk_widget_set_size_request(gutterScroll, 52, -1);
    g_gutter = gtk_label_new("1");
    gtk_widget_set_name(g_gutter, "gutter");
    gtk_label_set_yalign(GTK_LABEL(g_gutter), 0.0);
    gtk_label_set_xalign(GTK_LABEL(g_gutter), 1.0);
    gtk_container_add(GTK_CONTAINER(gutterScroll), g_gutter);
    gtk_box_pack_start(GTK_BOX(codeBox), gutterScroll, FALSE, FALSE, 0);
    g_gutterParent = gutterScroll;

    GtkWidget* editScroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(editScroll),
        GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);

    g_textview = gtk_text_view_new();
    g_textbuffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(g_textview));
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(g_textview), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(g_textview), GTK_WRAP_NONE);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(g_textview), 6);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(g_textview), 8);

    tag_kw   = gtk_text_buffer_create_tag(g_textbuffer, "kw",   "foreground", HEX_KW, NULL);
    tag_str  = gtk_text_buffer_create_tag(g_textbuffer, "str",  "foreground", HEX_STR, NULL);
    tag_num  = gtk_text_buffer_create_tag(g_textbuffer, "num",  "foreground", HEX_NUM, NULL);
    tag_cmt  = gtk_text_buffer_create_tag(g_textbuffer, "cmt",  "foreground", HEX_CMT, "style", PANGO_STYLE_ITALIC, NULL);
    tag_fn   = gtk_text_buffer_create_tag(g_textbuffer, "fn",   "foreground", HEX_FN, NULL);
    tag_type = gtk_text_buffer_create_tag(g_textbuffer, "type", "foreground", HEX_TYPE, NULL);

    gtk_container_add(GTK_CONTAINER(editScroll), g_textview);
    gtk_box_pack_start(GTK_BOX(codeBox), editScroll, TRUE, TRUE, 0);
    gtk_paned_pack1(GTK_PANED(paned), codeBox, TRUE, FALSE);

    // 输出面板
    GtkWidget* panelBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    GtkWidget* panelHead = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_name(panelHead, "panelHead");
    GtkWidget* outTab = gtk_label_new("输出");
    gtk_widget_set_name(outTab, "panelHeadLabel");
    GtkWidget* probTab = gtk_label_new("问题");
    gtk_box_pack_start(GTK_BOX(panelHead), outTab, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(panelHead), probTab, FALSE, FALSE, 0);
    GtkWidget* sp2 = gtk_label_new("");
    gtk_box_pack_start(GTK_BOX(panelHead), sp2, TRUE, TRUE, 0);
    GtkWidget* clearBtn = gtk_label_new("清空");
    gtk_box_pack_end(GTK_BOX(panelHead), clearBtn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(panelBox), panelHead, FALSE, FALSE, 0);

    g_outputPanel = panelBox;
    GtkWidget* outScroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_size_request(outScroll, -1, 140);
    g_output = gtk_text_view_new();
    g_output_buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(g_output));
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(g_output), TRUE);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(g_output), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(g_output), FALSE);
    gtk_container_add(GTK_CONTAINER(outScroll), g_output);
    gtk_box_pack_start(GTK_BOX(panelBox), outScroll, TRUE, TRUE, 0);

    gtk_paned_pack2(GTK_PANED(paned), panelBox, FALSE, FALSE);

    // ── 菜单栏 ──
    GtkWidget* menubar = gtk_menu_bar_new();

    // 文件
    GtkWidget* fileItem = gtk_menu_item_new_with_mnemonic("文件(_F)");
    GtkWidget* fileMenu = gtk_menu_new();
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(fileItem), fileMenu);
    GtkWidget* miNew = gtk_menu_item_new_with_label("新建文件          Ctrl+N");
    GtkWidget* miOpen = gtk_menu_item_new_with_label("打开文件…        Ctrl+O");
    GtkWidget* miSave = gtk_menu_item_new_with_label("保存              Ctrl+S");
    GtkWidget* miSaveAs = gtk_menu_item_new_with_label("另存为…          Ctrl+Shift+S");
    GtkWidget* miRun = gtk_menu_item_new_with_label("运行              F5");
    GtkWidget* miBuild = gtk_menu_item_new_with_label("编译成可执行文件  Ctrl+B");
    GtkWidget* miQuit = gtk_menu_item_new_with_label("退出");
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), miNew);
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), miOpen);
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), miSave);
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), miSaveAs);
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), miRun);
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), miBuild);
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), gtk_separator_menu_item_new());
    GtkWidget* miUpdate = gtk_menu_item_new_with_label("检查更新…");
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), miUpdate);
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), miQuit);
    g_signal_connect(miNew, "activate", G_CALLBACK(OnNew), NULL);
    g_signal_connect(miOpen, "activate", G_CALLBACK(OnOpen), NULL);
    g_signal_connect(miSave, "activate", G_CALLBACK(OnSave), NULL);
    g_signal_connect(miSaveAs, "activate", G_CALLBACK(OnSaveAs), NULL);
    g_signal_connect(miRun, "activate", G_CALLBACK(OnRun), NULL);
    g_signal_connect(miBuild, "activate", G_CALLBACK(OnBuild), NULL);
    g_signal_connect(miUpdate, "activate", G_CALLBACK(OnCheckUpdate), NULL);
    g_signal_connect(miQuit, "activate", G_CALLBACK(gtk_main_quit), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menubar), fileItem);

    // 编辑
    GtkWidget* editItem = gtk_menu_item_new_with_mnemonic("编辑(_E)");
    GtkWidget* editMenu = gtk_menu_new();
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(editItem), editMenu);
    GtkWidget* miUndo = gtk_menu_item_new_with_label("撤销              Ctrl+Z");
    GtkWidget* miRedo = gtk_menu_item_new_with_label("重做              Ctrl+Y");
    GtkWidget* miCut = gtk_menu_item_new_with_label("剪切              Ctrl+X");
    GtkWidget* miCopy = gtk_menu_item_new_with_label("复制              Ctrl+C");
    GtkWidget* miPaste = gtk_menu_item_new_with_label("粘贴              Ctrl+V");
    GtkWidget* miSelAll = gtk_menu_item_new_with_label("全选              Ctrl+A");
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), miUndo);
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), miRedo);
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), miCut);
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), miCopy);
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), miPaste);
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), miSelAll);
    g_signal_connect_swapped(miUndo, "activate", G_CALLBACK(on_undo), NULL);
    g_signal_connect_swapped(miRedo, "activate", G_CALLBACK(on_redo), NULL);
    g_signal_connect_swapped(miCut, "activate", G_CALLBACK(on_cut), NULL);
    g_signal_connect_swapped(miCopy, "activate", G_CALLBACK(on_copy), NULL);
    g_signal_connect_swapped(miPaste, "activate", G_CALLBACK(on_paste), NULL);
    g_signal_connect_swapped(miSelAll, "activate", G_CALLBACK(on_select_all), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menubar), editItem);

    // 查看
    GtkWidget* viewItem = gtk_menu_item_new_with_mnemonic("查看(_V)");
    GtkWidget* viewMenu = gtk_menu_new();
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(viewItem), viewMenu);
    GtkWidget* miToggleSide = gtk_check_menu_item_new_with_label("显示侧栏");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(miToggleSide), TRUE);
    GtkWidget* miToggleOut = gtk_check_menu_item_new_with_label("显示输出面板");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(miToggleOut), TRUE);
    GtkWidget* miClear = gtk_menu_item_new_with_label("清空输出          Ctrl+K");
    GtkWidget* miZoomIn = gtk_menu_item_new_with_label("放大              Ctrl++");
    GtkWidget* miZoomOut = gtk_menu_item_new_with_label("缩小              Ctrl+-");
    GtkWidget* miZoomReset = gtk_menu_item_new_with_label("重置缩放          Ctrl+0");
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), miToggleSide);
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), miToggleOut);
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), miClear);
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), miZoomIn);
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), miZoomOut);
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), miZoomReset);
    g_signal_connect(miToggleSide, "toggled", G_CALLBACK(OnToggleSidebar), NULL);
    g_signal_connect(miToggleOut, "toggled", G_CALLBACK(OnToggleOutput), NULL);
    g_signal_connect(miClear, "activate", G_CALLBACK(OnClear), NULL);
    g_signal_connect(miZoomIn, "activate", G_CALLBACK(OnZoomIn), NULL);
    g_signal_connect(miZoomOut, "activate", G_CALLBACK(OnZoomOut), NULL);
    g_signal_connect(miZoomReset, "activate", G_CALLBACK(OnZoomReset), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menubar), viewItem);

    // 设置
    GtkWidget* setItem = gtk_menu_item_new_with_mnemonic("设置(_S)");
    GtkWidget* setMenu = gtk_menu_new();
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(setItem), setMenu);
    GtkWidget* miPrefs = gtk_menu_item_new_with_label("首选项…        Ctrl+,");
    GtkWidget* miAbout = gtk_menu_item_new_with_label("关于 Chronospp Studio");
    GtkWidget* miShortcuts = gtk_menu_item_new_with_label("快捷键说明");
    gtk_menu_shell_append(GTK_MENU_SHELL(setMenu), miPrefs);
    gtk_menu_shell_append(GTK_MENU_SHELL(setMenu), miShortcuts);
    gtk_menu_shell_append(GTK_MENU_SHELL(setMenu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(setMenu), miAbout);
    g_signal_connect(miPrefs, "activate", G_CALLBACK(OnPreferences), NULL);
    g_signal_connect(miShortcuts, "activate", G_CALLBACK(OnShortcuts), NULL);
    g_signal_connect(miAbout, "activate", G_CALLBACK(OnAbout), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menubar), setItem);


    // ── 状态栏 ──
    GtkWidget* statusbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_name(statusbar, "statusbar");
    gtk_box_pack_start(GTK_BOX(vbox), statusbar, FALSE, FALSE, 0);
    g_statusBarWidget = statusbar;

    // 菜单栏插到工具栏下方（vbox 第 2 个位置）
    gtk_box_pack_start(GTK_BOX(vbox), menubar, FALSE, FALSE, 0);
    gtk_box_reorder_child(GTK_BOX(vbox), menubar, 1);

    g_status_label = gtk_label_new("未打开文件");
    gtk_widget_set_name(g_status_label, "statusLabel");
    gtk_box_pack_start(GTK_BOX(statusbar), g_status_label, FALSE, FALSE, 0);

    GtkWidget* sp3 = gtk_label_new("");
    gtk_box_pack_start(GTK_BOX(statusbar), sp3, TRUE, TRUE, 0);

    GtkWidget* ver = gtk_label_new("Chronospp");
    gtk_widget_set_name(ver, "statusLabel");
    gtk_box_pack_end(GTK_BOX(statusbar), ver, FALSE, FALSE, 0);

    // 信号
    g_signal_connect(g_textbuffer, "changed", G_CALLBACK(OnChanged), NULL);
    g_signal_connect(g_textbuffer, "mark-set", G_CALLBACK(OnMarkSet), NULL);

    // 加载设置
    LoadSettings();

    // 初始内容
    SetText(
        "// 计算斐波那契数列\n"
        "int fib(int n) {\n"
        "    if n <= 1 {\n"
        "        return n\n"
        "    }\n"
        "    return fib(n - 1) + fib(n - 2)\n"
        "}\n"
        "\n"
        "fn main() {\n"
        "    let count = 10\n"
        "    for i in range(count) {\n"
        "        prints << \"fib(\" + str(i) + \") = \"\n"
        "        prints << fib(i)\n"
        "    }\n"
        "    print(\"完成！\")\n"
        "}\n"
        "\n"
        "main()\n");

    AppendOutput("Chronospp Studio 已启动");
    AppendOutput("提示：把 chpp 放在同一目录，或加进 PATH");

    if (argc > 1) {
        SetText(ReadTextFile(argv[1]));
        g_filePath = argv[1];
    }
    UpdateTitle();
    UpdateFileList();

    gtk_widget_show_all(g_window);
    ApplySettings();
    gtk_widget_grab_focus(g_textview);
    gtk_main();
    return 0;
}
