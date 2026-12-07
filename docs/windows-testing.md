# Windows 原生构建与验收

当前源码按 `_WIN32` 和 CMake 的 `WIN32` 分支选择平台实现。Windows 使用系统控制台与 Unicode 文件 API，macOS/Linux 保留 ncursesw。原生程序不依赖 ncurses DLL、terminfo 或 WSL，也不使用诊断版的 `_nc_wcwidth` 私有导出。

## 原生构建

已实测环境：Windows 11 x64、MinGW-w64 GCC 16.2.0（MSVCRT）、CMake 4.5.1。ConPTY 集成测试要求 Windows 10 1809 或更高版本。macOS 和 MSVC 本轮未实测。

```powershell
chcp 65001 > $null
[Console]::InputEncoding = [System.Text.UTF8Encoding]::new($false)
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)
$OutputEncoding = [Console]::OutputEncoding
cmake -S . -B build-win -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DTEXCEL_WARNINGS_AS_ERRORS=ON
cmake --build build-win --parallel
ctest --test-dir build-win --output-on-failure
.\build-win\texcel.exe --demo
```

`TEXCEL_BUILD_UI=OFF` 可独立验证 headless 构建。UI 开启时为 7 项 CTest：`basics`、`formula`、`engine`、`io`、`cli_eval`、`cli_check`、`windows_terminal_ui`；关闭 UI 为 6 项。Release 仍保留测试断言。

## 验收内容

`windows_terminal_ui` 通过 Windows 自身的 ConPTY 启动应用，不依赖 Python 或渲染截图模拟。测试覆盖：

- 数字 7 与公式 `=A1*2` 显示 14。
- 输入“上海”、F2 编辑已有中文、Esc/Ctrl+C 取消后保持原值。
- 输入补充平面 Unicode 字符并退格，保存内容保持合法 UTF-8。
- 保存到真实 Unicode 文件名，重新修改并覆盖同一路径，检查磁盘实际内容。
- 将 A1 改成 8 后公式重算为 16。
- 47×11 显示最小尺寸提示，恢复 120×32 后重新显示中文网格。
- 已保存退出，实际子进程 exit 0。

`io` 还覆盖已存在文件替换、中文和 emoji 文件名、目标为目录时的失败保留、临时文件清理与 CSV 边界。

CLI 的 `--eval 'SUM(1,2,3)*2'` 应输出 12；`--check examples/budget.csv` 应为 65 个非空单元格、27 个公式和 0 个错误。默认 demo 把 B4 从 120 改成 200 后，B10=745、D10=65055、E10=36400、F10=28655、B15=22924。

## 平台实现

- `src/platform/platform.c`：UTF-8/UTF-16 路径转换、独占临时文件、覆盖替换和清理。
- `src/ui/terminal_win32.c`：Windows 原生控制台事件、256 色输出、窗口尺寸、光标与控制台状态恢复。
- `src/ui/text.c`：显式 UTF-8 编解码和显示列宽。Windows 路径不再由 CP936 locale 解释 UTF-8。
- `src/main.c`：Windows `wmain` 接收 Unicode 命令行，统一转换成程序内部 UTF-8。

`chcp 65001` 用于设置终端通道；程序本身仍须正确处理 Unicode。二者均已实现，不能用仅改变代码页替代文本转换。

## 人工视觉边界

最终视觉效果还受终端字体、主题、DPI 和字符宽度约定影响。建议在 Windows Terminal 中设置至少 120×32 后运行 `dist/start.cmd`。真实中文输入法候选窗、复杂 emoji 字素簇及与某一 Mac 字体的逐像素一致性不属于自动化测试已经证明的内容。

Windows 与 UNIX 结果应分别记录。Linux/WSL 测试通过不能替代 Windows 原生结果，反之亦然。
