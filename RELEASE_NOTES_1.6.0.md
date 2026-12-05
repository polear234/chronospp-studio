# Chronospp Studio 1.6.0

新增字体选择功能，两个平台都支持自定义字体导入。

## 字体族选择

首选项新增「字体族」设置：

- **输入框**：直接填字体名（Consolas、JetBrains Mono、Sarasa Mono SC 等）
- **浏览...**：选择 `.ttf` / `.otf` 自定义字体文件

### 自定义字体导入

| 平台 | 加载方式 | 说明 |
|------|---------|------|
| Windows | `AddFontResourceEx(FR_PRIVATE)` | 加载到当前进程，不污染系统字体列表 |
| Linux | `FcConfigAppFontAddFile` | 进程退出自动释放 |

字体不可用时自动回退：Cascadia Mono → Courier New。

### 设置持久化

字体族和自定义字体路径保存在配置文件中，重启后自动恢复。

## 其他

- 所有横向坐标按活动栏偏移，布局与 Linux 版一致
- CI 的 Linux 构建命令加了 `-lfontconfig` 链接

## 安装

下载对应平台的产物，覆盖安装即可。

**注意**：`chpp` 要和 `ChronosppStudio` 放在同一目录，编辑器才能调用它运行代码。
