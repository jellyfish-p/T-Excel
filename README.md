# T-Excel

T-Excel 是用 C17 编写的终端电子表格。界面采用 Excel 风格布局：列字母、行号、活动单元格、公式栏与底部状态栏；Windows 使用原生 Win32 控制台 API，macOS/Linux 使用 ncursesw 显示中文和 UTF-8 文本。默认工作表为 1000 行、52 列（A–AZ），直接启动会载入演示数据。

它适合学习公式解析、依赖图与增量重算，不是 Excel 文件兼容实现：不支持 `.xlsx`、多个工作表、持久化格式、复制时调整相对引用或撤销。CSV 保存原始内容与公式，导出计算值会丢失公式。

## 构建与测试

GitHub Actions CI 已关闭，工作流配置已移除；仍可手动执行以下构建和测试命令。

需要 C17 编译器和 CMake。Windows 原生构建不需要 ncurses、MSYS2 运行时或 WSL；Windows 上次提交记录的实测工具链为 MinGW-w64 GCC 16.2.0；本轮修改仍需 Windows 实机复验，MSVC 尚未实测。macOS/Linux 交互界面需要宽字符 ncurses 开发库。Debian/Ubuntu 可运行 `sudo apt install build-essential cmake libncurses-dev`；macOS 安装 Xcode Command Line Tools 后运行 `brew install cmake ncurses`，CMake 会优先查找 Homebrew 的 ncursesw。终端应使用 UTF-8 locale。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/texcel
```

Windows PowerShell / pwsh 可使用：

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

Windows 程序自行启用 UTF-8 控制台代码页，并在 OS 边界转换 Unicode 文本与文件名，退出前刷新输出再恢复代码页。构建后运行 `.\build-win\texcel.exe --demo`，建议窗口至少 120×32；仓库没有预构建程序或启动脚本。

MinGW 已加入 PATH 后可运行 `powershell -ExecutionPolicy Bypass -File .\scripts\check-windows.ps1 -Generator "MinGW Makefiles"`。MSVC 可在 Visual Studio 开发者 PowerShell 中运行同一脚本并省略生成器，或指定已安装的 Visual Studio 生成器。脚本分别构建 UI/headless，将命令、退出码、工具链、日志和 UTF-8 报告写入 `test-results/windows-check/`，尚未在 Windows 实机执行；详见 [Windows 验证说明](docs/windows-testing.md)。

不需要终端 UI 时，可构建命令行计算与测试：

```sh
cmake -S . -B build-headless -DTEXCEL_BUILD_UI=OFF
cmake --build build-headless --parallel
ctest --test-dir build-headless --output-on-failure
```

macOS/Linux GCC/Clang 可用 `-DTEXCEL_SANITIZERS=ON` 开启并检查 ASan+UBSan 运行库；原生 Windows 请求 ON 会明确配置失败。`-DTEXCEL_WARNINGS_AS_ERRORS=ON` 将警告视为错误。`cmake/CompilerOptions.cmake` 区分 GNU 风格编译器与 MSVC/clang-cl，后者使用 `/utf-8` 并统一处理安全 CRT 弃用提示；这些配置不代表 MSVC 已通过实测。CTest 预期 UNIX UI 构建 9 项、Windows UI 构建 8 项、headless 构建 7 项；独立 `text` 测试不依赖 curses，Release 也保留测试断言。

## 使用

```sh
./build/texcel --demo
./build/texcel --empty
./build/texcel table.csv
./build/texcel --eval '=SUM(1,2,3)'
./build/texcel --check table.csv
./build/texcel --export-values table.csv values.csv
./build/texcel --help
./build/texcel --version
```

`texcel [--demo | --empty | file.csv]` 打开交互界面；默认显示演示表，`--empty` 创建空表。`--eval` 计算表达式，`--check` 列出 CSV 非空单元格的计算结果，发现公式错误时退出码为 2，文件或命令错误为 1。`--export-values` 将计算结果写入另一个 CSV。命令行选项的完整说明以 `--help` 为准。

| 操作 | 快捷键 |
| --- | --- |
| 移动 | 方向键；Tab 向右并在行末换行；Shift+Tab 向左；Enter 向下 |
| 编辑已有内容 | F2、Ctrl+E，或点击顶部 fx 行的标签／输入区域 |
| 替换当前内容 | 直接输入可打印字符 |
| 清空当前单元格 | Delete |
| 保存原始公式 CSV / 打开 CSV | Ctrl+S / Ctrl+O |
| 跳转到 A1 地址 | Ctrl+G |
| 全量重新计算 / 帮助 | F9 / F1 |
| 翻页 | Page Up / Page Down |
| 跳至当前行首列 / 末列 | Home / End |
| 退出 | Ctrl+Q / Ctrl+C |

单元格编辑统一在顶部 fx 栏显示输入与光标。选中单元格后使用 F2、Ctrl+E 或点击 fx 行编辑原始内容；直接键入字符会替换内容。编辑中 Enter 提交并保持当前单元格选中，Esc/Ctrl+C 取消本次输入、保留原值并返回表格导航。长文本按字符显示列宽横向滚动，底部显示编辑提示；文件路径、确认和跳转提示仍在底部。鼠标操作是否可用取决于终端。

有未保存修改时，打开其他文件和退出会询问是否丢弃；输入 `y` 确认。支持终端鼠标单击选中单元格，实际可用性取决于终端。CSV 保存失败会保留修改标记，加载失败会保留原工作表。

## 单元格与公式

文本使用跨平台纯 C 严格 UTF-8 编解码，显示列宽仍由 OS 处理。UNIX UI 启动选择 UTF-8 `LC_CTYPE`，不改变公式使用的 `LC_NUMERIC`。已有内容含非法 UTF-8 时，F2 拒绝编辑并保留原字节，避免静默截断；可直接输入替换内容。

普通输入保存为文本或数值；以 `=` 开头的输入解析为公式。前置单引号强制保存为文本，例如 `'=SUM(1,2)`。引用使用 A1 形式，允许 `$A$1` 等锚定写法；当前没有复制填充操作，因此 `$` 不涉及复制时的引用位移。

```text
=1+2*3
=-2^2
=2^3^2
=SUM(A1:B10)
=IF(A1>0,ROUND(A1/3,2),0)
```

支持 `+ - * / ^`、后缀百分号 `%`、一元正负号、括号，以及 `= <> < <= > >=` 比较；比较结果为 `0` 或 `1`。幂右结合，因此 `2^3^2` 为 `512`；幂优先于一元负号，因此 `-2^2` 为 `-4`。函数包括 `SUM`、`AVERAGE`、`MIN`、`MAX`、`COUNT`、`IF`、`ABS`、`ROUND`、`AND`、`OR`、`NOT`，函数名不区分大小写。范围只能作为聚合函数的参数，不能直接参与标量算术。`TRUE` / `FALSE` 分别为 1 / 0，字符串使用双引号，内部双引号写成两个双引号。聚合函数跳过文本和空格；`COUNT` 也跳过错误，其他聚合函数传播错误。空值参与标量运算时按 0 处理，文本不自动转换为数字。

`IF` 只计算被选中的分支，但依赖图会静态收集两个分支的引用。因此 `=IF(0,A1,1)` 放在 A1 仍被判定为循环。公式错误显示为 `#PARSE!`、`#REF!`、`#DIV/0!`、`#VALUE!`、`#NAME?`、`#CYCLE!`、`#NUM!`、`#LIMIT!` 或 `#MEMORY!`。

输入限制为每单元格 4096 字节，公式嵌套最多 128 层，展开引用最多 100000 项；公式解析还限制 AST 节点数量。超限公式产生 `#LIMIT!`；过长的单元格编辑或 CSV 字段会被拒绝。工作表最多 1000000 个单元格，CSV 加载按内容范围与最小尺寸扩展，超过限制会失败。

## 文件格式与代码入口

CSV 按 UTF-8 字节保存，支持可选 BOM、逗号、引号转义、字段内换行、CRLF 和末行无换行。写出时使用 CRLF，按已用区域保存；空表写为空文件。空白尾部行列、界面状态和工作表尺寸不会持久化。保存先独占创建同目录临时文件，关闭成功后再替换目标文件；UNIX 使用 `rename`，Windows 使用 Unicode `CreateFileW` 和 `MoveFileExW(MOVEFILE_REPLACE_EXISTING)`；这保证替换的原子性，不承诺断电持久性。

核心入口：

- [sheet.h](include/texcel/sheet.h)：`sheet_set`、`sheet_value`、`sheet_begin_batch` / `sheet_end_batch`、`sheet_recalculate` 与重算统计。
- [formula.h](include/texcel/formula.h)：`formula_parse`、`formula_dependencies`、`formula_evaluate`；实现分为 [formula_parse.c](src/core/formula_parse.c) 与 [formula_eval.c](src/core/formula_eval.c)。
- [io.h](include/texcel/io.h)：`sheet_load_csv`、`sheet_save_csv`、`sheet_export_values`。
- [架构说明](docs/architecture.md)：所有权、依赖图、增量计算和文件事务边界。
- [Windows 测试交接](docs/windows-testing.md)：原生 Windows 构建、测试方法和平台边界。
