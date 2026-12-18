# 编译原生预览版

P4 原生 CLI 支持新建、预览、增量更新和旧工程迁移，默认模板内嵌在可执行文件中。生成时无需 Python 或 Qt。生产入口仍为 gen_sv_ut.py。对照测试使用 Python 3.12 以上，构建需要 CMake 3.23 以上。

## 本机开发

Linux 安装 C++20 工具链和 Ninja 后执行下列命令。Windows x64 使用 VS 2022，将 release 替换为 windows-x64。也可以在已初始化的 MSVC x64 开发终端中使用 Ninja。

```sh
cmake --preset release
cmake --build .work/release --config Release
ctest --test-dir .work/release -C Release --output-on-failure
cmake --install .work/release --config Release --prefix .work/install
```

确认 CTest 列出 model_parity、parser_parity、parser_edges、generation_parity、transactions 和 update_parity。缺少合适的 Python 时只运行三项 CLI 测试和独立事务测试。发布构建可通过 -DBUILD_TESTING=OFF 关闭测试。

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

-t 选用指定目录下的整套模板。支持 @@VAR@@、FOR、IF 和 IFNOT，嵌套上限 256 层。可重复传入 -I 和 -D，支持 -m、--clk、--rst、--rst_pol。已有工程的操作见下节。--gui 继续使用 gen_sv_ut.py。生成工程内的 sim/uvs_tools.py 和对应的 Makefile 功能仍需要 Python，计划在 P7 迁移。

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
