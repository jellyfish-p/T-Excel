# T-Excel

T-Excel 是用 C17 编写的终端电子表格。界面采用 Excel 风格布局：列字母、行号、活动单元格、公式栏与底部状态栏；Windows 使用原生 Win32 控制台 API，macOS/Linux 使用 ncursesw 显示中文和 UTF-8 文本。默认工作表为 1000 行、52 列（A–AZ），直接启动会载入演示数据。

它适合学习公式解析、依赖图与增量重算，不是 Excel 文件兼容实现：不支持 `.xlsx`、多个工作表、持久化格式、复制时调整相对引用或撤销。CSV 保存原始内容与公式，导出计算值会丢失公式。

## 构建与测试

GitHub Actions CI 已关闭，工作流配置已移除；仍可手动执行以下构建和测试命令。

需要 C17 编译器和 CMake。Windows 原生构建不需要 ncurses、MSYS2 运行时或 WSL；当前实测工具链为 MinGW-w64 GCC 16.2.0。macOS/Linux 交互界面需要宽字符 ncurses 开发库。Debian/Ubuntu 可运行 `sudo apt install build-essential cmake libncurses-dev`；macOS 安装 Xcode Command Line Tools 后运行 `brew install cmake ncurses`，CMake 会优先查找 Homebrew 的 ncursesw。终端应使用 UTF-8 locale。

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

Windows 程序也会自行启用 UTF-8 控制台代码页，并通过 Unicode API 转换文本与文件名；不依赖系统默认 ANSI 区域设置。预构建目录 `dist` 中的 `start.cmd` 和 `start.ps1` 已设置终端 UTF-8，后者在退出时恢复 PowerShell 的原编码。建议窗口至少 120×32。

不需要终端 UI 时，可构建命令行计算与测试：

```sh
cmake -S . -B build-headless -DTEXCEL_BUILD_UI=OFF
cmake --build build-headless --parallel
ctest --test-dir build-headless --output-on-failure
```

GCC/Clang 下可用 `-DTEXCEL_SANITIZERS=ON` 开启 AddressSanitizer 和 UndefinedBehaviorSanitizer，`-DTEXCEL_WARNINGS_AS_ERRORS=ON` 将编译警告视为错误。CTest 包含四组核心测试、两个命令行测试，以及启用 UI 时的纯 C 伪终端集成测试（Windows 为 ConPTY，UNIX 为 forkpty），共七组；Release 构建也保留测试断言。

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
| 编辑已有内容 | F2；Enter 提交，Esc 取消 |
| 替换当前内容 | 直接输入可打印字符 |
| 清空当前单元格 | Delete |
| 保存原始公式 CSV / 打开 CSV | Ctrl+S / Ctrl+O |
| 跳转到 A1 地址 | Ctrl+G |
| 全量重新计算 / 帮助 | F9 / F1 |
| 翻页 | Page Up / Page Down |
| 跳至当前行首列 / 末列 | Home / End |
| 退出 | Ctrl+Q / Ctrl+C |

有未保存修改时，打开其他文件和退出会询问是否丢弃；输入 `y` 确认。支持终端鼠标单击选中单元格，实际可用性取决于终端。CSV 保存失败会保留修改标记，加载失败会保留原工作表。

## 单元格与公式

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
