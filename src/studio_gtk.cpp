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
#include <dirent.h>
#include <cstring>
#include <fontconfig/fontconfig.h>
#include "logo_data.h"

// ── 跨平台：Windows 上没有 /proc/self/exe 和 SIGTERM ──
#ifdef _WIN32
  #include <windows.h>
  #ifndef X_OK
    #define X_OK 1
  #endif
#else
  #include <csignal>
#endif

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
GtkTextTag *tag_match, *tag_curmatch, *tag_bracket;   // 查找 / 括号匹配

// 语言
enum Lang { LANG_ZH = 0, LANG_EN = 1 };

// 设置项（提前定义，编辑增强需要 tabWidth）
struct Settings {
    int lang = LANG_ZH;
    int fontSize = 13;
    std::string fontFamily = "DejaVu Sans Mono";  // 等宽字体族名
    std::string customFontPath;                     // 自定义字体文件路径
    bool showLineNumbers = true;
    bool showStatusBar = true;
    bool wrapLines = false;
    bool autoSave = false;
    int tabWidth = 4;
    int  theme = 0;          // 0=Dark+（VS Code 同款）1=浅色
    bool firstRun = true;    // 首启向导是否还没走过
};
static Settings g_settings;

// ── 文档模型（多标签）────────────────────
struct Doc {
    GtkTextBuffer* buf = nullptr;
    std::string path;        // 空 = 未命名
    bool dirty = false;
    int cursor = 0;          // 切走时记住光标
    std::string name() const {
        if (path.empty()) return "untitled";
        size_t p = path.find_last_of('/');
        return (p == std::string::npos) ? path : path.substr(p + 1);
    }
};

static std::vector<Doc*> g_docs;
static int g_activeDoc = -1;

// 输出区每行对应的源码行号（0 = 不是错误行）
std::vector<int> g_errorLines;

Doc* ActiveDoc() {
    if (g_activeDoc < 0 || g_activeDoc >= (int)g_docs.size()) return nullptr;
    return g_docs[g_activeDoc];
}

void SyncToDoc() {          // 全局 → 当前文档
    Doc* d = ActiveDoc();
    if (d) { d->path = g_filePath; d->dirty = g_dirty; }
}
void SyncFromDoc() {        // 当前文档 → 全局
    Doc* d = ActiveDoc();
    if (!d) { g_filePath.clear(); g_dirty = false; return; }
    g_filePath = d->path;
    g_dirty = d->dirty;
}

void CreateTagsFor(GtkTextBuffer* b) {
    tag_kw      = gtk_text_buffer_create_tag(b, "kw",   "foreground", HEX_KW, NULL);
    tag_str     = gtk_text_buffer_create_tag(b, "str",  "foreground", HEX_STR, NULL);
    tag_num     = gtk_text_buffer_create_tag(b, "num",  "foreground", HEX_NUM, NULL);
    tag_cmt     = gtk_text_buffer_create_tag(b, "cmt",  "foreground", HEX_CMT,
                                             "style", PANGO_STYLE_ITALIC, NULL);
    tag_fn      = gtk_text_buffer_create_tag(b, "fn",   "foreground", HEX_FN, NULL);
    tag_type    = gtk_text_buffer_create_tag(b, "type", "foreground", HEX_TYPE, NULL);
    tag_match   = gtk_text_buffer_create_tag(b, "match", "background", "#515C6A", NULL);
    tag_curmatch= gtk_text_buffer_create_tag(b, "curmatch", "background", "#F5A623",
                                             "foreground", "#000000", NULL);
    tag_bracket = gtk_text_buffer_create_tag(b, "bracket", "background", "#4B4B4B",
                                             "foreground", "#FFD700", NULL);
}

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

// 加载自定义字体文件（.ttf/.otf）到当前进程。
// 用 fontconfig 的 AppFont 接口，不装到系统，进程退出自动释放。
bool LoadCustomFont(const std::string& path) {
    if (path.empty()) return false;
    return FcConfigAppFontAddFile(nullptr, (const FcChar8*)path.c_str()) == FcTrue;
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

// 前向声明
void OnChanged(GtkTextBuffer*, gpointer);
void OnMarkSet(GtkTextBuffer*, GtkTextIter*, GtkTextMark*, gpointer);

// 切换标签 / 关闭标签
void SwitchToDoc(int idx);
void CloseDoc(int idx);
void UpdateTabs();

// 渲染标签栏
void UpdateTabs() {
    if (!g_tab_box) return;
    SyncToDoc();

    GList* kids = gtk_container_get_children(GTK_CONTAINER(g_tab_box));
    for (GList* l = kids; l; l = l->next) gtk_widget_destroy(GTK_WIDGET(l->data));
    g_list_free(kids);

    for (int i = 0; i < (int)g_docs.size(); ++i) {
        Doc* d = g_docs[i];
        bool active = (i == g_activeDoc);

        GtkWidget* tab = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_widget_set_name(tab, active ? "tabActive" : "tabInactive");

        GtkWidget* dot = gtk_label_new(d->dirty ? "●" : "");
        gtk_widget_set_name(dot, "tabDot");

        GtkWidget* lbl = gtk_label_new(d->name().c_str());
        gtk_widget_set_name(lbl, active ? "tabLabel" : "tabLabelDim");

        GtkWidget* x = gtk_label_new("✕");
        gtk_widget_set_name(x, "tabClose");

        gtk_box_pack_start(GTK_BOX(tab), dot, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(tab), lbl, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(tab), x, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(g_tab_box), tab, FALSE, FALSE, 0);

        // 点击切换
        g_object_set_data(G_OBJECT(tab), "docIdx", GINT_TO_POINTER(i));
        g_signal_connect(tab, "button-press-event", G_CALLBACK(+[](GtkWidget* w, GdkEventButton* ev, gpointer) -> gboolean {
            int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "docIdx"));
            if (ev->button == 1) { SwitchToDoc(idx); return TRUE; }
            return FALSE;
        }), NULL);

        // 点 ✕ 关闭
        g_object_set_data(G_OBJECT(x), "docIdx", GINT_TO_POINTER(i));
        g_signal_connect(x, "button-press-event", G_CALLBACK(+[](GtkWidget* w, GdkEventButton* ev, gpointer) -> gboolean {
            if (ev->button != 1) return FALSE;
            int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "docIdx"));
            CloseDoc(idx);
            return TRUE;
        }), NULL);

        gtk_widget_show_all(tab);
    }
}

// ── 文件树 ──────────────────────────────
std::string ReadTextFile(const std::string& path);   // 前向声明
void NewDoc(const std::string& path, const std::string& content);
void ShowFindDialog();
void UpdateBracketMatch();
bool HandleAutoIndent(GdkEventKey* ev);
bool HandleAutoPair(GdkEventKey* ev);
void TriggerCompletion();
void HideCompletion();
void ShowProblemsPanel();
static GtkWidget* g_completionPopup;

static std::string g_rootDir;      // 当前项目根目录

bool IsSourceExt(const std::string& n) {
    size_t d = n.find_last_of('.');
    if (d == std::string::npos) return false;
    std::string e = n.substr(d + 1);
    return e == "chpp" || e == "chr" || e == "px";
}

// 打开一个文件（复用已开的标签）
void OpenPath(const std::string& path) {
    for (int i = 0; i < (int)g_docs.size(); ++i) {
        if (g_docs[i]->path == path) { SwitchToDoc(i); return; }
    }
    NewDoc(path, ReadTextFile(path));
}

// 递归扫描目录，填充容器
void ScanDir(const std::string& dir, GtkWidget* box, int depth) {
    if (depth > 6) return;   // 防止过深

    DIR* d = opendir(dir.c_str());
    if (!d) return;

    std::vector<std::string> files, dirs;
    struct dirent* ent;
    while ((ent = readdir(d)) != nullptr) {
        std::string n = ent->d_name;
        if (n == "." || n == "..") continue;
        if (n[0] == '.') continue;                  // 隐藏文件
        if (n == "node_modules" || n == "dist" || n == "build") continue;

        std::string full = dir + "/" + n;
        struct stat st;
        if (stat(full.c_str(), &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) dirs.push_back(n);
        else if (S_ISREG(st.st_mode) && IsSourceExt(n)) files.push_back(n);
    }
    closedir(d);

    std::sort(dirs.begin(), dirs.end());
    std::sort(files.begin(), files.end());

    // 目录在前
    for (const auto& dn : dirs) {
        GtkWidget* row = gtk_label_new(("  ▸ " + dn).c_str());
        gtk_widget_set_name(row, "fileRowDir");
        gtk_widget_set_halign(row, GTK_ALIGN_START);
        gtk_widget_set_margin_start(row, depth * 12);
        gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
        ScanDir(dir + "/" + dn, box, depth + 1);
    }
    // 文件
    for (const auto& fn : files) {
        std::string full = dir + "/" + fn;
        GtkWidget* row = gtk_label_new(("  " + fn).c_str());
        gtk_widget_set_name(row, "fileRow");
        gtk_widget_set_halign(row, GTK_ALIGN_START);
        gtk_widget_set_margin_start(row, depth * 12);
        gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);

        // 点击打开
        std::string* pPath = new std::string(full);
        g_signal_connect(row, "button-press-event", G_CALLBACK(+[](GtkWidget* w, GdkEventButton* ev, gpointer data) -> gboolean {
            if (ev->button != 1) return FALSE;
            std::string* p = (std::string*)data;
            OpenPath(*p);
            return TRUE;
        }), pPath);
    }
}

void UpdateFileList() {
    if (!g_file_box) return;
    GList* kids = gtk_container_get_children(GTK_CONTAINER(g_file_box));
    for (GList* l = kids; l; l = l->next) gtk_widget_destroy(GTK_WIDGET(l->data));
    g_list_free(kids);

    // 根目录：当前文件所在目录
    if (!g_filePath.empty()) {
        size_t p = g_filePath.find_last_of('/');
        if (p != std::string::npos) g_rootDir = g_filePath.substr(0, p);
    }
    if (g_rootDir.empty()) {
        char cwd[4096];
        if (getcwd(cwd, sizeof(cwd))) g_rootDir = cwd;
    }

    // 根目录名
    std::string rootName = g_rootDir;
    size_t p = rootName.find_last_of('/');
    if (p != std::string::npos && p + 1 < rootName.size()) rootName = rootName.substr(p + 1);
    GtkWidget* root = gtk_label_new(("▾ " + rootName).c_str());
    gtk_widget_set_name(root, "fileRowDir");
    gtk_widget_set_halign(root, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(g_file_box), root, FALSE, FALSE, 0);

    ScanDir(g_rootDir, g_file_box, 1);
    gtk_widget_show_all(g_file_box);
}

// ── 多标签操作 ──────────────────────────
void NewDoc(const std::string& path, const std::string& content) {
    Doc* d = new Doc();
    d->buf = gtk_text_buffer_new(NULL);
    d->path = path;
    CreateTagsFor(d->buf);              // 注意：会重设全局 tag 指针，切换时需重建
    gtk_text_buffer_set_text(d->buf, content.c_str(), -1);
    d->dirty = false;
    g_docs.push_back(d);
    SwitchToDoc((int)g_docs.size() - 1);
}

void SwitchToDoc(int idx) {
    if (idx < 0 || idx >= (int)g_docs.size()) return;

    // 保存当前文档的光标位置
    Doc* cur = ActiveDoc();
    if (cur && cur->buf == g_textbuffer) {
        GtkTextMark* m = gtk_text_buffer_get_insert(g_textbuffer);
        GtkTextIter it;
        gtk_text_buffer_get_iter_at_mark(g_textbuffer, &it, m);
        cur->cursor = gtk_text_iter_get_offset(&it);
        SyncToDoc();
    }

    g_activeDoc = idx;
    Doc* d = g_docs[idx];
    g_textbuffer = d->buf;

    // 重新绑定到 textview
    gtk_text_view_set_buffer(GTK_TEXT_VIEW(g_textview), d->buf);

    // 给新 buffer 绑信号（每个 buffer 独立）
    g_signal_connect(d->buf, "changed", G_CALLBACK(OnChanged), NULL);
    g_signal_connect(d->buf, "mark-set", G_CALLBACK(OnMarkSet), NULL);

    // 这个 buffer 的 tag 才是当前有效的
    CreateTagsFor(d->buf);

    SyncFromDoc();
    HighlightBuffer();
    UpdateGutter();
    UpdateCurrentLine();
    UpdateTitle();
    UpdateFileList();

    // 恢复光标
    GtkTextIter it;
    gtk_text_buffer_get_iter_at_offset(d->buf, &it, d->cursor);
    gtk_text_buffer_place_cursor(d->buf, &it);
}

void CloseDoc(int idx) {
    if (idx < 0 || idx >= (int)g_docs.size()) return;
    if (g_docs.size() == 1) {
        // 最后一个：不关，只清空
        Doc* d = g_docs[0];
        gtk_text_buffer_set_text(d->buf, "", -1);
        d->path.clear(); d->dirty = false; d->cursor = 0;
        SwitchToDoc(0);
        return;
    }

    Doc* d = g_docs[idx];
    g_docs.erase(g_docs.begin() + idx);

    if (g_activeDoc >= (int)g_docs.size()) g_activeDoc = (int)g_docs.size() - 1;
    else if (idx < g_activeDoc) g_activeDoc--;

    // 释放旧 buffer 引用
    if (d->buf) g_object_unref(d->buf);
    delete d;

    SwitchToDoc(g_activeDoc);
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

// 错误行号映射（定义见下方「错误定位」）
extern std::vector<int> g_errorLines;
int ExtractLineNo(const std::string& line);

void AppendOutput(const std::string& line) {
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(g_output_buffer, &end);
    std::string s = line + "\n";
    gtk_text_buffer_insert(g_output_buffer, &end, s.c_str(), -1);
    // 自动识别错误行，记录可跳转的行号
    g_errorLines.push_back(ExtractLineNo(line));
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

// ── 括号匹配 ────────────────────────────
// 光标在括号旁时，高亮配对的那个
void UpdateBracketMatch() {
    if (!tag_bracket) return;

    GtkTextIter bs, be;
    gtk_text_buffer_get_bounds(g_textbuffer, &bs, &be);
    gtk_text_buffer_remove_tag(g_textbuffer, tag_bracket, &bs, &be);

    GtkTextMark* m = gtk_text_buffer_get_insert(g_textbuffer);
    GtkTextIter cur;
    gtk_text_buffer_get_iter_at_mark(g_textbuffer, &cur, m);
    int off = gtk_text_iter_get_offset(&cur);
    int len = gtk_text_buffer_get_char_count(g_textbuffer);

    // 看光标前后哪个是括号
    int probe = -1;
    for (int delta = -1; delta <= 0; ++delta) {
        int p = off + delta;
        if (p < 0 || p >= len) continue;
        GtkTextIter it;
        gtk_text_buffer_get_iter_at_offset(g_textbuffer, &it, p);
        gunichar ch = gtk_text_iter_get_char(&it);
        if (ch=='(' || ch==')' || ch=='[' || ch==']' || ch=='{' || ch=='}') { probe = p; break; }
    }
    if (probe < 0) return;

    GtkTextIter pit;
    gtk_text_buffer_get_iter_at_offset(g_textbuffer, &pit, probe);
    gunichar pc = gtk_text_iter_get_char(&pit);

    gunichar open, close;
    bool forward;
    if (pc=='(' ) { open='('; close=')'; forward=true; }
    else if (pc==')') { open='('; close=')'; forward=false; }
    else if (pc=='[') { open='['; close=']'; forward=true; }
    else if (pc==']') { open='['; close=']'; forward=false; }
    else if (pc=='{') { open='{'; close='}'; forward=true; }
    else if (pc=='}') { open='{'; close='}'; forward=false; }
    else return;

    int depth = 0;
    int found = -1;
    int step = forward ? 1 : -1;
    for (int p = probe; p >= 0 && p < len; p += step) {
        GtkTextIter it;
        gtk_text_buffer_get_iter_at_offset(g_textbuffer, &it, p);
        gunichar ch = gtk_text_iter_get_char(&it);
        if (ch == close) {
            if (forward) { depth++; if (depth==1 && p!=probe) { found=p; break; } }
            else { if (depth==0 && p==probe) { /* 起点本身 */ } depth--; }
        } else if (ch == open) {
            if (forward) { depth--; if (depth==0) { found=p; break; } }
            else { depth++; if (depth==1) { found=p; break; } }
        }
    }
    if (found < 0) return;

    GtkTextIter s1, e1, s2, e2;
    gtk_text_buffer_get_iter_at_offset(g_textbuffer, &s1, probe);
    gtk_text_buffer_get_iter_at_offset(g_textbuffer, &e1, probe+1);
    gtk_text_buffer_get_iter_at_offset(g_textbuffer, &s2, found);
    gtk_text_buffer_get_iter_at_offset(g_textbuffer, &e2, found+1);
    gtk_text_buffer_apply_tag(g_textbuffer, tag_bracket, &s1, &e1);
    gtk_text_buffer_apply_tag(g_textbuffer, tag_bracket, &s2, &e2);
}

// ── 自动缩进 / 括号配对 / 补全 ────────────
// 返回 true 表示已处理，不再交给默认行为
bool HandleAutoIndent(GdkEventKey* ev) {
    // 只处理 Enter
    if (ev->keyval != GDK_KEY_Return && ev->keyval != GDK_KEY_KP_Enter) return false;

    GtkTextIter cur;
    GtkTextMark* m = gtk_text_buffer_get_insert(g_textbuffer);
    gtk_text_buffer_get_iter_at_mark(g_textbuffer, &cur, m);

    // 取当前行光标前的空白
    GtkTextIter ls = cur;
    gtk_text_iter_set_line_offset(&ls, 0);
    char* lineText = gtk_text_buffer_get_text(g_textbuffer, &ls, &cur, FALSE);
    std::string prefix(lineText ? lineText : "");
    g_free(lineText);

    // 只保留空白部分
    std::string indent;
    for (char c : prefix) {
        if (c == ' ' || c == '\t') indent += c;
        else break;
    }

    // 光标前是不是 { 或 ( 或 [
    gunichar prevCh = 0;
    if (gtk_text_iter_get_offset(&cur) > 0) {
        GtkTextIter p = cur;
        gtk_text_iter_backward_char(&p);
        prevCh = gtk_text_iter_get_char(&p);
    }

    bool needExtra = (prevCh == '{' || prevCh == '(' || prevCh == '[');
    std::string tab(g_settings.tabWidth, ' ');

    std::string insert = "\n" + indent;
    if (needExtra) insert += tab;

    g_updating = true;
    gtk_text_buffer_begin_user_action(g_textbuffer);
    gtk_text_buffer_insert_at_cursor(g_textbuffer, insert.c_str(), -1);

    // 如果是 { 且后面紧跟 }，自动补一行闭合
    if (needExtra) {
        GtkTextIter c2;
        GtkTextMark* m2 = gtk_text_buffer_get_insert(g_textbuffer);
        gtk_text_buffer_get_iter_at_mark(g_textbuffer, &c2, m2);
        int after = gtk_text_iter_get_offset(&c2);
        if (after < gtk_text_buffer_get_char_count(g_textbuffer)) {
            GtkTextIter n = c2;
            gunichar nc = gtk_text_iter_get_char(&n);
            if ((prevCh=='{' && nc=='}') || (prevCh=='(' && nc==')') || (prevCh=='[' && nc==']')) {
                std::string tail = "\n" + indent;
                gtk_text_buffer_insert_at_cursor(g_textbuffer, tail.c_str(), -1);
                // 光标回到中间那行
                GtkTextIter back = c2;
                gtk_text_buffer_place_cursor(g_textbuffer, &back);
            }
        }
    }

    gtk_text_buffer_end_user_action(g_textbuffer);
    g_updating = false;

    HighlightBuffer();
    UpdateGutter();
    UpdateCurrentLine();
    g_dirty = true;
    SyncToDoc();
    return true;   // 自己处理了，不走默认
}

// 自动配对括号/引号
bool HandleAutoPair(GdkEventKey* ev) {
    gunichar ch = gdk_keyval_to_unicode(ev->keyval);
    if (!ch) return false;

    char open = 0, close = 0;
    if (ch == '(') { open = '('; close = ')'; }
    else if (ch == '[') { open = '['; close = ']'; }
    else if (ch == '{') { open = '{'; close = '}'; }
    else if (ch == '"') { open = '"'; close = '"'; }
    else if (ch == '\'') { open = '\''; close = '\''; }
    else return false;

    // 有选中内容时包裹
    GtkTextIter ss, se;
    if (gtk_text_buffer_get_selection_bounds(g_textbuffer, &ss, &se)) {
        char* selC = gtk_text_buffer_get_text(g_textbuffer, &ss, &se, FALSE);
        std::string sel(selC ? selC : "");
        g_free(selC);

        std::string wrapped = std::string(1, open) + sel + std::string(1, close);
        g_updating = true;
        gtk_text_buffer_begin_user_action(g_textbuffer);
        gtk_text_buffer_delete(g_textbuffer, &ss, &se);
        gtk_text_buffer_insert(g_textbuffer, &ss, wrapped.c_str(), -1);
        gtk_text_buffer_end_user_action(g_textbuffer);
        g_updating = false;
        HighlightBuffer();
        UpdateGutter();
        g_dirty = true;
        SyncToDoc();
        return true;
    }

    // 无选中：插入配对
    std::string pair = std::string(1, open) + std::string(1, close);
    g_updating = true;
    gtk_text_buffer_begin_user_action(g_textbuffer);
    gtk_text_buffer_insert_at_cursor(g_textbuffer, pair.c_str(), -1);
    // 光标移到中间
    GtkTextIter cur;
    GtkTextMark* m = gtk_text_buffer_get_insert(g_textbuffer);
    gtk_text_buffer_get_iter_at_mark(g_textbuffer, &cur, m);
    gtk_text_iter_backward_char(&cur);
    gtk_text_buffer_place_cursor(g_textbuffer, &cur);
    gtk_text_buffer_end_user_action(g_textbuffer);
    g_updating = false;
    HighlightBuffer();
    UpdateGutter();
    g_dirty = true;
    SyncToDoc();
    return true;
}

// ── 自动补全 ────────────────────────────
// 收集当前文档里的标识符（简单版：扫描全文）
std::vector<std::string> CollectIdentifiers() {
    std::vector<std::string> out;
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(g_textbuffer, &s, &e);
    char* text = gtk_text_buffer_get_text(g_textbuffer, &s, &e, FALSE);
    std::string code(text ? text : "");
    g_free(text);

    std::string cur;
    for (size_t i = 0; i <= code.size(); ++i) {
        char c = (i < code.size()) ? code[i] : ' ';
        if (IsIdentChar(c)) cur += c;
        else {
            if (cur.size() >= 2 && !IsKeyword(cur)) out.push_back(cur);
            cur.clear();
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

// 取光标前的单词
std::string WordBeforeCursor() {
    GtkTextIter cur;
    GtkTextMark* m = gtk_text_buffer_get_insert(g_textbuffer);
    gtk_text_buffer_get_iter_at_mark(g_textbuffer, &cur, m);

    std::string w;
    GtkTextIter it = cur;
    while (gtk_text_iter_backward_char(&it)) {
        gunichar ch = gtk_text_iter_get_char(&it);
        if (ch < 128 && IsIdentChar((char)ch)) w = std::string(1, (char)ch) + w;
        else break;
    }
    return w;
}

// 插入补全词
void AcceptCompletion(const std::string& full) {
    std::string typed = WordBeforeCursor();
    std::string rest = full.substr(typed.size());
    if (rest.empty()) return;

    g_updating = true;
    gtk_text_buffer_insert_at_cursor(g_textbuffer, rest.c_str(), -1);
    g_updating = false;
    HighlightBuffer();
    UpdateGutter();
    g_dirty = true;
    SyncToDoc();
}

// 显示补全列表
void ShowCompletion(const std::vector<std::string>& cands, const std::string& typed) {
    if (cands.empty()) return;

    GtkWidget* pop = gtk_window_new(GTK_WINDOW_POPUP);
    gtk_window_set_transient_for(GTK_WINDOW(pop), GTK_WINDOW(g_window));
    GtkWidget* list = gtk_list_box_new();
    gtk_widget_set_name(list, "completionList");
    gtk_container_add(GTK_CONTAINER(pop), list);

    for (const auto& c : cands) {
        GtkWidget* row = gtk_label_new(c.c_str());
        gtk_widget_set_halign(row, GTK_ALIGN_START);
        gtk_widget_set_margin_start(row, 8);
        gtk_list_box_insert(GTK_LIST_BOX(list), row, -1);
    }

    gtk_widget_show_all(pop);

    // 定位到光标下方
    GdkRectangle rect;
    gtk_text_view_get_cursor_locations(GTK_TEXT_VIEW(g_textview), NULL, &rect, NULL);
    int wx, wy;
    gtk_text_view_buffer_to_window_coords(GTK_TEXT_VIEW(g_textview),
        GTK_TEXT_WINDOW_WIDGET, rect.x, rect.y + rect.height, &wx, &wy);
    int gx, gy;
    gtk_widget_translate_coordinates(g_textview, g_window, wx, wy, &gx, &gy);
    gtk_window_move(GTK_WINDOW(pop), gx, gy);

    g_completionPopup = pop;
}

// 触发补全（Ctrl+Space）
void TriggerCompletion() {
    std::string typed = WordBeforeCursor();
    if (typed.empty()) return;

    auto all = CollectIdentifiers();
    std::vector<std::string> cands;
    for (const auto& w : all) {
        if (w.size() > typed.size() && w.compare(0, typed.size(), typed) == 0)
            cands.push_back(w);
        if (cands.size() >= 10) break;
    }
    if (cands.size() == 1) { AcceptCompletion(cands[0]); return; }
    ShowCompletion(cands, typed);
}

void HideCompletion() {
    if (g_completionPopup) {
        gtk_widget_destroy(g_completionPopup);
        g_completionPopup = nullptr;
    }
}

// ── 查找 / 替换 ─────────────────────────
static std::string g_lastFind;
static std::string g_lastReplace;

// 找到下一个匹配，返回 true
bool FindNext(const std::string& needle, bool forward, bool fromCursor) {
    if (needle.empty()) return false;

    GtkTextIter start, end;
    if (fromCursor) {
        GtkTextMark* m = gtk_text_buffer_get_insert(g_textbuffer);
        GtkTextIter cur;
        gtk_text_buffer_get_iter_at_mark(g_textbuffer, &cur, m);
        if (forward) { start = cur; gtk_text_buffer_get_end_iter(g_textbuffer, &end); }
        else { gtk_text_buffer_get_start_iter(g_textbuffer, &start); end = cur; }
    } else {
        gtk_text_buffer_get_bounds(g_textbuffer, &start, &end);
    }

    // 清除旧的匹配高亮
    GtkTextIter bs, be;
    gtk_text_buffer_get_bounds(g_textbuffer, &bs, &be);
    gtk_text_buffer_remove_tag(g_textbuffer, tag_curmatch, &bs, &be);

    GtkTextIter matchStart, matchEnd;
    bool found = forward
        ? gtk_text_iter_forward_search(&start, needle.c_str(), GTK_TEXT_SEARCH_TEXT_ONLY,
                                       &matchStart, &matchEnd, &end)
        : gtk_text_iter_backward_search(&end, needle.c_str(), GTK_TEXT_SEARCH_TEXT_ONLY,
                                        &matchStart, &matchEnd, &start);

    if (found) {
        gtk_text_buffer_select_range(g_textbuffer, &matchStart, &matchEnd);
        gtk_text_buffer_apply_tag(g_textbuffer, tag_curmatch, &matchStart, &matchEnd);
        // 滚动到可见
        GtkTextIter it = matchStart;
        gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(g_textview), &it, 0.1, FALSE, 0, 0);
        return true;
    }
    return false;
}

// 替换当前选中（如果正好是匹配）
int ReplaceAll(const std::string& needle, const std::string& repl) {
    if (needle.empty()) return 0;
    int count = 0;
    g_updating = true;

    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(g_textbuffer, &start, &end);

    // 从后往前替换，避免偏移失效
    std::vector<std::pair<int,int>> hits;
    GtkTextIter it = start;
    while (true) {
        GtkTextIter ms, me;
        if (!gtk_text_iter_forward_search(&it, needle.c_str(), GTK_TEXT_SEARCH_TEXT_ONLY,
                                          &ms, &me, &end)) break;
        hits.push_back({gtk_text_iter_get_offset(&ms), gtk_text_iter_get_offset(&me)});
        it = me;
    }

    for (int i = (int)hits.size() - 1; i >= 0; --i) {
        GtkTextIter s2, e2;
        gtk_text_buffer_get_iter_at_offset(g_textbuffer, &s2, hits[i].first);
        gtk_text_buffer_get_iter_at_offset(g_textbuffer, &e2, hits[i].second);
        gtk_text_buffer_delete(g_textbuffer, &s2, &e2);
        gtk_text_buffer_insert(g_textbuffer, &s2, repl.c_str(), -1);
        ++count;
    }

    g_updating = false;
    g_dirty = true;
    SyncToDoc();
    HighlightBuffer();
    UpdateGutter();
    UpdateTitle();
    UpdateTabs();
    return count;
}

// 从按钮取输入框文字
static std::string BtnEntry(GtkWidget* btn, const char* key) {
    GtkWidget* w = (GtkWidget*)g_object_get_data(G_OBJECT(btn), key);
    if (!w) return "";
    return gtk_entry_get_text(GTK_ENTRY(w));
}

static void OnFindNext(GtkWidget* btn, gpointer) {
    g_lastFind = BtnEntry(btn, "e1");
    if (!FindNext(g_lastFind, true, true))
        FindNext(g_lastFind, true, false);
}
static void OnFindPrev(GtkWidget* btn, gpointer) {
    g_lastFind = BtnEntry(btn, "e1");
    if (!FindNext(g_lastFind, false, true))
        FindNext(g_lastFind, false, false);
}
static void OnReplaceOne(GtkWidget* btn, gpointer) {
    g_lastFind = BtnEntry(btn, "e1");
    g_lastReplace = BtnEntry(btn, "e2");

    GtkTextIter ts, te;
    if (gtk_text_buffer_get_selection_bounds(g_textbuffer, &ts, &te)) {
        char* selC = gtk_text_buffer_get_text(g_textbuffer, &ts, &te, FALSE);
        std::string sel(selC ? selC : "");
        g_free(selC);
        if (sel == g_lastFind) {
            g_updating = true;
            gtk_text_buffer_delete(g_textbuffer, &ts, &te);
            gtk_text_buffer_insert(g_textbuffer, &ts, g_lastReplace.c_str(), -1);
            g_updating = false;
            g_dirty = true;
            SyncToDoc();
            HighlightBuffer();
            UpdateGutter();
            UpdateTitle();
        }
    }
    FindNext(g_lastFind, true, true);
}
static void OnReplaceAll(GtkWidget* btn, gpointer) {
    g_lastFind = BtnEntry(btn, "e1");
    g_lastReplace = BtnEntry(btn, "e2");
    int n = ReplaceAll(g_lastFind, g_lastReplace);
    AppendOutput("替换了 " + std::to_string(n) + " 处");
}

// 查找替换对话框
void ShowFindDialog() {
    GtkWidget* dlg = gtk_dialog_new_with_buttons("查找 / 替换", GTK_WINDOW(g_window),
        (GtkDialogFlags)(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        "关闭", GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 420, 200);

    GtkWidget* area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    GtkWidget* grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
    gtk_widget_set_margin_start(grid, 16);
    gtk_widget_set_margin_end(grid, 16);
    gtk_widget_set_margin_top(grid, 12);
    gtk_widget_set_margin_bottom(grid, 8);
    gtk_box_pack_start(GTK_BOX(area), grid, TRUE, TRUE, 0);

    GtkWidget* l1 = gtk_label_new("查找");
    GtkWidget* e1 = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(e1), g_lastFind.c_str());
    gtk_widget_set_hexpand(e1, TRUE);

    GtkWidget* l2 = gtk_label_new("替换");
    GtkWidget* e2 = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(e2), g_lastReplace.c_str());
    gtk_widget_set_hexpand(e2, TRUE);

    GtkWidget* btnPrev = gtk_button_new_with_label("上一个");
    GtkWidget* btnNext = gtk_button_new_with_label("下一个");
    GtkWidget* btnRepl = gtk_button_new_with_label("替换");
    GtkWidget* btnAll  = gtk_button_new_with_label("全部替换");

    GtkWidget* hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(hb), btnPrev, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), btnNext, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), btnRepl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), btnAll,  FALSE, FALSE, 0);

    gtk_grid_attach(GTK_GRID(grid), l1, 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), e1, 1, 0, 2, 1);
    gtk_grid_attach(GTK_GRID(grid), l2, 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), e2, 1, 1, 2, 1);
    gtk_grid_attach(GTK_GRID(grid), hb, 0, 2, 3, 1);

    // 回调数据（用 g_object_set_data 挂在按钮上，避免生命周期问题）
    g_object_set_data(G_OBJECT(btnNext), "e1", e1);
    g_object_set_data(G_OBJECT(btnPrev), "e1", e1);
    g_object_set_data(G_OBJECT(btnRepl), "e1", e1);
    g_object_set_data(G_OBJECT(btnRepl), "e2", e2);
    g_object_set_data(G_OBJECT(btnAll),  "e1", e1);
    g_object_set_data(G_OBJECT(btnAll),  "e2", e2);

    g_signal_connect(btnNext, "clicked", G_CALLBACK(OnFindNext), NULL);
    g_signal_connect(btnPrev, "clicked", G_CALLBACK(OnFindPrev), NULL);
    g_signal_connect(btnRepl, "clicked", G_CALLBACK(OnReplaceOne), NULL);
    g_signal_connect(btnAll,  "clicked", G_CALLBACK(OnReplaceAll), NULL);

    gtk_widget_show_all(dlg);
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}

void OnFind(GtkMenuItem*, gpointer) { ShowFindDialog(); }

// ── 错误定位 ────────────────────────────
// chpp 的报错格式：line N: xxx  或  N:M: xxx

// 从一行文本里抽取行号
int ExtractLineNo(const std::string& line) {
    // 形如 "line 12: ..."
    size_t p = line.find("line ");
    if (p != std::string::npos) {
        size_t i = p + 5;
        int n = 0;
        bool got = false;
        while (i < line.size() && line[i] >= '0' && line[i] <= '9') {
            n = n * 10 + (line[i] - '0');
            ++i; got = true;
        }
        if (got && n > 0) return n;
    }
    // 形如 "12:34: ..." 或 "12: ..."
    size_t c = line.find(':');
    if (c != std::string::npos && c > 0 && c <= 6) {
        bool allDigit = true;
        for (size_t i = 0; i < c; ++i)
            if (line[i] < '0' || line[i] > '9') { allDigit = false; break; }
        if (allDigit) {
            int n = atoi(line.substr(0, c).c_str());
            if (n > 0) return n;
        }
    }
    return 0;
}

// 跳转到指定行并高亮
void GotoLine(int lineNo) {
    if (lineNo <= 0) return;
    int total = gtk_text_buffer_get_line_count(g_textbuffer);
    if (lineNo > total) lineNo = total;

    GtkTextIter it;
    gtk_text_buffer_get_iter_at_line(g_textbuffer, &it, lineNo - 1);

    // 选中整行
    GtkTextIter le = it;
    if (!gtk_text_iter_ends_line(&le)) gtk_text_iter_forward_to_line_end(&le);
    gtk_text_buffer_select_range(g_textbuffer, &it, &le);

    // 滚动过去
    GtkTextIter top = it;
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(g_textview), &top, 0.2, FALSE, 0, 0);
    gtk_widget_grab_focus(g_textview);
}

// 输出区点击：找对应行号跳转
gboolean OnOutputClick(GtkWidget*, GdkEventButton* ev, gpointer) {
    if (ev->button != 1) return FALSE;

    // 找点击位置的文本行
    GtkTextIter it;
    int bx, by;
    gtk_text_view_window_to_buffer_coords(GTK_TEXT_VIEW(g_output),
        GTK_TEXT_WINDOW_WIDGET, (int)ev->x, (int)ev->y, &bx, &by);
    gtk_text_view_get_iter_at_location(GTK_TEXT_VIEW(g_output), &it, bx, by);
    int line = gtk_text_iter_get_line(&it);

    if (line >= 0 && line < (int)g_errorLines.size() && g_errorLines[line] > 0) {
        GotoLine(g_errorLines[line]);
        return TRUE;
    }
    return FALSE;
}

// 错误列表（问题面板用）
struct ErrItem { int line; std::string msg; };
static std::vector<ErrItem> g_errors;

void CollectErrors() {
    g_errors.clear();
    for (size_t i = 0; i < g_errorLines.size(); ++i) {
        if (g_errorLines[i] > 0) {
            g_errors.push_back({g_errorLines[i], ""});
        }
    }
}

// 显示问题面板（错误列表，点击跳转）
void ShowProblemsPanel() {
    CollectErrors();
    if (g_errors.empty()) {
        GtkWidget* d = gtk_message_dialog_new(GTK_WINDOW(g_window),
            GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK,
            "没有发现问题。");
        gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        return;
    }

    GtkWidget* dlg = gtk_dialog_new_with_buttons("问题", GTK_WINDOW(g_window),
        (GtkDialogFlags)(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        "关闭", GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 480, 300);

    GtkWidget* area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    GtkWidget* scroll = gtk_scrolled_window_new(NULL, NULL);
    GtkWidget* list = gtk_list_box_new();
    gtk_container_add(GTK_CONTAINER(scroll), list);
    gtk_box_pack_start(GTK_BOX(area), scroll, TRUE, TRUE, 0);

    for (const auto& e : g_errors) {
        char buf[128];
        snprintf(buf, sizeof(buf), "第 %d 行", e.line);
        GtkWidget* row = gtk_label_new(buf);
        gtk_widget_set_halign(row, GTK_ALIGN_START);
        gtk_widget_set_margin_start(row, 12);
        gtk_widget_set_margin_top(row, 6);
        gtk_widget_set_margin_bottom(row, 6);
        gtk_list_box_insert(GTK_LIST_BOX(list), row, -1);

        g_object_set_data(G_OBJECT(row), "line", GINT_TO_POINTER(e.line));
        g_signal_connect(row, "button-press-event", G_CALLBACK(+[](GtkWidget* w, GdkEventButton* ev, gpointer) -> gboolean {
            if (ev->button != 1) return FALSE;
            int ln = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "line"));
            GotoLine(ln);
            return TRUE;
        }), NULL);
    }

    gtk_widget_show_all(dlg);
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}

// AppendOutput 的增强版：记录行号映射
void AppendOutputWithLine(const std::string& line, int srcLine) {
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(g_output_buffer, &end);
    std::string s = line + "\n";
    gtk_text_buffer_insert(g_output_buffer, &end, s.c_str(), -1);
    g_errorLines.push_back(srcLine);
}

// ── 运行 / 编译 ─────────────────────────
// 取当前可执行文件所在目录（跨平台）
static std::string ExeDir() {
#ifdef _WIN32
    char buf[MAX_PATH];
    DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return "";
    std::string dir(buf, n);
    size_t p = dir.find_last_of("\\/");
    return (p == std::string::npos) ? "" : dir.substr(0, p);
#else
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return "";
    buf[n] = 0;
    std::string dir(buf);
    size_t p = dir.find_last_of('/');
    return (p == std::string::npos) ? "" : dir.substr(0, p);
#endif
}

// 文件是否可执行（Windows 只看存不存在，扩展名已隐含可执行）
static bool IsExecutable(const std::string& path) {
#ifdef _WIN32
    return access(path.c_str(), 0) == 0;
#else
    return access(path.c_str(), X_OK) == 0;
#endif
}

// 执行命令并收集输出（供 EnsureChpp / 运行 / 编译共用）
std::string RunCapture(const std::string& cmd) {
    std::string result;
    FILE* pipe = popen((cmd + " 2>&1").c_str(), "r");
    if (!pipe) return "[错误] 无法执行命令";
    char buf[4096];
    while (fgets(buf, sizeof(buf), pipe)) result += buf;
    pclose(pipe);
    return result;
}

std::string FindChpp() {
    std::string dir = ExeDir();
#ifdef _WIN32
    const char* names[] = { "chpp.exe", "chpp" };
#else
    const char* names[] = { "chpp", "chpp.exe" };
#endif
    if (!dir.empty()) {
        for (const char* nm : names) {
            std::string cand = dir + "/" + nm;
            if (IsExecutable(cand)) return cand;
        }
    }
#ifdef _WIN32
    return "chpp.exe";
#else
    return "chpp";
#endif
}

// ── 自动下载 chpp（同目录没有时）────────────
// 版本号查 GitHub API，下载走 gh-proxy 加速。
static const char* kGhProxyPrefix = "https://gh-proxy.com/";

// 取远端最新 tag（失败返回空）
static std::string FetchLatestChppTag() {
    std::string cmd =
        "curl -sSL --max-time 15 -H 'User-Agent: ChronosppStudio' "
        "-H 'Accept: application/vnd.github+json' "
        "'https://api.github.com/repos/polear234/chronospp/releases/latest' 2>/dev/null";
    std::string json = RunCapture(cmd);
    if (json.empty()) {
        std::string cmd2 =
            "wget -q -O - --timeout=15 "
            "'https://api.github.com/repos/polear234/chronospp/releases/latest' 2>/dev/null";
        json = RunCapture(cmd2);
    }
    if (json.empty()) return "";
    // 抠 "tag_name":"v2.4.0"
    size_t p = json.find("\"tag_name\"");
    if (p == std::string::npos) return "";
    p = json.find(':', p);
    if (p == std::string::npos) return "";
    p = json.find('"', p);
    if (p == std::string::npos) return "";
    size_t e = json.find('"', p + 1);
    if (e == std::string::npos) return "";
    return json.substr(p + 1, e - p - 1);
}

// 下载 chpp 到指定目录；返回落盘路径，失败返回空
static std::string DownloadChpp(const std::string& dir, const std::string& tag,
                                bool quiet) {
#ifdef _WIN32
    const char* fname = "chpp.exe";
    const char* asset = "chpp-windows-amd64.exe";
#else
    const char* fname = "chpp";
    const char* asset = "chpp-linux-amd64";
#endif
    std::string ver = tag;
    if (!ver.empty() && ver[0] == 'v') ver = ver.substr(1);
    if (ver.empty()) ver = "latest";

    std::string out = dir + "/" + fname;
    std::string tmp = out + ".part";

    // 直链（带 gh-proxy 加速）
    std::string raw =
        "https://github.com/polear234/chronospp/releases/download/v" + ver +
        "/" + asset;
    std::string url = std::string(kGhProxyPrefix) + raw;

    if (!quiet) AppendOutput("  下载 chpp v" + ver + " …");

    std::string cmd =
        "curl -L --max-time 180 -H 'User-Agent: ChronosppStudio' -o \"" + tmp +
        "\" \"" + url + "\" 2>/dev/null";
    RunCapture(cmd);

    // curl 失败则回退 wget
    struct stat st;
    if (stat(tmp.c_str(), &st) != 0 || st.st_size < 100000) {
        if (!quiet) AppendOutput("  curl 失败，改用 wget 重试…");
        std::string cmd2 = "wget -q -O \"" + tmp + "\" --timeout=180 \"" + url + "\" 2>/dev/null";
        RunCapture(cmd2);
    }

    if (stat(tmp.c_str(), &st) != 0 || st.st_size < 100000) {
        remove(tmp.c_str());
        if (!quiet) AppendOutput("  [错误] 下载失败（网络或代理不可用）");
        return "";
    }

    // 校验可执行文件头（Windows 要 MZ，Linux 要 ELF 的 0x7F 'E' 'L' 'F'）
    FILE* f = fopen(tmp.c_str(), "rb");
    if (!f) { remove(tmp.c_str()); return ""; }
    unsigned char hdr[4] = {0, 0, 0, 0};
    size_t rd = fread(hdr, 1, 4, f);
    fclose(f);
    bool ok = false;
#ifdef _WIN32
    ok = (rd >= 2 && hdr[0] == 'M' && hdr[1] == 'Z');
#else
    ok = (rd >= 4 && hdr[0] == 0x7F && hdr[1] == 'E' && hdr[2] == 'L' && hdr[3] == 'F');
#endif
    if (!ok) {
        remove(tmp.c_str());
        if (!quiet) AppendOutput("  [错误] 下载内容不是有效的可执行文件");
        return "";
    }

    remove(out.c_str());
    if (rename(tmp.c_str(), out.c_str()) != 0) {
        remove(tmp.c_str());
        return "";
    }
#ifndef _WIN32
    chmod(out.c_str(), 0755);
#endif
    if (!quiet) AppendOutput("  ✓ chpp 已就绪: " + out);
    return out;
}

// 确保 chpp 可用：先找同目录，没有就自动下载
std::string EnsureChpp(bool quiet) {
    std::string found = FindChpp();
    std::string dir = ExeDir();
    if (dir.empty()) dir = ".";

    // 找到且确实存在 -> 直接用
    if (IsExecutable(found) || found.find('/') != std::string::npos) {
        struct stat st;
        if (stat(found.c_str(), &st) == 0) return found;
    }

    if (!quiet) AppendOutput("> 未找到 chpp，尝试自动下载…");
    std::string tag = FetchLatestChppTag();
    if (tag.empty() && !quiet) AppendOutput("  [警告] 查不到最新版本，尝试 latest 直链");
    std::string got = DownloadChpp(dir, tag, quiet);
    if (!got.empty()) return got;
    return found;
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
    std::string out = RunCapture("\"" + EnsureChpp(false) + "\" run \"" + g_filePath + "\"");
    if (!out.empty()) {
        // 逐行追加，让错误行能点击跳转
        std::istringstream iss(out);
        std::string ln;
        while (std::getline(iss, ln)) {
            if (!ln.empty() && ln.back() == '\r') ln.pop_back();
            AppendOutput(ln);
        }
    }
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
    std::string out = RunCapture("\"" + EnsureChpp(false) + "\" build \"" + g_filePath + "\" -o \"" + exePath + "\"");
    if (!out.empty()) {
        std::istringstream iss(out);
        std::string ln;
        while (std::getline(iss, ln)) {
            if (!ln.empty() && ln.back() == '\r') ln.pop_back();
            AppendOutput(ln);
        }
    }
    AppendOutput("产物: " + exePath);
}

// ── 调试器 ──────────────────────────────
// 和 chpp 的调试模式通过管道双向通信：
//   chpp run --debug script.chpp
//   → 它往 stdout 打 "(debug line N) > " 提示符
//   ← 我们从 stdin 写命令（c/n/s/l/bt/b/p/q）
// 用 GIOChannel 异步读，避免卡住界面。

GIOChannel* g_dbgOut = nullptr;
int         g_dbgInFd = -1;
GPid        g_dbgPid = nullptr;
GtkWidget*  g_dbgBar = nullptr;    // 调试工具条
bool        g_dbgActive = false;
std::string g_dbgBuf;              // 累积输出，识别完整行

// 结束调试子进程（跨平台：Windows 上 GPid 是 HANDLE，Linux 上是 pid_t）
static void KillDbgChild() {
    if (!g_dbgPid) return;
#ifdef _WIN32
    TerminateProcess(g_dbgPid, 0);
#else
    kill((pid_t)(intptr_t)g_dbgPid, SIGTERM);
#endif
    g_spawn_close_pid(g_dbgPid);
    g_dbgPid = nullptr;
}

void DbgAppend(const std::string& text) {
    if (text.empty()) return;
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(g_output_buffer, &end);
    gtk_text_buffer_insert(g_output_buffer, &end, text.c_str(), -1);
    // 自动滚到底
    GtkTextMark* mark = gtk_text_buffer_create_mark(g_output_buffer, nullptr, &end, FALSE);
    gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(g_output), mark);
    gtk_text_buffer_delete_mark(g_output_buffer, mark);
}

void DbgSend(const std::string& cmd) {
    if (!g_dbgActive || g_dbgInFd < 0) return;
    std::string full = cmd + "\n";
    ssize_t n = write(g_dbgInFd, full.data(), full.size());
    (void)n;
}

void DbgStop() {
    if (g_dbgInFd >= 0) {
        close(g_dbgInFd);
        g_dbgInFd = -1;
    }
    if (g_dbgOut) {
        g_io_channel_shutdown(g_dbgOut, TRUE, nullptr);
        g_io_channel_unref(g_dbgOut);
        g_dbgOut = nullptr;
    }
    KillDbgChild();
    g_dbgActive = false;
    g_dbgBuf.clear();
    if (g_dbgBar) gtk_widget_set_sensitive(g_dbgBar, FALSE);
}

// 读到数据：按行切分后追加到输出面板
gboolean OnDbgReadable(GIOChannel* src, GIOCondition cond, gpointer) {
    if (cond & (G_IO_HUP | G_IO_ERR)) {
        if (!g_dbgBuf.empty()) { DbgAppend(g_dbgBuf); g_dbgBuf.clear(); }
        DbgStop();
        DbgAppend("\n[调试会话结束]\n");
        return FALSE;
    }
    gchar buf[4096];
    gsize n = 0;
    GIOStatus st = g_io_channel_read_chars(src, buf, sizeof(buf) - 1, &n, nullptr);
    if (n > 0) {
        buf[n] = 0;
        DbgAppend(std::string(buf, n));
    }
    return (st == G_IO_STATUS_EOF) ? FALSE : TRUE;
}

void DoDebug() {
    if (g_filePath.empty()) {
        GtkWidget* d = gtk_message_dialog_new(GTK_WINDOW(g_window),
            GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK,
            "请先保存文件再调试。");
        gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        return;
    }
    if (g_dirty) SaveTextFile(g_filePath, GetText());
    DbgStop();

    AppendOutput("");
    AppendOutput("> 调试 " + g_filePath + "（下方按钮或 F6 继续 / F7 单步 / F8 进入）");

    // 收集当前文档里的断点行：约定写成 // breakpoint 注释或直接在编辑器里标？
    // 简化方案：调试时默认从第一行单步，也不预设断点——断点可以通过工具栏的
    // 「断点」按钮在当前行切换，保存在内存里。

    std::string chpp = EnsureChpp(false);
    gchar* argv[] = {
        (gchar*)chpp.c_str(),
        (gchar*)"run",
        (gchar*)"--debug",
        (gchar*)g_filePath.c_str(),
        nullptr
    };

    gint outFd = 0, inFd = 0;
    GError* err = nullptr;
    gboolean ok = g_spawn_async_with_pipes(
        nullptr, argv, nullptr,
        (GSpawnFlags)(G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD),
        nullptr, nullptr, &g_dbgPid,
        &inFd, &outFd, nullptr, &err);

    if (!ok) {
        AppendOutput(std::string("[错误] 启动调试失败: ") + (err ? err->message : "未知"));
        if (err) g_error_free(err);
        return;
    }

    g_dbgOut = g_io_channel_unix_new(outFd);
    g_io_channel_set_encoding(g_dbgOut, nullptr, nullptr);  // 二进制模式，自己处理字节
    g_io_channel_set_flags(g_dbgOut, G_IO_FLAG_NONBLOCK, nullptr);
    g_io_add_watch(g_dbgOut, (GIOCondition)(G_IO_IN | G_IO_HUP | G_IO_ERR),
                   OnDbgReadable, nullptr);

    // 保存 stdin fd 供 DbgSend 用
    // 用 g_dbgInFd 保存，避免和 g_dbgOut 混淆
    g_dbgInFd = inFd;

    g_dbgActive = true;
    if (g_dbgBar) gtk_widget_set_sensitive(g_dbgBar, TRUE);
}

void DbgContinue() { DbgSend("c"); }
void DbgNext()     { DbgSend("n"); }
void DbgStep()     { DbgSend("s"); }
void DbgOut()      { DbgSend("o"); }
void DbgStack()    { DbgSend("bt"); }
void DbgLocals()   { DbgSend("l"); }
void DbgQuit()     { DbgSend("q"); DbgStop(); }

// ── 回调 ────────────────────────────────
void OnChanged(GtkTextBuffer* b, gpointer) {
    if (g_updating) return;
    if (b != g_textbuffer) return;   // 非当前文档的变更忽略
    g_dirty = true;
    SyncToDoc();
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
            // 已经打开过就直接切过去
            std::string path(p);
            for (int i = 0; i < (int)g_docs.size(); ++i) {
                if (g_docs[i]->path == path) { g_free(p); SwitchToDoc(i); return; }
            }
            NewDoc(path, ReadTextFile(path));
            g_free(p);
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
                SyncToDoc();
                UpdateTitle(); UpdateFileList(); UpdateTabs();
            }
            g_free(p);
        }
    }
    gtk_widget_destroy(d);
}

void OnSave(GtkMenuItem*, gpointer) {
    if (g_filePath.empty()) { OnSaveAs(nullptr, nullptr); return; }
    if (SaveTextFile(g_filePath, GetText())) {
        g_dirty = false;
        SyncToDoc();
        UpdateTitle();
        UpdateTabs();
    }
}

void OnNew(GtkMenuItem*, gpointer) {
    NewDoc("", "");
}

void OnRun(GtkMenuItem*, gpointer) { DoRun(); }
void OnBuild(GtkMenuItem*, gpointer) { DoBuild(); }
void OnClear(GtkMenuItem*, gpointer) {
    gtk_text_buffer_set_text(g_output_buffer, "", -1);
    g_errorLines.clear();
}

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

// 语言（enum 已在前面定义）
static int g_lang = LANG_ZH;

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
    f << "fontFamily=" << g_settings.fontFamily << "\n";
    f << "customFontPath=" << g_settings.customFontPath << "\n";
    f << "showLineNumbers=" << (g_settings.showLineNumbers ? 1 : 0) << "\n";
    f << "showStatusBar=" << (g_settings.showStatusBar ? 1 : 0) << "\n";
    f << "wrapLines=" << (g_settings.wrapLines ? 1 : 0) << "\n";
    f << "autoSave=" << (g_settings.autoSave ? 1 : 0) << "\n";
    f << "tabWidth=" << g_settings.tabWidth << "\n";
    f << "theme=" << g_settings.theme << "\n";
    f << "firstRun=" << (g_settings.firstRun ? 1 : 0) << "\n";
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
        else if (k == "fontFamily") g_settings.fontFamily = v;
        else if (k == "customFontPath") g_settings.customFontPath = v;
        else if (k == "showLineNumbers") g_settings.showLineNumbers = (v == "1");
        else if (k == "showStatusBar") g_settings.showStatusBar = (v == "1");
        else if (k == "wrapLines") g_settings.wrapLines = (v == "1");
        else if (k == "autoSave") g_settings.autoSave = (v == "1");
        else if (k == "tabWidth") g_settings.tabWidth = atoi(v.c_str());
        else if (k == "theme") g_settings.theme = atoi(v.c_str());
        else if (k == "firstRun") g_settings.firstRun = (v == "1");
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

    GtkWidget* frameFont = gtk_frame_new(g_settings.lang == LANG_ZH ? "字体" : "Font");
    GtkWidget* box1 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box1, 12);
    gtk_widget_set_margin_end(box1, 12);
    gtk_widget_set_margin_top(box1, 8);
    gtk_widget_set_margin_bottom(box1, 8);
    gtk_container_add(GTK_CONTAINER(frameFont), box1);

    // 字体族选择：可输入字体名，也可浏览自定义字体文件
    GtkWidget* rowFont = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* lblFont = gtk_label_new(g_settings.lang == LANG_ZH ? "字体族" : "Font family");
    GtkWidget* entryFont = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(entryFont), g_settings.fontFamily.c_str());
    gtk_widget_set_size_request(entryFont, 180, -1);
    GtkWidget* btnBrowseFont = gtk_button_new_with_label(
        g_settings.lang == LANG_ZH ? "浏览..." : "Browse...");
    gtk_box_pack_start(GTK_BOX(rowFont), lblFont, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(rowFont), entryFont, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(rowFont), btnBrowseFont, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box1), rowFont, FALSE, FALSE, 0);

    // 浏览自定义字体文件
    g_signal_connect(btnBrowseFont, "clicked", G_CALLBACK(+[](GtkWidget* w, gpointer data) {
        GtkWidget* entry = (GtkWidget*)data;
        GtkWidget* parent = gtk_widget_get_toplevel(w);
        GtkWidget* dlg = gtk_file_chooser_dialog_new(
            g_settings.lang == LANG_ZH ? "选择字体文件" : "Select font file",
            GTK_WINDOW(parent),
            GTK_FILE_CHOOSER_ACTION_OPEN,
            g_settings.lang == LANG_ZH ? "_取消" : "_Cancel", GTK_RESPONSE_CANCEL,
            g_settings.lang == LANG_ZH ? "_打开" : "_Open", GTK_RESPONSE_ACCEPT,
            NULL);
        GtkFileFilter* filt = gtk_file_filter_new();
        gtk_file_filter_set_name(filt, "Font files (*.ttf, *.otf)");
        gtk_file_filter_add_pattern(filt, "*.ttf");
        gtk_file_filter_add_pattern(filt, "*.otf");
        gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), filt);

        if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
            char* path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
            if (path) {
                g_settings.customFontPath = path;
                // 从文件名推断字体族名（去掉路径和扩展名）
                std::string name(path);
                size_t slash = name.find_last_of('/');
                if (slash != std::string::npos) name = name.substr(slash + 1);
                size_t dot = name.find_last_of('.');
                if (dot != std::string::npos) name = name.substr(0, dot);
                gtk_entry_set_text(GTK_ENTRY(entry), name.c_str());
                // 加载字体到当前进程
                LoadCustomFont(path);
                g_free(path);
            }
        }
        gtk_widget_destroy(dlg);
    }), entryFont);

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

    gtk_box_pack_start(GTK_BOX(pageEditor), frameFont, FALSE, FALSE, 0);

    GtkWidget* frameEdit = gtk_frame_new(g_settings.lang == LANG_ZH ? "编辑" : "Editing");
    GtkWidget* box2 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box2, 12);
    gtk_widget_set_margin_end(box2, 12);
    gtk_widget_set_margin_top(box2, 8);
    gtk_widget_set_margin_bottom(box2, 8);
    gtk_container_add(GTK_CONTAINER(frameEdit), box2);

    GtkWidget* chkWrap = gtk_check_button_new_with_label(
        g_settings.lang == LANG_ZH ? "自动换行" : "Word wrap");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chkWrap), g_settings.wrapLines);
    gtk_box_pack_start(GTK_BOX(box2), chkWrap, FALSE, FALSE, 0);

    GtkWidget* chkAuto = gtk_check_button_new_with_label(
        g_settings.lang == LANG_ZH ? "运行前自动保存" : "Auto-save before run");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chkAuto), g_settings.autoSave);
    gtk_box_pack_start(GTK_BOX(box2), chkAuto, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(pageEditor), frameEdit, FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), pageEditor,
        gtk_label_new(g_settings.lang == LANG_ZH ? "编辑器" : "Editor"));

    // ── 页 2：外观 ──
    GtkWidget* pageView = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(pageView, 16);
    gtk_widget_set_margin_end(pageView, 16);
    gtk_widget_set_margin_top(pageView, 12);
    gtk_widget_set_margin_bottom(pageView, 12);

    GtkWidget* frameView = gtk_frame_new(g_settings.lang == LANG_ZH ? "显示" : "Display");
    GtkWidget* box3 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box3, 12);
    gtk_widget_set_margin_end(box3, 12);
    gtk_widget_set_margin_top(box3, 8);
    gtk_widget_set_margin_bottom(box3, 8);
    gtk_container_add(GTK_CONTAINER(frameView), box3);

    GtkWidget* chkLines = gtk_check_button_new_with_label(
        g_settings.lang == LANG_ZH ? "显示行号" : "Show line numbers");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chkLines), g_settings.showLineNumbers);
    gtk_box_pack_start(GTK_BOX(box3), chkLines, FALSE, FALSE, 0);

    GtkWidget* chkStatus = gtk_check_button_new_with_label(
        g_settings.lang == LANG_ZH ? "显示状态栏" : "Show status bar");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chkStatus), g_settings.showStatusBar);
    gtk_box_pack_start(GTK_BOX(box3), chkStatus, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(pageView), frameView, FALSE, FALSE, 0);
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
            {
                const char* ff = gtk_entry_get_text(GTK_ENTRY(entryFont));
                if (ff && ff[0]) g_settings.fontFamily = ff;
            }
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

#define STUDIO_VERSION "1.6.0"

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

// 编辑器按键：自动缩进 / 括号配对 / 补全
gboolean OnEditorKey(GtkWidget*, GdkEventKey* ev, gpointer) {
    // Esc 关闭补全
    if (ev->keyval == GDK_KEY_Escape) { HideCompletion(); return FALSE; }

    // Ctrl+Space 补全
    if ((ev->state & GDK_CONTROL_MASK) && ev->keyval == GDK_KEY_space) {
        TriggerCompletion();
        return TRUE;
    }

    // 有补全弹窗时，Tab/Enter 接受第一个候选
    if (g_completionPopup && (ev->keyval == GDK_KEY_Tab || ev->keyval == GDK_KEY_Return)) {
        HideCompletion();
    }

    // 自动缩进（Enter）
    if (HandleAutoIndent(ev)) return TRUE;

    // 自动配对（括号/引号）
    if (ev->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK)) return FALSE;
    if (HandleAutoPair(ev)) return TRUE;

    return FALSE;
}

// 光标移动时更新括号匹配
gboolean OnEditorButtonOrMove(GtkWidget*, GdkEventKey* ev, gpointer) {
    UpdateBracketMatch();
    return FALSE;
}

gboolean OnKey(GtkWidget*, GdkEventKey* ev, gpointer) {
    if (ev->keyval == GDK_KEY_F5) { DoRun(); return TRUE; }
    if (ev->keyval == GDK_KEY_F6) { DoDebug(); return TRUE; }
    if (ev->keyval == GDK_KEY_F7) { if (g_dbgActive) DbgNext(); return TRUE; }
    if (ev->keyval == GDK_KEY_F8) { if (g_dbgActive) DbgStep(); return TRUE; }
    if (ev->state & GDK_CONTROL_MASK) {
        switch (ev->keyval) {
        case GDK_KEY_s: OnSave(nullptr, nullptr); return TRUE;
        case GDK_KEY_b: DoBuild(); return TRUE;
        case GDK_KEY_o: OnOpen(nullptr, nullptr); return TRUE;
        case GDK_KEY_n: OnNew(nullptr, nullptr); return TRUE;
        case GDK_KEY_comma: OnPreferences(nullptr, nullptr); return TRUE;
        case GDK_KEY_f: ShowFindDialog(); return TRUE;
        }
    }
    return FALSE;
}

// ── 主函数 ──────────────────────────────
// ── 首启向导 ─────────────────────────────
// 第一次运行时问一次外观和语言，选完写盘，之后不再弹。
static void ShowFirstRunWizard() {
    GtkWidget* dlg = gtk_dialog_new_with_buttons(
        "欢迎使用 Chronospp Studio",
        GTK_WINDOW(g_window),
        (GtkDialogFlags)(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        "开始使用", GTK_RESPONSE_ACCEPT,
        "用默认",   GTK_RESPONSE_REJECT,
        nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 420, -1);

    GtkWidget* area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_container_set_border_width(GTK_CONTAINER(box), 18);
    gtk_container_add(GTK_CONTAINER(area), box);

    GtkWidget* title = gtk_label_new(nullptr);
    gtk_label_set_markup(GTK_LABEL(title),
        "<span size='large' weight='bold'>第一次使用，先设一下外观和语言吧。</span>");
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_box_pack_start(GTK_BOX(box), title, FALSE, FALSE, 0);

    GtkWidget* hint = gtk_label_new(nullptr);
    gtk_label_set_markup(GTK_LABEL(hint),
        "<span size='small' foreground='#888888'>如果同目录没有 chpp，运行时会自动下载。</span>");
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0f);
    gtk_box_pack_start(GTK_BOX(box), hint, FALSE, FALSE, 0);

    // 主题
    GtkWidget* themeLabel = gtk_label_new("外观");
    gtk_label_set_xalign(GTK_LABEL(themeLabel), 0.0f);
    gtk_box_pack_start(GTK_BOX(box), themeLabel, FALSE, FALSE, 4);

    GtkWidget* rbDark = gtk_radio_button_new_with_label(nullptr, "Dark+（VS Code 同款）");
    GtkWidget* rbLight = gtk_radio_button_new_with_label_from_widget(
        GTK_RADIO_BUTTON(rbDark), "浅色");
    gtk_box_pack_start(GTK_BOX(box), rbDark, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), rbLight, FALSE, FALSE, 0);
    if (g_settings.theme == 0) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(rbDark), TRUE);
    else                        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(rbLight), TRUE);

    // 语言
    GtkWidget* langLabel = gtk_label_new("语言 / Language");
    gtk_label_set_xalign(GTK_LABEL(langLabel), 0.0f);
    gtk_box_pack_start(GTK_BOX(box), langLabel, FALSE, FALSE, 4);

    GtkWidget* rbZh = gtk_radio_button_new_with_label(nullptr, "中文");
    GtkWidget* rbEn = gtk_radio_button_new_with_label_from_widget(
        GTK_RADIO_BUTTON(rbZh), "English");
    gtk_box_pack_start(GTK_BOX(box), rbZh, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), rbEn, FALSE, FALSE, 0);
    if (g_settings.lang == LANG_ZH) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(rbZh), TRUE);
    else                             gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(rbEn), TRUE);

    gtk_widget_show_all(dlg);
    int resp = gtk_dialog_run(GTK_DIALOG(dlg));

    if (resp == GTK_RESPONSE_ACCEPT) {
        g_settings.theme = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(rbDark)) ? 0 : 1;
        g_settings.lang  = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(rbZh)) ? LANG_ZH : LANG_EN;
        g_lang = g_settings.lang;
    }
    // 不管点了哪个，都算走过了，不再弹
    g_settings.firstRun = false;
    SaveSettings();
    gtk_widget_destroy(dlg);
}

int main(int argc, char** argv) {
    gtk_init(&argc, &argv);

    GtkCssProvider* css = gtk_css_provider_new();
    // 字体族：用户可自定义（如 "JetBrains Mono", "Consolas", "Sarasa Mono SC"）
    std::string fontLine = "  font-family: '" + g_settings.fontFamily + "', monospace; font-size: 13px; }";
    std::string cssStr =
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
        "#fileRow { color: " HEX_FG "; font-size: 13px; padding: 3px 8px; }"
        "#fileRowDir { color: " HEX_FG_DIM "; font-size: 13px; padding: 3px 8px; font-weight: bold; }"
        "#tabInactive { background-color: " HEX_TAB "; padding: 0 16px; }"
        "#tabLabelDim { color: " HEX_FG_DIM "; font-size: 13px; padding: 8px 0; }"
        "#tabClose { color: " HEX_FG_DIM "; font-size: 11px; padding: 0 0 0 6px; }"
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
        + fontLine +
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
        "menubar menuitem:hover { background-color: #505050; }"
        "#completionList { background-color: " HEX_SIDEBAR "; border: 1px solid " HEX_BORDER "; }"
        "#completionList row { padding: 3px 6px; }"
        "#completionList label { color: " HEX_FG "; font-size: 13px; }"
        "#completionList row:selected { background-color: " HEX_SEL "; }";
    gtk_css_provider_load_from_data(css, cssStr.c_str(), -1, NULL);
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

    GtkWidget* hint = gtk_label_new("F5 运行   F6 调试   Ctrl+B 编译   Ctrl+S 保存");
    gtk_widget_set_name(hint, "hint");
    gtk_box_pack_end(GTK_BOX(toolbar), hint, FALSE, FALSE, 0);

    // ── 调试工具条（平时置灰，调试时可用）──
    g_dbgBar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_set_name(g_dbgBar, "dbgbar");
    {
        struct { const char* label; void (*fn)(); } btns[] = {
            {"继续", DbgContinue}, {"单步", DbgNext}, {"进入", DbgStep},
            {"跳出", DbgOut}, {"调用栈", DbgStack}, {"变量", DbgLocals}, {"停止", DbgQuit},
        };
        for (auto& b : btns) {
            GtkWidget* btn = gtk_button_new_with_label(b.label);
            gtk_button_set_relief(GTK_BUTTON(btn), GTK_RELIEF_NONE);
            void (*fn)() = b.fn;
            g_signal_connect_swapped(btn, "clicked", G_CALLBACK(+[](void (*f)()) { f(); }), (gpointer)fn);
            gtk_box_pack_start(GTK_BOX(g_dbgBar), btn, FALSE, FALSE, 0);
        }
        gtk_widget_set_sensitive(g_dbgBar, FALSE);
        gtk_box_pack_start(GTK_BOX(vbox), g_dbgBar, FALSE, FALSE, 0);
    }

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
    // buffer 由文档模型提供（见下方 NewDoc）
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(g_textview), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(g_textview), GTK_WRAP_NONE);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(g_textview), 6);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(g_textview), 8);

    // 编辑增强：自动缩进 / 括号配对 / 补全 / 括号匹配
    g_signal_connect(g_textview, "key-press-event", G_CALLBACK(OnEditorKey), NULL);
    g_signal_connect(g_textview, "key-release-event", G_CALLBACK(OnEditorButtonOrMove), NULL);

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
    // 点「问题」打开错误列表
    gtk_widget_add_events(probTab, GDK_BUTTON_PRESS_MASK);
    g_signal_connect(probTab, "button-press-event", G_CALLBACK(+[](GtkWidget*, GdkEventButton* ev, gpointer) -> gboolean {
        if (ev->button == 1) { ShowProblemsPanel(); return TRUE; }
        return FALSE;
    }), NULL);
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

    // 点击输出区的错误行 → 跳到源码对应行
    // 不可编辑的 textview 会吞掉鼠标事件，改在 scrolled window 上监听
    gtk_widget_add_events(outScroll, GDK_BUTTON_PRESS_MASK);
    g_signal_connect(outScroll, "button-press-event", G_CALLBACK(OnOutputClick), NULL);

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
    GtkWidget* miDebug = gtk_menu_item_new_with_label("调试              F6");
    GtkWidget* miBuild = gtk_menu_item_new_with_label("编译成可执行文件  Ctrl+B");
    GtkWidget* miQuit = gtk_menu_item_new_with_label("退出");
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), miNew);
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), miOpen);
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), miSave);
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), miSaveAs);
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), miRun);
    gtk_menu_shell_append(GTK_MENU_SHELL(fileMenu), miDebug);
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
    g_signal_connect(miDebug, "activate", G_CALLBACK(+[](GtkMenuItem*, gpointer){ DoDebug(); }), NULL);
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
    GtkWidget* miFind = gtk_menu_item_new_with_label("查找 / 替换…     Ctrl+F");
    GtkWidget* miSelAll = gtk_menu_item_new_with_label("全选              Ctrl+A");
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), miUndo);
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), miRedo);
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), miCut);
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), miCopy);
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), miPaste);
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), miFind);
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(editMenu), miSelAll);
    g_signal_connect_swapped(miUndo, "activate", G_CALLBACK(on_undo), NULL);
    g_signal_connect_swapped(miRedo, "activate", G_CALLBACK(on_redo), NULL);
    g_signal_connect_swapped(miCut, "activate", G_CALLBACK(on_cut), NULL);
    g_signal_connect_swapped(miCopy, "activate", G_CALLBACK(on_copy), NULL);
    g_signal_connect_swapped(miPaste, "activate", G_CALLBACK(on_paste), NULL);
    g_signal_connect_swapped(miSelAll, "activate", G_CALLBACK(on_select_all), NULL);
    g_signal_connect(miFind, "activate", G_CALLBACK(OnFind), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menubar), editItem);

    // 查看
    GtkWidget* viewItem = gtk_menu_item_new_with_mnemonic("查看(_V)");
    GtkWidget* viewMenu = gtk_menu_new();
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(viewItem), viewMenu);
    GtkWidget* miToggleSide = gtk_check_menu_item_new_with_label("显示侧栏");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(miToggleSide), TRUE);
    GtkWidget* miToggleOut = gtk_check_menu_item_new_with_label("显示输出面板");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(miToggleOut), TRUE);
    GtkWidget* miProblems = gtk_menu_item_new_with_label("问题列表…");
    GtkWidget* miClear = gtk_menu_item_new_with_label("清空输出          Ctrl+K");
    GtkWidget* miZoomIn = gtk_menu_item_new_with_label("放大              Ctrl++");
    GtkWidget* miZoomOut = gtk_menu_item_new_with_label("缩小              Ctrl+-");
    GtkWidget* miZoomReset = gtk_menu_item_new_with_label("重置缩放          Ctrl+0");
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), miToggleSide);
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), miToggleOut);
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), miProblems);
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), miClear);
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), miZoomIn);
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), miZoomOut);
    gtk_menu_shell_append(GTK_MENU_SHELL(viewMenu), miZoomReset);
    g_signal_connect(miToggleSide, "toggled", G_CALLBACK(OnToggleSidebar), NULL);
    g_signal_connect(miToggleOut, "toggled", G_CALLBACK(OnToggleOutput), NULL);
    g_signal_connect(miClear, "activate", G_CALLBACK(OnClear), NULL);
    g_signal_connect(miProblems, "activate", G_CALLBACK(+[](GtkMenuItem*, gpointer){ ShowProblemsPanel(); }), NULL);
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

    // 加载设置
    LoadSettings();

    AppendOutput("Chronospp Studio 已启动");
    AppendOutput("提示：把 chpp 放在同一目录，或加进 PATH");

    // 初始文档
    if (argc > 1) {
        NewDoc(argv[1], ReadTextFile(argv[1]));
    } else {
        NewDoc("",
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
    }

    // 当前 buffer 的信号（切换文档时重绑）
    g_signal_connect(g_textbuffer, "changed", G_CALLBACK(OnChanged), NULL);
    g_signal_connect(g_textbuffer, "mark-set", G_CALLBACK(OnMarkSet), NULL);

    UpdateTitle();
    UpdateFileList();

    gtk_widget_show_all(g_window);
    ApplySettings();

    // 首启向导：只在第一次运行时弹，走完写 firstRun=0 不再打扰
    if (g_settings.firstRun) {
        ShowFirstRunWizard();
    }

    gtk_widget_grab_focus(g_textview);
    gtk_main();
    return 0;
}
