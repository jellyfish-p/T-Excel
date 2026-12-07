# 架构与工程约束

T-Excel 将计算、文件和终端界面分层。`texcel_core` 负责地址、值、公式与工作表，`texcel_io` 负责 CSV，`texcel_platform` 负责 UTF-8 文件路径与事务文件操作，`texcel_ui` 负责终端界面，`texcel` 负责命令行入口和演示数据。关闭 `TEXCEL_BUILD_UI` 后，核心、文件处理、非交互命令与测试仍可构建。公开接口位于 `include/texcel/`，实现位于 `src/`。

## 数据模型与所有权

`Sheet` 是不透明类型，使用零基行列坐标；A1 地址转换集中在 `address.c`。每个单元格保留用户原始输入、缓存的公式 AST 和计算结果。原始公式与显示结果是不同的数据，因此 CSV 保存和计算值导出走不同入口。

`Formula` 拥有 AST 与去重后的引用列表。`Value` 区分空值、有限数值、文本和错误；文本指针是借用，调用方不得释放，也不能跨工作表修改长期保存。编辑器先复制原内容到独立缓冲区，再提交修改。

`sheet_set` 在坐标、长度或内存分配失败时保留旧单元格；公式语法错误和引用错误是合法的编辑结果，存为错误值，而不是拒绝编辑。工作表由创建者持有并通过 `sheet_destroy` 释放。UI 接受 `Sheet **`，成功加载新表后替换旧表。

## 解析和求值

公式使用独立的词法、语法解析与求值过程。[formula_parse.c](../src/core/formula_parse.c) 负责词法、解析、AST 生命周期与依赖接口，[formula_eval.c](../src/core/formula_eval.c) 负责求值；两者通过私有的 [formula_internal.h](../src/core/formula_internal.h) 共享 AST 结构。AST 在输入改变时建立并缓存，重算无需重新解析未修改公式。解析器处理运算优先级、右结合幂、函数参数与范围展开，并返回诊断信息。

`-2^2` 解析为 `-(2^2)`，比较产生数字 0 或 1。范围仅能用于聚合参数。`IF` 在求值时只访问选中的分支；依赖列表仍包含两个分支，保持静态图稳定。由此产生的循环判定与动态分支选择无关。

公式求值通过 `FormulaResolver` 获取引用值，解析器不依赖 `Sheet` 内部结构。非有限数值转为 `#NUM!`，错误通过值传播。输入、嵌套、节点和展开引用都有上限，避免任意深递归和无界分配；主要上限为 4096 字节输入、128 层嵌套、100000 展开引用，整个工作表最多 1000000 格。

## 依赖图和增量重算

每个公式维护指向依赖单元格的边，工作表同步维护反向边。单元格修改后，沿反向边标记受影响的后继为 dirty；未受影响的缓存值可直接复用。替换公式时更新旧边和新边，避免过期依赖继续触发重算。

重算通过迭代 Tarjan 算法识别强连通分量。多节点强连通分量及含自环的单节点分量是循环，标为 `#CYCLE!`。采用显式栈而非按依赖链递归，避免长链耗尽 C 调用栈；其余节点按依赖顺序计算，确保读取依赖时已有有效缓存。引用循环错误的下游公式按正常错误传播规则得到结果。

`sheet_begin_batch` / `sheet_end_batch` 可嵌套。批次内编辑更新数据和 dirty 状态，最外层结束后统一重算；调用方应在该时刻之后读取计算值。CSV 导入与演示数据初始化使用批次，避免每写一格就重复求值。`RecalcStats` 暴露修改数、求值数、公式求值数、循环格数与修订号，便于测试增量行为。F9 调用 `sheet_recalculate` 请求全量重算。

## CSV 与事务边界

CSV 解析以固定大小字段缓冲逐字节处理。四种状态分别表示字段起始、普通字段、引号字段及闭合引号；普通字段中的双引号、闭合引号后的非分隔字符、未闭合引号和 NUL 字节都会失败。引号字段内保留原始换行，普通记录接受 CRLF、LF 或 CR。UTF-8 内容不转码，文件开头的 BOM 被忽略。

加载先完整解析一遍，检查字段长度、行列尺寸及矩形单元格总数；再分配满足 `min_rows` / `min_cols` 的新工作表，回到文件起点并批量写入。两遍都使用同一个有界解析器，第二遍仍校验语法和写入结果。任一失败都销毁新表并返回错误，调用方原工作表保持可用。空文件创建至少 1×1 的表，或调用方指定的更大最小尺寸。

保存只遍历已用区域，对含逗号、双引号或换行的字段加引号，并将双引号写为两个双引号。原始保存读取 `sheet_raw`；值导出读取 `sheet_value`，不保留公式。目标路径旁独占创建唯一临时文件；写入和关闭成功后才替换目标。`src/platform/platform.c` 以 `_WIN32` 条件编译选择 Windows 的 `CreateFileW(CREATE_NEW)` / `MoveFileExW(MOVEFILE_REPLACE_EXISTING)` 或 UNIX 的 `mkstemp` / `rename`。Windows 文件路径规范化为绝对路径，超长时增加扩展长度前缀（含 UNC）；临时文件使用同目录短名称，避免目标名接近长度上限时追加后缀失败。所有上层路径均为 UTF-8；Windows 在 OS 边界转换为 UTF-16，并使用 `_wfopen`、`DeleteFileW` 等宽字符入口。失败清理临时文件，不主动删除旧目标。这里保证单次替换的原子性，没有通过 `fsync` 提供崩溃或断电后的持久性保证，也不提供并发编辑合并。

## 终端界面

UI 只处理导航、编辑、显示和文件命令，计算逻辑留在核心。`terminal.h` 在 Windows 选择 `terminal_win32.c`，在 UNIX 选择 ncursesw。Windows 使用 `ReadConsoleInputW` 读取 Unicode 键盘、鼠标和窗口事件，通过 `WriteConsoleW` 与 Windows 支持的 VT 序列输出 256 色画面；退出时恢复控制台模式、光标与代码页。Windows 不链接 ncurses。命令行入口使用 `wmain` 接收 Unicode 参数，并在恢复原控制台代码页前刷新 stdout/stderr。

单元格编辑器将原始内容、输入与光标统一放在顶部 fx 栏。F2、Ctrl+E 或点击 fx 行的标签／输入区域进入已有内容编辑；直接键入字符进入替换编辑。Enter 提交后保持当前选中格，Esc/Ctrl+C 取消。长文本按字符显示列宽横向滚动，底部提供明确的编辑提示。文件路径、确认和跳转等提示继续使用底部输入区域；鼠标事件是否可用取决于终端。

编辑器内部以 Unicode 标量存储，UTF-16 代理项在 Windows 输入边界合并。`text.c` 使用跨平台纯 C 严格 UTF-8 编解码，拒绝过长编码、孤立续字节、代理项和截断序列，显示列宽仍由各 OS 实现。UNIX 启动选择 UTF-8 `LC_CTYPE`，不改变公式使用的 `LC_NUMERIC`。已有非法 UTF-8 内容的 F2 编辑会被拒绝，保留原字节并防止静默截断；直接输入仍可替换内容。渲染按显示列宽裁剪，并保留双宽字符。字符宽度参考 Windows NLS 分类与宽字符范围；组合 emoji 等完整字素簇编辑不在当前实现范围。终端初始化与恢复集中在 `ui_run`；退出、打开和保存均通过工作表 API 操作。未保存状态由 UI 维护，保存成功才清除。

该布局借鉴 Excel 的表头、网格、公式栏与状态栏，但没有 Excel 工作簿格式支持。多工作表、持久化样式、复制填充时的相对引用调整和撤销均不在当前范围。

## 验证

CTest 的 `basics` 检查地址和值，`formula` 检查语法、优先级、函数、随机输入及错误，`engine` 检查依赖、循环、批处理、3000 级长链和随机编辑后的增量／全量结果一致性，`io` 检查 UTF-8、CSV 转义、公式往返、空文件及失败路径。两个 CLI 测试覆盖命令行计算和示例文件检查；`terminal_ui` 通过纯 C 的 `forkpty` 启动真实程序，验证中文、公式、取消编辑、保存与退出，并设定超时和清理流程。核心测试基于 `assert`，CMake 在 Release 下也显式保留断言。GitHub Actions CI 已关闭且工作流配置已移除，CMake/CTest、ASan/UBSan 和 headless 构建仍可手动执行；Windows 的 `windows_terminal_ui` 则用 `CreatePseudoConsole` 启动实际原生程序，验证中文与补充平面字符、编辑取消、Unicode 文件名、覆盖保存、窗口尺寸变化和退出。终端颜色与字体最终取决于用户的终端。
## 构建与验证边界

`cmake/CompilerOptions.cmake` 按命令行前端区分 MSVC/clang-cl 与 GNU 风格编译器，MSVC 风格使用 `/W4`、`/utf-8`、可选 `/WX`，并通过 `_CRT_SECURE_NO_WARNINGS` 处理有边界检查的标准 CRT 调用。MSVC 尚未实测。`TEXCEL_SANITIZERS` 面向 macOS/Linux GCC/Clang 的 ASan+UBSan 组合，并检查编译链接能力；原生 Windows 请求 ON 会明确失败。

CTest 预期 UNIX UI 为 9 项、Windows UI 为 8 项、headless 为 7 项。`text` 独立检查严格 UTF-8 编解码且不依赖 curses；UNIX `terminal_invalid_utf8` 检查编辑保护。`scripts/check-windows.ps1` 是手动验证入口，记录 UI/headless 的命令、退出码、工具链和日志；尚未在 Windows 实机运行。当前证据与待复验项见 [Windows 验证说明](windows-testing.md)。

GitHub Actions CI 保持关闭。仓库不维护逐文件静态哈希清单，源码包 SHA-256 随打包生成；CMake 安装仅包含可执行文件，不生成启动脚本。
