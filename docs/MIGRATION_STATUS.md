# 原生迁移进度

**R1 完成仿真复用修复，生产切换仍暂缓。** 见 [R1 验证与限制](SIMULATION_REUSE.md)、[发布决策与恢复办法](NATIVE_RELEASE_REVIEW.md) 和 [G4 现场清单](GUI_ACCEPTANCE.md)。工作分支 refactor/native，Python 参考提交 e9dca22，P8a 为 4179807，G4 为 8123b52。原生 CLI 预览版可新建、预览、更新和迁移工程，支持 SV 反向同步、保存草稿及回写。生产入口仍为 gen_sv_ut.py，原有测试、模板和示例保持不变。

## 验证记录

| 检查 | 结果 |
|---|---|
| 旧版 Python 测试 | Debian 13 x86_64、Python 3.12.14、pyslang 12.2.0、Tk 9 和 Xvfb 下 68 项通过，无跳过 |
| 模拟 UVS 回归 | tests/regress.sh 通过，包含预期失败场景 |
| 固定延迟 | Icarus 12，延迟 2 拍，10,000 次比对通过 |
| Debian 13 默认 g++ 14.2 编译探针 | 需要 GLIBC_2.34、GLIBCXX_3.4.32、CXXABI_1.3.9，检查器拒绝，CentOS 7.9 容器实测无法加载 |
| EL7 devtoolset-10 的 g++ 10.2.1 编译同一探针 | 最高导入 GLIBC_2.14、GLIBCXX_3.4.11、CXXABI_1.3.5，静态检查通过，独立 CentOS 7.9 容器成功输出示例.sv |
| 仍待验收 | Windows 真机与 MSVC、实际 EL7 执行机、中文输入法、真实 UVS/UVD 与许可、分发授权 |

运行基线的命令如下，依赖仅用于开发和验证。

```bash
UT_TEST_TK=1 xvfb-run -a -s "-screen 0 1600x1000x24" python3 -m unittest discover -s tests -v
bash tests/regress.sh
python3 benchmarks/fixed.py -n 10000
```

EL7 构建参考为 quay.io/pypa/manylinux2014_x86_64@sha256:87d00d62fe5a878c2ac82a1b6dd025b930ff665db6204298eff11f5d13cd0c35，编译器路径 /opt/rh/devtoolset-10/root/usr/bin/g++。云端 Docker 的 vfs 存储驱动逐层复制会超出磁盘容量，本次使用同一镜像合并后的文件系统 svut-p0-el7:local，需显式设置编译器 PATH。独立运行镜像为 quay.io/centos/centos@sha256:e4ca2ed0202e76be184e75fb26d14bf974193579039d5573fb2348664deef76e。两个容器共享宿主机内核。详见 [复测命令](COMPATIBILITY.md)。

## P1 构建与模型

[构建说明](NATIVE_BUILD.md)。使用 CMake 3.31.6 和 Ninja，Debian 13 GCC 14.2 与 EL7 GCC 10.2.1 各通过 4 项 CTest。对照 3 个参数、128 个端口，共 876 行。干净的 CentOS 7.9 容器通过 CLI 和模型探针启动验证。CLI 导入最高 GLIBC_2.2.5、GLIBCXX_3.4.9，模型探针最高 GLIBC_2.14、GLIBCXX_3.4.11、CXXABI_1.3.5。

Qt 6.8.2 在 Debian 13 的 Xvfb/xcb 环境通过窗口试验，但该发行版 QtCore 超过 EL7 上限。EL7 的 Qt 专用构建和桌面验收仍待完成。Windows x64 已有构建配置，尚未在 Windows 上执行。新增 CI 尚未远端运行。

## P2 原生解析器

入口为 `native/core/parser.hpp` 的 `svut::preprocess` 和 `svut::parse_file`。返回值分别为预处理文本和完整 DutInfo。每次调用独立建立宏表。ParseOptions 的 warn 回调接收含 [WARN] 前缀、不含末尾换行的警告。调用者需显式设置回调以展示警告。解析失败抛出 ParseError。核心不依赖 Python、Qt 或第三方解析库。

- 对照 Python 参考实现的 59 个场景逐个比较预处理文本、完整 DUT 字段、退出码和诊断。118 次比较全部一致，含 21 项预期解析失败与一个 10,000 数据端口用例。
- Debian 13 Release、Debian 13 ASan/UBSan、EL7 Release 均通过 6 项 CTest。EL7 解析探针最高导入 GLIBC_2.14、GLIBCXX_3.4.18、CXXABI_1.3.5。独立 CentOS 7.9 容器成功解析 4 个仓库示例及 10,002 个总端口的合成输入。
- parser_edges 单独验证有意修正的行为。属性扫描跳过字符串及 @(*)，避免跨模块误删。缺失 endmodule 时不会借用下一个模块的结束符。缺失文件与目录输入返回可读错误。
- 维持当前工具的轻量 SV 子集。仅展开同一预处理文本中无参数、无外部端口的简单 interface.modport。保留 64 层 include 上限，原生宏展开另设 256 层嵌套保护。未支持完整 SystemVerilog 语义展开。
- 本机临时计时使用 Python 3.12.14 与 GCC 14.2 Release，按 benchmarks/generate.py 构造 32 位交替输入输出，加 clk 和 rst_n。仅调用各自 parse_file，含读取与预处理，各预热一次，11 次取中位数。100、1,000、10,000 个数据端口分别为 Python 0.754、8.662、86.521 ms 和原生 0.066、0.833、10.457 ms。未计进程启动、渲染和工程写入，数据不代表完整生成性能。

## P3 原生工程生成

[构建与操作说明](NATIVE_BUILD.md)。CLI 串起 RTL 解析、生成上下文、内嵌或外部模板渲染、TODO 清单和 .ut-state.json 写入。模板编译和渲染在创建目录之前完成。只允许新建目录，普通写入异常时逆序清理本轮创建的文件与目录。异常退出或断电仍可能留下部分工程，未实现 P4 的事务式更新。

- Debian 13 GCC 14.2 Release、同平台 ASan/UBSan 强制通用 SHA-256 路径、EL7 GCC 10.2.1 Release 均通过 7 项 CTest。测试另覆盖模板语法错误、文件与目录重名导致的写入失败、拒绝已有目录、哈希分块边界和非法参数。
- generation_parity 对照 17 组新建工程，固定参考端时间后 383 个文件逐字节相同，包含状态和 SHA-256。校验成功时的输出、警告、TODO 分类和行号。原生生成的 demo_alu 由 Python --update 复读，写入 0 个文件。另用 EL7 二进制对照 10,000 个数据端口的合成输入，23 个文件一致。
- Debian 13 上 pyslang 12.2.0 检查 4 个仓库示例及有符号数、数组、三态、包类型、宏、组合逻辑共 10 组工程，均为 0 错误、0 警告。
- EL7 CLI 最高导入 GLIBC_2.14、GLIBCXX_3.4.18、CXXABI_1.3.5。仅挂载二进制目录和示例目录，在独立 CentOS 7.9 容器中运行，4 个示例各写入 23 个文件。未运行 Windows、真实执行机和商业 EDA 验收。生成器无需 Python，工程内仿真辅助脚本保留到 P7。

在 Debian 13 同一台支持 SHA 指令的主机上比较 Python 3.12.14 与 EL7 Release。运行 `python3 native/tests/bench_generate.py .work/centos7/bin/gen_sv_ut`。各规模另有 clk 和 rst_n。每个程序预热一次后交替运行 7 次取中位数，计入进程启动、解析、渲染、状态和写盘。每次输出到全新目录，标准输出重定向。此结果不包含仿真，实际耗时随 CPU 和文件系统变化。

| 数据端口 | Python ms | C++ ms | 加速倍数 |
|---:|---:|---:|---:|
| 10 | 117.06 | 10.73 | 10.91 |
| 100 | 127.01 | 12.77 | 9.95 |
| 1,000 | 180.89 | 28.17 | 6.42 |
| 5,000 | 371.29 | 113.25 | 3.28 |
| 10,000 | 693.82 | 192.02 | 3.61 |

## P4 工程更新与迁移

[使用方法、恢复步骤及限制](NATIVE_BUILD.md#p4-预览和更新)。CLI 增加 `--dry-run`、`--update`、`--force` 与 `migrate SOURCE TARGET [--apply]`。沿用 Python 的状态文件、创建时间和对原始生成内容计算的哈希。迁移仅导入协议和 RM 中 8 个函数体。源工程只读，默认预览。原有 tests、benchmarks、examples、templates 和 Python 实现均未改动。

- 事务层 `ProjectTree` 保存文件原始字节，比较时统一换行。先校验路径和变更，暂存后复查磁盘，已有文件备份到 `.ut-backup-*`，变更的状态文件最后安装。普通异常触发逆序回滚。遇到外部写入阻碍恢复时，保留原件、报告恢复目录，不覆盖外部编辑。工程写入锁只协调原生写入者，不能替代多进程文件系统事务，也不保证断电或强杀后的自动恢复。
- 拒绝损坏或重复键的状态 JSON、不安全路径、符号链接、重复或嵌套的待合并用户块，以及源和目标相互包含的迁移。保留 GUI 配置，禁止外部模板占用事务保留路径和项目根目录的 GUI 配置名。
- Debian 13 GCC 14.2 Release、同平台 ASan/UBSan（强制通用 SHA-256 和旧内核硬链接路径）、EL7 GCC 10.2.1 Release 均通过 9 项 CTest。原 Python 的 test_update.py 5 项通过。EL7 CLI 最高导入 GLIBC_2.14、GLIBCXX_3.4.18 和 CXXABI_1.3.5。
- `transactions` 在保留备份和临时备份两种模式共注入 28 次异常。逐项验证恢复后的文件字节、时间戳和目录结构，另测新建失败、过期快照、并发编辑、锁冲突及恢复受阻。`update_parity` 对照整棵工程、备份原件、端口变化、手写块合并、冲突拒写、只读迁移和 30 组统一格式差异。P3 的 383 个文件对照与 10 组静态检查继续通过。
- 独立 CentOS 7.9 容器中，4 个示例重复更新均写入 0 个文件。通过迁移、预览、新增端口后保留 RM 编辑、冲突停止和强制覆盖备份验证。另在 Debian 13 上使用 EL7 CLI 迁移旧版 increment 算法并新增输出端口，pyslang 检查 0 错误、0 警告。10,000 数据端口的合成输入新增一个输出，预览和更新均报告 10 个文件，保留手写代码，再次更新写入 0 个文件。
- 尚未实测 Windows、真实执行机内核和 UVS/UVD。远端 CI 未运行。生成器本身无需 Python，生成工程的仿真辅助脚本保留至 P7。

## P5 反向同步与回写

[操作说明](NATIVE_BUILD.md#p5-同步草稿与回写)。无 Qt 依赖的接口为 `svut::edit_project`，CLI 增加 `sync`、`draft` 和 `patch`。从工程的 SV、状态及版本 4 配置恢复指令、采样条件、激励、用例、继承和 RM 归属。保护非托管源码，按字段处理草稿与磁盘变更。回写前重新建立索引、核对版本、在内存回读修改结果。配置与 SV 使用同一批次提交。未修改的用例不重新生成。

- Debian 13 Release、Debian 13 ASan/UBSan 和 EL7 Release 各通过 10 项 CTest。EL7 CLI 最高导入 GLIBC_2.14、GLIBCXX_3.4.18、CXXABI_1.3.5。在独立 CentOS 7.9 容器中用系统 glibc 2.17 和 libstdc++ 4.8.5 跑通生成、更新、迁移、同步、保存草稿、预览和回写。重复应用写入 0 个 SV 文件。
- `workbench_parity` 对照 Python 同步元数据、配置和四类 RM 用例生成结果。覆盖组合、流水、单拍多输出、多拍、四类激励、非字母顺序、重复写入、删除用例和手写约束。pyslang 在生成和删除用例后分别检查，均为 0 错误、0 警告。原 Python 测试在 Xvfb 下 68 项通过，无跳过。
- 在 Debian 13 上使用 EL7 CLI，给 increment 添加 256 个按名称降序排列的用例。首次写入 257 个 SV 文件，回读顺序一致，再次应用所有文件时间戳不变。等长替换包文件中的 include 并恢复原修改时间后，直接回写被拒绝。
- 验证父类和工厂返回的 RM、super 调用顺序、子类赋值覆盖、共享 RM 确认、同一个 RM 的矛盾编辑、伪造标记、旧配置升级、过期文档和草稿冲突。写回内置 RM 后增加 RTL 输出并执行 `--update`，用户算法和新端口均保留。事务测试增加暂存期间新增嵌套 `.svh` 文件时的拒写检查。
- 轻量反向解析限于模板和常见手写形式。CLI 每次主动扫描，自动监听与界面交互留给 Qt 阶段。尚未验收 Windows、真实执行机内核、真实 UVS/UVD 和远端 CI。

## P6a Qt 工作台基础界面

[构建与验证](NATIVE_BUILD.md#p6a-qt-工作台)。开启 `SVUT_GUI` 构建独立的 `gen_sv_ut_gui`。Qt 6 Widgets 主窗口沿用七个工作区并新增模块参数页。Qt Concurrent 在后台调用 P5 的只读同步接口。表格采用 QAbstractTableModel、QSortFilterProxyModel 和 QTableView，支持筛选、排序及行详情。打开失败时保留当前工程。回归管理只展示保存的设置，问题定位显示同步提示。

- Debian 13、GCC 14.2、Qt 6.8.2 Release 通过 11 项 CTest。桌面测试使用原生 CLI 生成中文路径工程，检查导航、模型一致性、筛选、排序、缩放、草稿加载、只读保护与失败恢复。另在 Xvfb 下通过 xcb 窗口测试，检查了中文截图。已安装的 GUI 在 offscreen 下完成启动冒烟检查，CLI 动态依赖不含 Qt。
- Ubuntu CI 已加入桌面构建和测试，远端未运行。Windows 尚未实测。当前 Debian Qt 超出 EL7 ABI 上限，CentOS 7 的 Qt 库、插件及真实显示环境仍待验收。P5 的 EL7 CLI 保持不变。原有 Python 入口、测试、模板和示例未修改。

## P6b Qt 编辑与安全回写

[操作与复测](NATIVE_BUILD.md#p6b-编辑和回写)。指令、采样、激励、用例和运行设置支持编辑，增加输入校验、撤销重做、批量复制粘贴、信号补全、用例赋值和 RM 模板。通过 P5 核心保存草稿和预览差异，共享 RM 需单独确认。监听文件并周期复核。外部编辑与本地未保存内容并存时保留当前界面，过期提交被拒绝。可复制配置备份后重新加载。

退出回归覆盖未保存编辑、点击放弃、关闭窗口和进程正常返回，并核对配置及协议文件内容。此前撤销栈在销毁时触发回调，访问了已销毁的状态栏。现将回调生命周期绑定到状态栏标签。Release 下 offscreen 连续通过 5 次，Xvfb/xcb 另通过 1 次。

性能对照完成后复跑完整回归。Debian 13 Release 通过 11 项 CTest，其中 12 组 pyslang 检查均为 0 错误、0 警告。原有 Python 测试在 Xvfb 下通过 68 项，无跳过。模拟 UVS 回归通过，含预期的非法参数失败。Icarus 延迟 2 拍，10,000 次比对通过。已安装 GUI 的帮助入口可运行。

### 表格交互耗时

在 Debian 13、Qt 6.8.2 Release、Python 3.12.14、Tk 9.0 下运行 `native/tests/bench_desktop.py`。两端在同一 Xvfb 显示器上使用 1180 × 810 窗口，依次读取同一临时配置，比较读取前后的 SHA-256。每个规模含等量的端口与固定激励。万行输入哈希为 `9b771f37568832ec35e31d2a952124faf7c0a70a2e523d412c0e25381418d561`。

每项取 21 次，按耗时升序取第 11 和第 20 个值，单位为毫秒。两端均先确认端口页可见，立即筛选 data_0 至 data_9 循环。随后在可见激励页依次将首条固定值改为 1 至 21 并执行界面校验。从设置值前开始，到处理待办界面事件与重绘请求后停止。排除加载、键盘防抖等待、物理屏幕刷新、完整 SV 回读及写盘。两端使用各自的控件、校验与渲染实现。

| 行数 | 操作 | Tk 中位数 | Qt 中位数 | Tk P95 | Qt P95 |
|---:|---|---:|---:|---:|---:|
| 100 | 筛选 | 2.18 | 4.95 | 4.62 | 8.79 |
| 100 | 编辑与校验 | 3.15 | 1.47 | 5.55 | 3.47 |
| 1,000 | 筛选 | 3.52 | 5.42 | 5.07 | 10.85 |
| 1,000 | 编辑与校验 | 5.40 | 2.38 | 7.72 | 4.13 |
| 10,000 | 筛选 | 10.09 | 6.11 | 13.33 | 10.33 |
| 10,000 | 编辑与校验 | 31.11 | 12.45 | 33.73 | 15.06 |

万行筛选和编辑校验的中位耗时分别下降约 39% 和 60%。100 和 1,000 行的筛选仍以 Tk 更快。本次只测表格交互，不能据此估算完整应用或仿真的加速倍数。

## P7 原生仿真与回归

[部署与复测](NATIVE_BUILD.md#p7-原生仿真与回归)。原生默认工程由 23 个文件变为 22 个，Makefile 调用 `gen_sv_ut uvs` 执行快速编译、回归调度和 HTML 报告，无需 Python。命令行运行时将可执行文件加入 PATH 或设置 SVUT。Qt 工作台提供“仿真与回归”面板，使用同目录 CLI，支持实时输出、取消和打开日志目录或报告。保留原有 templates、tests、benchmarks、examples 和 Python 实现。外部模板按用户提供的内容渲染，可能自带 Python 依赖。

- Debian 13 Release 启用 Qt，13 项 CTest 通过。Xvfb/xcb 另验证运行面板的参数检查、编译失败、回归参数、中文输出和取消忽略 SIGTERM 的子进程。原 Python 测试在 Xvfb 下 68 项通过，无跳过。模拟 UVS 回归通过，Icarus 延迟 2 拍，10,000 次比对通过。生成对照用 Python 引擎及只调整 P7 差异的参考模板，368 个文件匹配，12 组 pyslang 检查 0 错误、0 警告。
- EL7 GCC 10.2.1 Release 通过 11 项 CTest。CLI 最高导入 GLIBC_2.15、GLIBCXX_3.4.18 和 CXXABI_1.3.5。独立 CentOS 7.9 运行容器通过既有冒烟测试，并用模拟编译器和模拟 make 检查缓存命中、双并发四任务回归和 HTML 报告。EL7 构建容器另用实际 GNU Make 执行生成的 Makefile。
- 覆盖缓存参数变更、嵌套头文件等长同时间戳修改、uvsim 替换、编译失败、动态 include、重复任务去重、并行波形与覆盖率隔离、日志判定和报告转义。中途停止的两任务回归保留一条已完成记录，报告显示有效数据 1/2、总覆盖率 N/A。旧工程升级保留旧脚本并备份 Makefile，重复更新写入 0 个文件。
- 未实测真实 UVS/UVD、许可证和目标机内核。Windows 的构建、进程树终止和带 POSIX 工具的 Makefile 环境仍待验证。当前 Debian Qt 不能作为 EL7 发布库。远端 CI 未运行。

## P8a 双平台预览包

[构建与复测](NATIVE_PACKAGING.md) · [运行说明](NATIVE_PACKAGE.md)。从 6bc6c35 继续。打包输出在 `.work/dist`，二进制不提交。Qt 动态链接，源码归档单独放在压缩包旁。CLI 的 `--gui` 通过绝对路径启动同目录工作台，不经 shell。`--check-gui` 运行窗口与工程加载自检。独立启动工作台可打开已有工程，新工程通过 CLI 生成。未移植 Python 的独立 DUT 选择器。

| 文件 | 字节 | SHA-256 |
|---|---:|---|
| gen_sv_ut-preview-linux-x86_64-el7.tar.gz | 11,359,246 | `7cb75dc85b11be6572bc3c5557fd323771983dd928b284a2cd1fe94b4ae2bec6` |
| gen_sv_ut-preview-windows-x64-mingw.zip | 14,132,629 | `a2a13fa72bda5fb958013e6159889b233e34af517958af1a53c96e4b6328f61c` |

- EL7 原生编译 Qt 6.5.3 Widgets 及 xcb 插件。系统 libstdc++ 保持不变。9 个 ELF 的最高导入为 GLIBC_2.16、GLIBCXX_3.4.19、CXXABI_1.3.7。仅 CLI 最高为 GLIBC_2.15、GLIBCXX_3.4.18、CXXABI_1.3.5。复核最终安装的两个可执行文件与打包输入逐字节一致。
- 隔离 CentOS 7.9 运行容器使用 glibc 2.17 和 libstdc++-4.8.5-44.el7。无桌面依赖时通过 CLI 自检及 el7_runtime.sh。补齐系统桌面运行包后通过 ldd -r、私有 Qt 加载及 Xvfb/xcb 工程读取、绘制自检。EL7 构建容器还在 X11 下通过解压包重定位、桌面交互及仿真面板测试。容器共享 Linux 6.18.64 内核。
- Windows 使用 Debian 13 MinGW-w64 GCC 14 POSIX 交叉构建和官方 Qt 6.8.3 MinGW 组件。裁剪随包 MinGW 运行库的调试信息，ZIP 从 21.31 MB 降到 14.13 MB。检查 PE32+ x64、控制台及 GUI 子系统、非系统 DLL 的导入与导出。Wine 10 下实测中文和空格安装路径，工程路径另含 &。通过生成、无变化更新、同步、工作台加载、无效工程拒绝、desktop_test 及 transaction_test。旧 msvcrt 对独占文件标志报告警告，改为 CreateFileW 的 CREATE_NEW 后重测通过，包括暂存碰撞拒写和 28 个回滚故障点。
- 复核解压清单中 Linux 123 个文件、Windows 152 个文件的 SHA-256。直接读取最终 ZIP 内 9 个 PE，核实 5,901 个随包 DLL 导入符号。重新裁剪 3 个 MinGW 运行库会更新 PE 时间戳和校验字段，归档校验值只对应本次产物。
- Debian 与 EL7 各通过 15 项 CTest。Debian 对照生成 368 个文件，12 组 pyslang 检查均为 0 错误、0 警告。原有测试 68 项通过，无跳过。模拟 UVS 回归通过，Icarus 延迟两拍比对 10,000 次通过。

### 万端口 CLI 对照

在同一 Debian 13 主机、编译结束后运行 `python3 native/tests/bench_package.py <解压目录>/bin/gen_sv_ut`。同一份 10,000 个数据端口另加 clk、rst_n 的输入。两端各预热一轮后交替运行 7 轮，每次启动新进程，计入启动至退出，标准输出丢弃。新建后立即对各自工程做无变化更新，验证 SV 体积和更新前后各文件大小、时间戳。取耗时和 wait4 返回的每个子进程峰值 RSS 各自的中位数。两种生成器各用本身默认模板，原生端已按 P7 去除 Python 辅助脚本。结果不含仿真或 GUI。

| 操作 | Python ms | EL7 CLI ms | 耗时比 | Python 峰值 MiB | EL7 CLI 峰值 MiB |
|---|---:|---:|---:|---:|---:|
| 新建 | 747.44 | 241.77 | 3.09× | 70.98 | 45.82 |
| 无变化更新 | 826.92 | 396.85 | 2.08× | 94.16 | 65.77 |

## P8b 发布审查

复核 8123b52 的两个 G4 归档，保留原生内部验证用途。Debian Release 19 项 CTest、原 Python 68 项测试、模拟回归和 Icarus 10,000 次比对通过。新增默认模板跨版本升级、独立快照回退以及 Unix 进程突然退出测试。CentOS 7.9 运行容器复测通过。测试未改变发布程序。

[审查记录](NATIVE_RELEASE_REVIEW.md) 列出了 Qt 可能运行旧编译结果、失败任务重跑缺口、小表筛选耗时、跨版本写入和实机验证风险。后续按仿真正确性、回归操作与性能、双平台现场复审的顺序处理。Windows 真机、真实 CentOS 7 执行机、商业 EDA、授权和安全维护评审仍未完成。保留 Python 生产入口。

## R1 仿真正确性

在 ac1634a 上复现修改 RTL 后仍执行旧产物的问题。Qt 现在核验普通模式的会话构建，快速模式进入原生编译缓存，不能证明可复用时回到工程的编译流程。编译失败或取消后不会继续启动仿真。命令行 `make sim` 仍只仿真。P8b 复现用例修改前后的累计编译次数由 1、1、1、2 变为 1、1、2、2。详见 [复用规则、回归与计时](SIMULATION_REUSE.md)。

生产入口继续使用 Python。本轮未更新 G4 压缩包。下一步建议 R2 使用 High 补齐选中项调试、按原配对重跑非 PASS 项和小表筛选优化。R3 使用 Extra High 重新打包并开展目标机、商业 EDA 和分发复审。

## R2 回归调试与筛选

在 `de09362` 上增加选中项调试和非 PASS 原配对重跑。调试使用独立日志和波形目录，保留原回归结果。端口筛选减少重复排版和绘制。详见 [操作、性能和验证边界](SIMULATION_REPLAY.md)。G4 压缩包未更新，继续保留 Python 生产入口。R3 建议 Extra High，复建候选包、核对目标机和真实 EDA，并复审分发。

R2 的百行筛选 P95 仍未证明不劣化，暂未验收。详见 [R2 交接与配对测量数据](R2_HANDOFF.md)。
