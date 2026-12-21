# Chronospp Studio

Chronospp 语言的轻量编辑器。**Windows 版纯 Win32，Linux 版纯 GTK3**，没有 Qt、没有 .NET、没有 Electron。

![版本](https://img.shields.io/badge/版本-1.3.0-007acc)
![平台](https://img.shields.io/badge/平台-Windows%20%7C%20Linux-blue)
![许可](https://img.shields.io/badge/许可-MIT-green)

```
┌──────────────────────────────────────────────────┐
│ ◀ Chronospp Studio       F5 运行  F6 调试  Ctrl+B 编译 │
├──────────┬───────────────────────────────────────┤
│ 资源管理器│ untitled                              │
│          │  1 │ // 计算斐波那契数列              │
│ untitled │  2 │ int fib(int n) {                  │
│  .chpp   │  3 │     if n <= 1 { return n }        │
│          │  4 │     return fib(n-1) + fib(n-2)    │
│          │  5 │ }                                 │
│          ├───────────────────────────────────────┤
│          │ 输出                                   │
│          │ fib(0) = 0                            │
│          │ fib(1) = 1                            │
├──────────┴───────────────────────────────────────┤
│ untitled.chpp                          Chronospp │
└──────────────────────────────────────────────────┘
```

## 特点

- **VS Code Dark+ 配色** — 关键字蓝、字符串橙、数字绿、注释灰绿
- **实时语法高亮** — `.chpp` / `.chr` / `.px` 都认
- **行号 + 当前行高亮**
- **F5 运行** — 输出显示在底部面板，不弹黑框
- **Ctrl+B 编译** — 生成独立可执行文件
- **多标签编辑** — 同时打开多个文件，标签上有未保存标记
- **文件树** — 侧栏自动扫描当前目录，点击即打开
- **查找替换** — Ctrl+F，支持全部替换
- **错误定位** — 输出里的 `line N` 可点击跳转，另有「问题列表」面板
- **括号匹配** — 光标在括号旁时高亮配对的那个
- **自动缩进 / 自动配对** — 回车保持缩进，输入括号自动补闭合
- **自动补全** — Ctrl+Space，从当前文档收集标识符
- **内置设置** — 字号、Tab 宽度、自动换行、自动保存、行号、状态栏、中英文切换
- **检查更新** — 直接查 GitHub Releases
- **零运行时依赖** — Windows 静态链接，单个 exe 直接跑；Linux 只依赖系统自带的 GTK3

## 安装

### Windows

| 方式 | 文件 | 说明 |
|------|------|------|
| **安装包** | `ChronosppStudio-1.3.0-windows-amd64.msi` | 双击走向导，建桌面和开始菜单快捷方式，可勾选加入 PATH |
| **便携版** | `ChronosppStudio.exe` | 单文件，放哪都能跑 |
| **压缩包** | `ChronosppStudio-windows.zip` | exe + 说明 + 示例 |

### Linux

```bash
sudo dpkg -i chronospp-studio_1.3.0_amd64.deb
```

装完在应用菜单里找「Chronospp Studio」，或直接运行 `chronospp-studio`。

也可以下载裸二进制 `ChronosppStudio-linux-amd64` 直接执行（需要系统装有 GTK3）。

### 还要装 chpp

Studio 本身不含解释器，运行和编译都靠 `chpp`：

1. 从 [Chronospp 主仓库](https://github.com/polear234/chronospp/releases) 下载 `chpp`
2. 放到 Studio 同目录，或者放进 PATH

> Linux 的 deb 包里已经把 `chpp` 写成推荐依赖，`apt install chronospp-studio` 时会一并装上。

## 快速开始

1. 装好 Studio 和 `chpp`
2. 打开 Studio，写一段代码
3. 按 **F5** 运行，或按 **F6** 调试

## 调试

按 **F6** 启动调试（需要 chpp 在 PATH 或同目录）。调试工具条出现在工具栏下方：

| 按钮 | 快捷键 | 作用 |
|------|--------|------|
| 继续 | F6 | 跑到下一个断点 |
| 单步 | F7 | 执行下一行（不进入函数） |
| 进入 | F8 | 进入函数内部 |
| 跳出 | — | 执行到当前函数返回 |
| 调用栈 | — | 显示当前调用链 |
| 变量 | — | 列出当前所有变量 |
| 停止 | — | 结束调试 |

调试输出和普通运行一样显示在底部面板，可以直接点击错误行跳转。

调试背后的机制是调用 `chpp run --debug`，通过管道双向通信：
Studio 发命令（c/n/s/o/bt/l/q），chpp 回输出。所以只要 chpp 支持调试，
Studio 就能调试，不需要额外配置。

```chronos
fn main() {
    let name = "Chronospp"
    prints << "Hello, " + name + "!"
}
main()
```

## 快捷键

| 按键 | 功能 |
|------|------|
| `F5` | 运行 |
| `F6` | 调试（启动调试器） |
| `F7` | 调试中：单步跳过 |
| `F8` | 调试中：单步进入 |
| `Ctrl+B` | 编译成可执行文件 |
| `Ctrl+N` | 新建 |
| `Ctrl+O` | 打开 |
| `Ctrl+S` | 保存 |
| `Ctrl+,` | 首选项 |
| `Ctrl+F` | 查找 / 替换 |
| `Ctrl+Space` | 自动补全 |

菜单里的其它功能（另存为、清空输出、缩放、撤销重做等）直接用鼠标点，没有绑快捷键。

> 保存、打开这些操作用的是系统标准对话框，撤销/重做/剪切/复制/粘贴走的是系统文本框自带的行为。

## 菜单

- **文件** — 新建、打开、保存、另存为、运行、编译、清空输出、检查更新、首选项、关于
- **编辑** — 撤销、重做、剪切、复制、粘贴、全选
- **查看** — 显示侧栏、显示输出面板、问题列表、清空输出、放大、缩小、重置缩放
- **设置** — 首选项、快捷键说明、关于

## 配置文件

| 平台 | 路径 |
|------|------|
| Windows | `%APPDATA%\ChronosppStudio\settings.ini` |
| Linux | `~/.config/chronospp-studio/settings.conf` |

纯文本键值对，可以直接改：

```ini
lang=0            # 0 中文，1 English
fontSize=14
showLineNumbers=1
showStatusBar=1
wrapLines=0
autoSave=0
tabWidth=4
```

## 自己编译

### Windows（用 chpp 构建 .sol）

项目使用 Chronos 自己的解决方案后缀 `Chronos.sol` 与工程后缀 `Chronos.chproj`（文件结构沿用 VCXPROJ XML），用 `chpp` 直接编译：

```bat
chpp build Chronos.sol
chpp build Chronos.sol -c Debug --platform x64
chpp sol Chronos.sol -o dist\ChronosppStudio.exe
```

- `chpp` 解析 `Chronos.sol` → `Chronos.chproj`，读取 ClCompile、Include 目录、宏、链接库、SubSystem 等设置并调用 g++/clang++ 编译（Windows 下自动补 `-municode`、`-mwindows`、静态运行时等；本机用 MSYS2 MinGW g++ 即可）
- 默认配置 `Release|x64`，输出：`dist\msvc\x64\Release\ChronosppStudio.exe`
- 可加 `--cxx <路径>` 或设 `CHPP_CXX` 指定编译器；`--dry-run` 只打印编译命令
- 当前限制：单工程 Application（不支持 `ProjectReference` 多工程依赖、非 Application 工程及 MSVC `cl.exe` 专有开关）

### Windows（MinGW-w64）

```bash
g++ -O2 -municode -mwindows -static -static-libgcc -static-libstdc++ \
    src/studio_win32.cpp -o ChronosppStudio.exe \
    -lcomctl32 -lshlwapi -lcomdlg32 -lgdi32 -luser32 -lshell32 \
    -lwinhttp -lurlmon
```

装 MinGW：

- [MSYS2](https://www.msys2.org/) → `pacman -S mingw-w64-x86_64-gcc`
- 或 `choco install mingw`

### Linux（GTK3）

```bash
sudo apt install libgtk-3-dev
g++ -O2 src/studio_gtk.cpp -o ChronosppStudio-linux \
    $(pkg-config --cflags --libs gtk+-3.0)
```

### 交叉编译

```bash
sudo apt install mingw-w64    # Ubuntu
brew install mingw-w64        # macOS

./build.sh
```

## 打包

仓库里带了两套安装包的构建脚本，CI 会自动跑：

```bash
# Linux deb（本地也能跑）
./packaging/deb/build-deb.sh dist/ChronosppStudio-linux-amd64 1.3.0 amd64 dist

# Windows msi（需要 WiX v3，在 Windows 上执行）
candle.exe -dsource=ChronosppStudio.exe -dversion=1.3.0 -darch=amd64 \
           -dlicense=LICENSE.rtf -dicon=studio.ico \
           -out obj\studio.wixobj packaging/msi/chronospp-studio.wxs
light.exe -ext WixUIExtension -out ChronosppStudio-1.3.0-windows-amd64.msi \
          obj\studio.wixobj
```

## 已知限制

- **没有调试器** — 没有断点、单步、变量监视
- **补全基于文本** — 从当前文档收集标识符，不是语义分析，没有函数签名提示
- **文件树只显示源码** — 只列 `.chpp`/`.chr`/`.px`，不显示其它类型文件
- **中文等宽** — 依赖系统字体，中文注释能显示但宽度对齐不如纯英文

## Android IDE

本仓库同时维护 Android 版 Chronospp IDE（`android/`，WebView + WASM + 手工 APK 打包，无需 Gradle）：

```bash
# 需要 ANDROID_HOME、JDK 17、Android SDK build-tools 34.0.0 与 platform android-34
cd android
# 先由 chronos 仓库编译运行资源并放入 app/src/main/assets/：
#   chronos.wasm（GOOS=js GOARCH=wasm）、chpp-linux-arm64（GOOS=linux GOARCH=arm64）
./build-apk.sh --template /tmp/template.apk
cp /tmp/template.apk app/src/main/assets/template.apk
./build-apk.sh dist/chronos-ide.apk
```

发布流水线：`chronospp` 仓库 release 工作流的 `package-android` 任务会检出本仓库的 `android/`，
用 chronos 源码编译 `chronos.wasm` 与 `chpp-linux-arm64`，再生成 APK 并随 Chronospp 发布。

## 为什么不叫 IDE

因为它没有调试器、没有项目管理、没有插件系统。就是个**能跑代码的编辑器**，开箱即用，够用就好。

## 许可

MIT
