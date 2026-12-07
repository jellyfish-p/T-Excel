# Windows 原生构建与验收

Windows 使用 Win32 控制台与 Unicode 文件 API，macOS/Linux 使用 ncursesw。原生程序不需要 ncurses DLL、terminfo 或 WSL。GitHub Actions CI 保持关闭；以下均为手动检查。

## 当前审查验证矩阵

| 环境 | 当前证据 | 本轮状态 |
| --- | --- | --- |
| macOS ARM64、Apple Clang，警告视为错误 | UI Debug 9/9、headless Release 7/7、ASan+UBSan 9/9 通过 | 本轮实际执行通过，含真实应用的 PTY 测试 |
| MinGW-w64 GCC 16.2 交叉编译 | Windows UI/headless Release 的程序和全部测试编译链接通过，分别注册 8/7 项测试 | 仅编译证据，未运行 Windows 程序 |
| Windows 11 x64、MinGW-w64 GCC 16.2.0（MSVCRT）、CMake 4.5.1 | Windows 上次提交记录了原有 7 项 CTest 通过 | 属于历史版本证据；本轮新增 `text` 后的 8 项仍待 Windows 实机复验 |
| Windows MSVC / clang-cl | 编译选项已按 MSVC 前端调整 | 尚未实测，不宣称构建或测试已通过 |
| `scripts/check-windows.ps1` | macOS PowerShell 7 语法解析及阶段日志、失败退出码传播检查通过，设计兼容 PowerShell 5.1 / 7 | 尚未在 Windows 实机运行 |

Linux/WSL 测试不能替代原生 Windows 结果，交叉编译也不能证明程序运行、终端或文件行为正确。

## 运行手动验证脚本

MinGW 工具链、CMake 和 CTest 已加入 PATH 后，在项目目录的 PowerShell 中运行：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\check-windows.ps1 -Generator "MinGW Makefiles"
```

MSVC 使用已安装相应 C++/C 构建工具的 Visual Studio 开发者 PowerShell：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\check-windows.ps1
```

也可指定已安装的生成器，例如 `-Generator "Visual Studio 17 2022"`。参数 `-Configuration Release` 可改用 Release；`-BuildRoot build-windows-msvc` 可隔离另一工具链，避免复用不兼容的 CMake 缓存。PowerShell 7 可将命令开头的 `powershell` 换为 `pwsh`。

脚本不安装依赖，不启用 CI，不提交代码。它在 `build-windows-check/ui` 和 `build-windows-check/headless` 分别配置、构建、执行 CTest，开启测试与警告视为错误，关闭 sanitizers。某配置失败会跳过其后续阶段，另一配置继续检查。所有阶段的命令、退出码、输出和包含 OS、架构、Git SHA、CMake、编译器信息的 UTF-8 报告保存在 `test-results/windows-check/`。可将该目录发回诊断；最终失败时脚本退出码为 1。

预期 Windows UI 为 8 项 CTest：`basics`、`formula`、`engine`、`io`、`text`、`cli_eval`、`cli_check`、`windows_terminal_ui`；headless 为 7 项。UNIX UI 为 9 项，另有 `terminal_ui` 和 `terminal_invalid_utf8` 两项 PTY 测试。Release 也保留测试断言。

## 直接构建与启动

```powershell
cmake -S . -B build-win -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Debug -DTEXCEL_WARNINGS_AS_ERRORS=ON
cmake --build build-win --config Debug --parallel
ctest --test-dir build-win -C Debug --output-on-failure
.\build-win\texcel.exe --demo
```

Visual Studio 多配置构建的程序通常位于 `.\build-win\Debug\texcel.exe`。仓库没有 `dist/start.cmd` 或 `start.ps1`；CMake 安装仅安装程序，不生成启动脚本。建议终端至少 120×32。`TEXCEL_BUILD_UI=OFF` 可单独构建 headless。

`cmake/CompilerOptions.cmake` 区分 MSVC/clang-cl 与 GNU 命令行风格。MSVC 前端使用 `/utf-8`，统一处理 C4996 安全 CRT 弃用提示；配置存在不代表该工具链已实测。`TEXCEL_SANITIZERS=ON` 仅面向 macOS/Linux GCC/Clang 的 ASan+UBSan 组合，并检查运行库能否编译链接；原生 Windows 请求 ON 会明确配置失败。

## 验收内容

`windows_terminal_ui` 通过 Windows ConPTY 启动真实应用，需要 Windows 10 1809 或更高版本。测试覆盖数字 7、公式 `=A1*2` 得到 14，输入“上海”、F2 编辑、Esc/Ctrl+C 取消，补充平面字符与退格，Unicode 文件名保存和覆盖，将 A1 改为 8 后得到 16，窗口缩小与恢复，以及正常退出。`io` 检查覆盖已有文件、Unicode 文件名、保存失败保留及临时文件清理；`text` 检查严格 UTF-8 编解码。

CLI `--eval 'SUM(1,2,3)*2'` 应输出 12；`--check examples/budget.csv` 应为 65 个非空单元格、27 个公式、0 个错误。默认 demo 将 B4 从 120 改为 200 后，B10=745、D10=65055、E10=36400、F10=28655、B15=22924。

本轮 fx 栏编辑交互需在 Windows 实机手动复验：选中单元格后，F2、Ctrl+E 或点击顶部 fx 行的标签／输入区域应开始编辑原始内容，输入与光标均显示在顶部；直接键入字符应替换内容。Enter 提交后保持选中格，Esc/Ctrl+C 取消。长文本应按字符显示列宽横向滚动，底部应显示编辑提示；保存路径、确认和跳转输入仍在底部。鼠标支持取决于终端，这些交互尚不构成 Windows 实测通过声明。

还应手动确认：中文输入与保存重开正确；编辑中 Esc/Ctrl+C 保留原值；保存到不存在父目录时提示失败且保持修改标记，随后退出仍询问是否丢弃。

## 平台实现与边界

- `src/platform/platform.c` 在 OS 边界转换 UTF-8/UTF-16，处理长路径、同目录短临时文件名、独占创建、覆盖替换和清理。
- `src/ui/terminal_win32.c` 处理原生控制台事件、颜色、窗口、光标及状态恢复。
- `src/ui/text.c` 使用跨平台纯 C 严格 UTF-8 编解码，字符宽度仍由 OS 分支处理。UNIX 启动选择 UTF-8 `LC_CTYPE`，不改变 `LC_NUMERIC`。已有非法 UTF-8 内容的 F2 编辑会被拒绝并保留原字节，防止静默截断；可直接输入替换。
- `src/main.c` 使用 Windows `wmain` 接收 Unicode 参数，刷新 stdout/stderr 后才恢复代码页，避免末尾输出使用错误编码。

自动化不证明真实字体、DPI、主题、输入法候选窗或复杂 emoji 字素簇的视觉正确性，也不承诺与 Mac 字体逐像素一致。请在 Windows Terminal 中人工观察这些项目，并分别记录原生 Windows 与 UNIX 结果。

源码仓库不维护逐文件静态哈希清单；发布源码包时再生成对应包的 SHA-256。
