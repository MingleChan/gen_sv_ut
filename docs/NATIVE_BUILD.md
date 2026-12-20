# 编译原生预览版

首次构建请先看 [CentOS 7 本机一键构建与实机验收](NATIVE_QUICKSTART.md)。以下保留各阶段的手工命令。

原生 CLI 支持新建、预览、增量更新、旧工程迁移、SV 反向同步、草稿与代码回写。默认模板内嵌在可执行文件中。上述操作无需 Python 或 Qt。生产入口仍为 gen_sv_ut.py。对照测试使用 Python 3.12 以上，构建需要 CMake 3.23 以上。

## 本机开发

Linux 安装 C++20 工具链和 Ninja 后执行下列命令。Windows x64 使用 VS 2022，将 release 替换为 windows-x64。也可以在已初始化的 MSVC x64 开发终端中使用 Ninja。

```sh
cmake --preset release
cmake --build .work/release --config Release
ctest --test-dir .work/release -C Release --output-on-failure
cmake --install .work/release --config Release --prefix .work/install
```

确认 CTest 列出 model_parity、parser_parity、parser_edges、generation_parity、transactions、update_parity、simulation_parity 和 workbench_parity。缺少合适的 Python 时仍可运行三项 CLI 测试和独立事务测试。开启 Qt 时还会运行 desktop、gui_launch 和 gui_invalid_project，Unix 下增加 simulation_gui。发布构建可通过 -DBUILD_TESTING=OFF 关闭测试。

## CentOS 7

在 [P0 的构建镜像](MIGRATION_STATUS.md) 中准备 CMake 3.31.6、Ninja 1.11.1 和 devtoolset-10。使用 el7 预设，构建、测试和安装均在同一环境和相同路径下运行。只切换预设无法将其他发行版的系统库变为 EL7 库。参见 .github/workflows/native.yml 的 centos7 作业。

```sh
export PATH=/opt/rh/devtoolset-10/root/usr/bin:$PATH
cmake --preset el7
cmake --build .work/el7
ctest --test-dir .work/el7 --output-on-failure
bash tools/check-el7-abi.sh .work/el7/gen_sv_ut .work/el7/model_probe .work/el7/parser_probe
cmake --install .work/el7 --prefix .work/centos7
```

## P6a Qt 工作台

安装 Qt 6.2 或更新版本的 Widgets、Concurrent 开发包，测试还需 Qt Test 与 offscreen 平台插件。Qt 不在默认搜索路径时，可把 Qt 安装前缀传给 `-DCMAKE_PREFIX_PATH`。以下 Linux 命令在仓库根目录执行，示例工程使用新目录。

```sh
cmake --preset release -B .work/desktop -DSVUT_GUI=ON
cmake --build .work/desktop --config Release
ctest --test-dir .work/desktop -C Release --output-on-failure
cmake --install .work/desktop --config Release --prefix .work/install
.work/install/bin/gen_sv_ut -f examples/increment.sv -o .work/increment-gui
.work/install/bin/gen_sv_ut_gui .work/increment-gui
```

也可直接启动 `gen_sv_ut_gui`，按 Ctrl+O 选择已有工程根目录。F5 重新读取，Ctrl+F 筛选表格，点击列标题切换排序。上下拖动表格下方的分隔条可调整详情区。工程包含草稿时显示草稿状态，读取失败时保留上次成功打开的内容。桌面版与下文的 P5 CLI 共用同步和回写核心。原生 CLI 可通过 `--gui` 启动同目录工作台。预览包的构建和验证见 [P8a 打包](NATIVE_PACKAGING.md)。

`SVUT_GUI` 默认关闭。开启后生成独立的桌面程序，CLI 仍无需 Qt。安装命令不会收集 Qt 动态库和平台插件，运行时需要兼容的 Qt 环境。当前 Debian 开发构建无法直接用于 CentOS 7。Windows 可使用 windows-x64 预设及匹配 MSVC 的 Qt 开发包。

除 CTest 的无显示器测试外，可在 Linux 下通过 Xvfb 验证 xcb 窗口和中文显示。去掉 `SVUT_SCREENSHOT` 可关闭截图。

```sh
SVUT_SCREENSHOT="$PWD/.work/desktop.png" xvfb-run -a -s "-screen 0 1600x1000x24" \
    .work/desktop/desktop_test "$PWD/.work/desktop/gen_sv_ut" "$PWD/examples/increment.sv"
```

## P6b 编辑和回写

打开已有工程后，双击或按 F2 编辑指令、激励、用例名、指令绑定和运行设置。端口、模块参数、内置用例及手写用例名保持只读。输入采样条件在指令页单独填写，留空恢复默认。编辑器在提交单元格后检查名称、重复项、拍数和信号，预览时再由核心检查约束和代码归属。复杂表达式仍需编译验证。

| 操作 | 使用方法 |
|---|---|
| 新增与删除 | Insert 新增，Delete 删除选中行。可多选。删除只作用于界面，确认回写后才会删除对应的托管文件 |
| 复制与追加 | 选中行按 Ctrl+C，Ctrl+V 将制表符分隔的行追加到表尾。复制用例时保留信号覆盖和 RM 代码，粘贴后须改为唯一名称。外部表格粘贴用例时使用名称和指令两列 |
| 撤销与重做 | 使用工具栏或 Ctrl+Z 和平台重做快捷键，保留最近 80 步。批量粘贴、删除各算一步。重新加载和成功回写会重置历史 |
| 信号与 RM | 选择单个可配置用例，点击“信号 / RM”。每行填写一个 `信号 = 表达式`，不写分号。可填入与指令匹配的模板。输入采样、首拍条件、覆盖和 RM 编辑器支持 Ctrl+Space 补全 |
| 保存草稿 | Ctrl+S 只写入配置，可保留未完成的表格。更换工程、重新加载和关闭前会提示放弃尚未保存的改动 |
| 预览与回写 | Ctrl+Enter 显示 SV 差异，确认后更新配置与 SV。共享 RM 需另勾选确认。取消不会写盘。即使没有 SV 差异，确认也会保存配置并清除草稿标记 |

工作台监听配置、状态及 SV 文件，收到事件后等待 350 毫秒合并检查，每 15 秒在后台复查。没有本地编辑时自动刷新。有未保存的编辑时保留界面内容并提示冲突，核心拒绝过期写入。用“复制配置”把当前 JSON 文档保存到工程外，再重新加载并核对变更。冲突文档中的旧版本号不能直接提交。已保存草稿与磁盘发生同字段冲突时，先备份配置，按 P5 的 `sync --accept-disk` 流程核对。

运行以下命令对比同一台 Linux 主机上的 Qt 和 Tk 表格交互。需要 Python 3.12、Tk、Qt Test 和 Xvfb。脚本使用临时工程。

```sh
xvfb-run -a -s "-screen 0 1600x1000x24" python3 native/tests/bench_desktop.py .work/desktop
```

## 可选 Qt 试验

在开发机提供 Qt 6 Widgets 开发包和 Xvfb。独立窗口会绘制中文标题、抓取窗口图像并自动退出。需另验中文字形和输入法。

```sh
cmake --preset release -B .work/qt -DSVUT_QT_PROBE=ON
cmake --build .work/qt --target qt_probe
xvfb-run -a .work/qt/qt_probe
```

Debian 13 Qt 6.8.2 的 QtCore 导入 GLIBC_2.35 等超限符号。该库不能用于 CentOS 7 发布。需要在目标 ABI 下另建 Qt、xcb 插件及相应依赖，并在 EL7 复测。

## P2 解析验证

parser_probe 只用于开发测试，未包含在安装目标中。首个参数是 DUT 文件路径。其余选项可以是 -m、-I、-D、--clk、--rst、--rst_pol 及 -E。-E 输出预处理文本，默认以 NUL 分隔字段，供 Python 对照测试读取。以下命令适用于 Linux Release 构建。

```sh
.work/release/parser_probe examples/bus.sv -E
.work/release/parser_probe examples/demo_alu.sv -m demo_alu | tr '\0' '\n'
python3 native/tests/parser_parity.py .work/release/parser_probe
python3 native/tests/parser_edges.py .work/release/parser_probe
```

## P3 新建工程

在仓库根目录运行以下命令。Windows 使用安装目录内对应的 gen_sv_ut.exe。每次生成都要指定尚不存在的目录，省略 -o 时默认为当前目录下的 ut_<模块名>。

```sh
.work/install/bin/gen_sv_ut --help
.work/install/bin/gen_sv_ut -f examples/demo_alu.sv -o .work/demo-new
.work/install/bin/gen_sv_ut -f examples/demo_alu.sv -t templates -o .work/demo-external
```

-t 选用指定目录下的整套模板。支持 @@VAR@@、FOR、IF 和 IFNOT，嵌套上限 256 层。可重复传入 -I 和 -D，支持 -m、--clk、--rst、--rst_pol。已有工程的操作见下节。--gui 可独立使用、与 -o 打开已有工程或在成功生成后打开工程。原生默认模板的 Makefile 使用 gen_sv_ut 执行缓存、回归和报告。显式外部模板按提供的内容渲染。

安装 pyslang 12.2.0 后 generation_parity 会自动增加 10 组 SV 静态检查。未安装时仅跳过该部分。可从 Linux 开发环境单独复测生成与端到端耗时。

```sh
python3 native/tests/generation.py .work/release/gen_sv_ut
python3 native/tests/bench_generate.py .work/release/gen_sv_ut --runs 7
```

状态文件使用 SHA-256。native/third_party 中的 [PicoSHA2 v1.0.1](https://github.com/okdshin/PicoSHA2/tree/v1.0.1) 保留 MIT 许可，调整为 32 位运算字并增加整块输入接口。安装包包含其许可证。GCC x86_64 构建在 CPU 具备 SHA、SSSE3 和 SSE4.1 时调用 Jeffrey Walton 公开到公有领域的 [SHA-Intrinsics](https://github.com/noloader/SHA-Intrinsics/blob/master/sha256-x86.c) 分块函数。可选指令仅用于该函数。其他 CPU 和 MSVC 使用通用实现。可在 CMake 配置时加 -DSVUT_PORTABLE_SHA=ON 强制验证通用路径。

## P4 预览和更新

以下命令以本机安装目录为例。CentOS 7 采用 EL7 构建的 `.work/centos7/bin/gen_sv_ut`。更新时传入原先的模块名、宏、搜索路径、时钟复位选项和模板目录。已有目录需要显式指定操作。

```sh
exe=.work/install/bin/gen_sv_ut
"$exe" -f examples/pipe.sv -o .work/pipe
"$exe" -f examples/pipe.sv -o .work/pipe --update --dry-run
"$exe" -f examples/pipe.sv -o .work/pipe --update
"$exe" -f examples/pipe.sv -o .work/pipe --force --dry-run
```

- `--dry-run` 打印端口变化和统一格式差异，不创建工程、临时目录、锁或备份。变更数量包含状态文件，差异正文省略该文件。可单独使用或与 `--update`、`--force` 之一组合。
- `--update` 保留原创建时间。若生成结果没变，保留所有本地编辑。若本地与生成内容都变了，程序只在能用新模板的同名块还原原始生成哈希时合并。请把算法写在 `// USER_CODE_BEGIN: name` 和 `// USER_CODE_END: name` 之间，保留标记及其缩进。重名、缺失、嵌套或块外冲突会阻止这次合并。为避免丢失手写内容，先人工核对冲突文件。
- `--force` 覆盖同名生成文件，与 `--update` 互斥。保留非生成文件与 `ut_gui_config.json`。状态缺失时无法安全合并内容不同的文件。损坏的状态文件即使强制覆盖也会报错，请先从匹配的备份恢复。
- 变更按批次预检并暂存。已有工程将被替换的原件移入根目录下的 `.ut-backup-*`，按原相对路径保存，最后写入有变动的 `.ut-state.json`。无变化时不写盘。恢复时应同时核对备份内的状态文件、对应工程文件和本批新增文件。备份只含被替换的原件。
- 项目路径不允许符号链接或 Windows 重解析点。保留顶层 `.ut-*` 名称给状态和事务使用。已存在的 `.ut-write-lock` 会阻止写入。正常异常会触发逆序回滚。若有外部编辑导致无法恢复，程序保留恢复目录并报告路径。强杀进程、断电、文件系统损坏不能保证自动恢复。遇到遗留锁时先确认没有写入进程，保存现场、核对备份与状态后再移走锁目录。
- Linux 优先使用 `renameat2(RENAME_NOREPLACE)`。旧内核或不支持该操作的文件系统使用同一文件系统内的硬链接，要求支持硬链接。新工程优先整目录发布，回退模式先独占创建根目录再逐个发布。构建时加 `-DSVUT_NO_RENAMEAT2=ON` 可复测回退模式。

### 从旧工程迁移

先生成单独的新版目标工程。源、目标目录不能相同或相互包含。先看预览，确认后再运行最后一条命令。

```sh
"$exe" -f examples/pipe.sv -o .work/pipe-new
"$exe" migrate old_ut .work/pipe-new
"$exe" migrate old_ut .work/pipe-new --apply
```

只迁移 `dut_protocol.sv` 和 `dut_rm.sv` 的 8 个常用函数体。源工程只读。目标工程的同名函数体会被替换并备份，迁移结果作为本地编辑保留，不改生成基准。遇到缺失、重复函数或不能安全拆分的初始化代码时中止。自定义测试、约束、文件列表、GUI 配置及其余改动仍需单独核对。迁移后请复核信号名称和编译结果。

### 验证

```sh
ctest --test-dir .work/release -R 'transactions|update_parity' --output-on-failure
python3 native/tests/update.py .work/release/gen_sv_ut
```

`transactions` 在测试进程内通过回调注入失败，发布 CLI 不提供故障注入开关。`update_parity` 对照 Python 的更新、迁移、预览及原件保护。CI 在独立 CentOS 7 容器执行 `native/tests/el7_runtime.sh`。状态解析采用内置 [nlohmann/json 3.12.0](https://github.com/nlohmann/json/releases/tag/v3.12.0)，安装时附 MIT 许可，无额外动态库。

## P5 同步、草稿与回写

原生核心入口为 `native/core/workbench.hpp` 的 `svut::edit_project`。CLI 可直接试用。以下示例在仓库根目录运行，输出目录须为新目录。将编辑文档保存到工程外，避免重定向截断工程内的 `ut_gui_config.json`。

```sh
exe=.work/install/bin/gen_sv_ut
ut=.work/increment-p5
"$exe" -f examples/increment.sv -o "$ut"
"$exe" sync "$ut" > .work/edit.json
```

用 UTF-8 文本编辑器打开 `.work/edit.json`。只改顶层 `gui` 对象中的编辑字段。例如把 `gui.in_cond` 从空字符串改为 `in_valid`，保留 `_revision` 和用例的 `meta`。先预览再应用。

```sh
"$exe" patch "$ut" .work/edit.json
"$exe" patch "$ut" .work/edit.json --apply
"$exe" sync "$ut" > .work/after.json
```

如需先保存草稿，在应用之前选用以下流程。保存会改变配置版本，后续使用工程内草稿或最新返回的文档。不要复用保存前的文档。

```sh
"$exe" draft "$ut" .work/edit.json > .work/saved.json
"$exe" patch "$ut"
"$exe" patch "$ut" --apply
```

| 编辑字段 | 内容 |
|---|---|
| `gui.in_cond` | 输入采样条件，保留工具的有效槽位检查 |
| `gui.instrs` | 每行含 `name`、`beats`、`lat`、`cond`，数值使用字符串，多输出延迟用空格分隔 |
| `gui.stim` | 每行含 `sig`、`typ`、`val`。类型支持 `fixed`、`rand`、`inside`、`dist`，如 `(0:10,1:90)` |
| `gui.cases` | 新建行可写 `{"name":"quick","kind":"","custom":[],"rm_code":""}`。每条自定义赋值含 `sig` 和 `val`。空 RM 代码使用默认实现 |
| `gui.run` | 保留用例、种子和事务数。P5 不启动仿真 |

### 外部修改与安全边界

- `sync` 默认只读，扫描 `tb/env` 和 `tb/tests` 下的 `.sv`、`.svh`。从状态或配置读取 DUT，输出版本 4 的 JSON 文档。诊断发往标准错误。`sync --save` 写入配置。CLI 按次扫描，Qt 工作台会监听文件变化。
- `draft` 只写配置，标记 `gui.draft`。草稿与磁盘改动分属不同字段时可合并。若同时改了同一字段，先备份草稿并核对 SV。`sync --accept-disk` 只读预览采用磁盘值的结果，加 `--save` 才保存。整个用例表视作一个字段。
- 文档版本覆盖工程配置、状态和 SV 内容。文档过期会拒写。外部 SV 修改后，先重新 `sync` 并核对文档，或用 `sync --save` 更新已保存的基线。不要并发编辑工程。
- `patch` 默认只显示 SV 差异，数量不含配置。加 `--apply` 后先在内存重新解析拟写内容，再用 P4 事务提交 SV 和配置。变更的 SV 原件进入备份。成功后清除草稿标记，保留原来的 `.ut-state.json` 生成基准。
- 只对带独立生成标记、注册名和文件名匹配的托管用例进行整文件生成或删除。未改动的用例沿用原文件。手写用例可编辑能确定归属的绑定、简单赋值和 RM。重命名、删除手写用例、移除继承信号或改写复杂控制流需直接编辑 SV。共享或内置 RM 的预览列出受影响的用例，确认后在应用命令上追加 `--allow-shared-rm`。内置算法应保留函数签名、初始化和已有用户块标记。
- 反向解析面向本工程模板和常见手写形式。动态指令表、条件约束等可能无法映射到表格。遇到解析警告先检查源文件。回读检查不能代替 SV 编译或 EDA 仿真。

运行 `ctest --test-dir .work/release -R 'workbench_parity|transactions' --output-on-failure` 可单独检查回写和事务保护。安装 pyslang 后额外检查生成用例及删除用例后的工程。

## P7 原生仿真与回归

原生默认模板生成的工程使用 GNU Make、POSIX shell、grep、常用 Unix 文件工具及现有 UVS/UVD 环境。无需 Python。请在执行机将对应平台的 `gen_sv_ut` 放入 PATH，或把环境变量 `SVUT` 指向它的绝对路径。Qt 界面会自动指定同目录下的 CLI。将工程移到另一台机器时，检查 `rtl/rtl.f` 中的 RTL 路径和工具路径。仅在可信工程中运行 Makefile。

以下命令在已有工程的 `sim` 目录执行，按实际工具位置替换第一行。按许可证和机器资源调整并发数。

```sh
export SVUT=/opt/gen_sv_ut/bin/gen_sv_ut
make comp MODE=fast
make sim TC=tc_sanity SEED=42 TXN_NUM=100
make all MODE=debug TC=tc_sanity SEED=42
make regress REGRESS_TCS="tc_sanity" REGRESS_SEEDS="101 102 103" REGRESS_JOBS=2 REGRESS_COV=1
make report
```

- 保留 `all`、`comp`、`sim`、`run`、`regress`、`report`、`gui`、`cov_gui` 和 `clean`。在同一工程同时启动多个独立编译或回归会争用输出，请用一次回归中的并发选项调度。波形及覆盖率的编译开关必须与运行匹配。
- `MODE=fast` 在关闭波形、覆盖率且未指定 DPI 源时启用 `gen_sv_ut uvs compile`。R1 的键包含编译器标识及内容、Makefile、参数、文件列表及其路径、源码与递归字面量 include 内容。命中还要求 uvsim 仍可执行，路径、大小、修改时间和内容摘要均匹配。旧版缓存会在首次使用时失效。动态或歧义 include、未支持的文件列表选项会退回编译。外部环境或许可配置变化后，执行普通 `make comp` 强制重编。
- `gen_sv_ut uvs regress` 按用例与种子组合分配 1 到 64 个并发槽位，重复项只运行一次。默认 `all` 由仿真器在同一进程中运行全部注册用例。要跨用例并发时显式传入空格分隔的注册名。每组有单独的日志、波形及覆盖率数据库。运行中按完成顺序刷新 `log/regress_summary.log`，全部结束后按输入顺序发布。仅全部 PASS 时返回成功。失败、超时、未检查和运行异常分别标记 FAIL、TIMEOUT、UNCHECKED 和 ERROR。
- `gen_sv_ut uvs report log` 生成 `log/report.html`，包括日志链接、首条错误、各次采样覆盖率和自动覆盖点的合并命中率。各点的 bin 按位取并集，再对覆盖点等权平均。缺失记录、块数不匹配或数据不一致时显示 N/A。该值不含手写覆盖点、cross 和代码覆盖率。
- Qt 的“仿真与回归”面板在工程的 sim 目录运行 make，显示实时输出并保留最近 5,000 个文本块。面板的参数供本次执行使用，默认值来自“回归管理”。未回写的编辑和草稿不会参与仿真。Linux 停止操作先通知整个进程组，1.2 秒后强制结束仍在运行的组成员。Windows 先挂起 make，加入 Job Object 再恢复执行，取消时终止作业。仍待真机验证。已完成任务的汇总可用于检查中断现场。

**R1 仿真复用。** Qt 请求 `sim` 时会先核对本次会话的普通构建，或通过 `make all` 进入工程编译流程。命令行 `make sim` 仍只运行已有产物。详见 [复用条件和验证](SIMULATION_REUSE.md)。已归档的 G4 包没有此修复，适用 [P8b 使用限制](NATIVE_RELEASE_REVIEW.md)。

### 升级和复测

对原生 P6b 或 Python 生成的旧工程，先用同一套 RTL 参数执行原生 `--update --dry-run`。检查 Makefile 差异后运行 `--update`。原有未修改 Makefile 会备份并升级，手改冲突需要人工核对。旧的 `sim/uvs_tools.py` 保留在磁盘上，升级后的 Makefile 不调用它。显式使用 `-t templates` 会选择仓库的 Python 参考模板，可能重新引入 Python 依赖。

```sh
ctest --test-dir .work/desktop -R 'simulation|desktop' --output-on-failure
xvfb-run -a .work/desktop/simulation_gui_test
```

上述测试使用临时工程及模拟编译器和仿真进程。商业仿真器、实际许可证、UVD 窗口和目标机进程管理需在实际执行环境验收。

**R2 回归调试。** 新构建可在回归结果中按原配对调试，详见 [用例、日志和复测方法](SIMULATION_REPLAY.md)。
