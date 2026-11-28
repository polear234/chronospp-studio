# Chronospp Studio

Chronospp 语言的 Windows 桌面编辑器。纯 Win32 API 写的，**没有任何外部依赖**，单个 exe 直接跑。

![界面风格](https://img.shields.io/badge/风格-VS%20Code%20Dark%2B-007acc)
![依赖](https://img.shields.io/badge/依赖-零-green)
![大小](https://img.shields.io/badge/体积-约%20150%20KB-blue)

## 特点

- **VS Code Dark+ 配色**：关键字蓝、字符串橙、数字绿、注释灰绿
- **语法高亮**：实时着色，支持 `.chpp` / `.chr` / `.px`
- **行号 + 当前行高亮**
- **一键运行**：按 F5，输出显示在底部面板
- **一键编译**：按 Ctrl+B，生成独立 exe
- **零依赖**：不用 Qt、不用 .NET、不用 WebView，纯 Win32 + GDI
- **单文件**：编译出来就是一个 exe，约 150 KB

## 快速开始

1. 从 [Releases](https://github.com/polear234/chronospp-studio/releases) 下载 `ChronosppStudio.exe`
2. 把它和 `chpp.exe` 放在**同一个目录**
3. 双击运行，写代码，按 F5

> `chpp.exe` 从 [Chronospp 主仓库](https://github.com/polear234/chronospp/releases) 下载。

## 快捷键

| 按键 | 功能 |
|------|------|
| `F5` | 运行 |
| `Ctrl+B` | 编译成 exe |
| `Ctrl+S` | 保存 |
| `Ctrl+O` | 打开 |
| `Ctrl+N` | 新建 |

## 菜单

**文件**

- 新建 / 打开 / 保存 / 另存为
- 运行（F5）
- 编译（Ctrl+B）
- 清空输出

## 界面说明

```
┌─────────────────────────────────────────────┐
│ ● Chronospp Studio          F5 运行  Ctrl+B 编译 │  ← 工具栏
├─────────────────────────────────────────────┤
│  1 │ fn main() {                            │
│  2 │     print("Hello, Chronospp!")         │  ← 代码区
│  3 │ }                                      │
│  4 │ main()                                 │
├─────────────────────────────────────────────┤
│ > 运行 C:\code\main.chpp                    │  ← 输出面板
│ Hello, Chronospp!                           │
├─────────────────────────────────────────────┤
│ C:\code\main.chpp                           │  ← 状态栏
└─────────────────────────────────────────────┘
```

## 自己编译

### Windows（MinGW-w64）

```bash
g++ -O2 -municode -mwindows -static -static-libgcc -static-libstdc++ \
    src/studio_win32.cpp -o ChronosppStudio.exe \
    -lcomctl32 -lshlwapi -lcomdlg32 -lgdi32 -luser32 -lshell32
```

装 MinGW：

- 下载 [MSYS2](https://www.msys2.org/)，然后 `pacman -S mingw-w64-x86_64-gcc`
- 或 `choco install mingw`

### 交叉编译（Linux / macOS）

```bash
sudo apt install mingw-w64        # Ubuntu
brew install mingw-w64            # macOS

./build.sh
```

## 已知限制

- **只有 Windows**：用的是 Win32 API，Linux/macOS 需要另写（或等 Wails 版本）
- **中文显示**：需要系统装了 Consolas 或等宽字体；中文注释能显示，但等宽效果不如纯英文
- **没有多标签**：一次编辑一个文件
- **没有自动补全**：就是个轻量编辑器

## 为什么不叫 IDE

因为真的不是。它没有调试器、没有项目管理、没有插件系统。就是个**能跑代码的编辑器**，够用就好。

## 许可

MIT
