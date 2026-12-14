# 纯 SystemVerilog 模块级 UT 自动生成工具 (`gen_sv_ut`) 使用指南 Wiki

欢迎使用 **`gen_sv_ut`** —— 一款专为数字芯片前端设计与验证工程师打造的**零依赖、纯 SystemVerilog（Non-UVM）、高可扩展模块级单元测试（Unit Test, UT）自动生成工具**。只需提供顶层 RTL 文件与模块名，即可在数秒内生成一套符合 IEEE 1800-2017 标准、具备中途异步复位恢复能力的完整验证环境。

---

## 目录

1. [核心架构优势](#一核心架构优势)
2. [工具快速上手与使用方法](#二工具快速上手与使用方法)
3. [生成工程目录结构与全文件职责详解](#三生成工程目录结构与全文件职责详解)
4. [激励产生、流转、检测与统计全链路流程图](#四激励产生流转检测与统计全链路流程图)
5. [用户定制修改指南与分类实战示例](#五用户定制修改指南与分类实战示例)
6. [图形界面（GUI）使用指南](#六图形界面gui使用指南)
7. [模板变量与模板引擎参考手册](#七模板变量与模板引擎参考手册)
8. [常见问题与解答 (FAQ)](#八常见问题与解答-faq)

---

## 一、核心架构优势

相较于手工搭建传统 Verilog Testbench 或动辄数千行样板代码的重量级 UVM 环境，本工具生成的纯 SV UT 架构具备以下七大核心优势：

| 维度 | 核心亮点说明 |
| :--- | :--- |
| **1. 零第三方依赖，内网即拿即用** | `gen_sv_ut.py` 与 `gui/` **100% 仅使用 Python 3.8+ 标准库**（`re`、`argparse`、`pathlib`、`dataclasses`、`tkinter` 等），无需安装 `jinja2`、`pyverilog`、`PyQt` 等任何外部包，直接拷贝至离线隔离的 Linux EDA 服务器即可运行。 |
| **2. 纯 SV 轻量面向对象，零 UVM 负担** | 不依赖 UVM 库，免去宏展开与编译期开销；保留 OOP 虚方法多态、去 `case` 化的**自注册工厂模式**（`` `DUT_REGISTER_TEST ``）与运行时 Plusargs 动态配置，遵循 IEEE 1800-2017 标准语法（适配 UVS 仿真器）。 |
| **3. 迷你预处理与高鲁棒 RTL 解析** | 内置纯标准库预处理器，支持 `-I`（`` `include ``）与 `-D`（`` `define `` / `` `undef `` / `` `ifdef `` / `` `ifndef `` / `` `elsif `` / `` `else `` / `` `endif ``）；自动剥离注释与 `(* ... *)` 属性，兼容 **ANSI / 非 ANSI**、粘性端口、`wire logic` 双修饰符、`localparam` 依赖闭包裁剪、`signed`、`inout` 三态及**多维非打包数组全展开**。 |
| **4. 协议与算法集中收口** | 所有指令表、包首/握手判定与控制位默认值统一收口至 `tb/env/dut_protocol.sv`，黄金算法收口至 `tb/env/dut_rm.sv`，无需改动底层驱动/监听/接口组件，隐藏 `ut_epoch` 等内部机制。 |
| **5. 0ns 异步复位硬件门控与输出位置化窗口** | `dut_if` 内置独立 `drv_cb`/`mon_cb`（`#1step`/`#0`，约定 `drv_cb` 只写、`mon_cb` 只读）及 **`ut_enabled + ut_epoch` 0ns 硬件门控**；`dut_monitor` 按 kind 维护**输出位置化窗口**（指令表 `out_lat` 列表逐输出拍倒计数，经 `get_instr_cfg` 派生访问），并向多个 RM **内联扇出**采样流，配合 `0ps` `mon_step_ev` 同步事件，无 `#1ps` 延时技巧。 |
| **6. 多通道分桶计分、防假 PASS 与防误覆盖保护** | `dut_scb` 支持按 `txn.channel` 分通道比对，`check_<port>` 默认 `1'b0`（0 个启用字段或 0 事务比对均自动判 FAIL，防漏配/空跑假 PASS），并接入全局 SVA 断言错误计数；`dut_cov` 拆分为 `cg_in`/`cg_out` 并覆盖有符号正负极值；生成时默认防覆盖保护（`--force`）。 |
| **7. 内置 GUI 配置与一键编译看波** | 通过 `--gui` 即可启动基于标准库 `tkinter` 的图形界面，可视化配置采样条件、指令类型表、激励约束、测试用例与 RM 逻辑，一键受控回写代码并调用 `sim/Makefile` 完成编译仿真与波形查看，配置自动持久化至 `ut_gui_config.json`。 |

---

## 二、工具快速上手与使用方法

> [!IMPORTANT]
> **极速上手工作流（命令行或 GUI 均适用，日常仅需关注 2 个核心文件）**：
> 1. **生成环境**：`python3 gen_sv_ut.py -f <dut.sv> -m <top_module> -o ./ut_<top_module>`（追加 `--gui` 可直接打开图形配置界面，详见[第六章](#六图形界面gui使用指南)）。
> 2. **零改码冒烟首跑**：在 `sim/` 下编译后加 `+BYPASS_SCB` 运行（如 `make comp` 后 `./uvsim +TC=tc_sanity +TXN_NUM=20 +BYPASS_SCB`），打印 `SIMULATION PASS (BYPASS_SCB UNCHECKED)` 确认编译与时钟复位链路通畅。
> 3. **正式闭环验证（仅改 2 处 `[MUST-DO]` 文件，或在 GUI 中配置后点“生成代码”）**：
>    - 打开 `tb/env/dut_protocol.sv`：填写指令表 `get_instruction_table()`、包首判定 `is_kind_head()`（默认返回 `1'b0`，必须填写）以及输入有效握手 `is_in_handshake()`；
>    - 打开 `tb/env/dut_rm.sv`（或各用例专属 RM 子类）：在 `calc_expected()` / `calc_multicycle()` 中填入黄金计算逻辑，并**显式置位需校验输出的 `exp_txn.check_<port> = 1'b1;`**（默认全为 `1'b0`）；
>    - 在 `sim/` 下执行 `make all TC=tc_sanity`（或 `./uvsim +TC=all +TXN_NUM=200`）完成全用例比对回归！

### 2.1 运行环境要求
* **Python 版本**：Python 3.8 及以上（Linux / Windows / macOS 均可）；如需使用 `--gui`，要求 Python 带标准库 `tkinter`（Linux 若精简安装需安装系统 `python3-tk`）。
* **EDA 仿真器**：**合见工软 UVS + UVD**（`sim/Makefile` 默认预置，支持 SystemVerilog IEEE 1800-2017 标准）。

### 2.2 Python 生成脚本命令行参数

在终端执行 `python3 gen_sv_ut.py -h` 可查看完整参数说明：

| 参数选项 | 是否必选 | 默认值 | 功能说明 |
| :--- | :---: | :--- | :--- |
| `-f`, `--dut_file` | 生成时必选 | 无 | 待测设计（DUT）顶层 Verilog/SystemVerilog 文件路径（仅 `--gui -o <已有目录>` 重新打开 GUI 时可省略）。 |
| `-m`, `--top_module` | 生成时必选 | 无 | DUT 顶层 `module` 名称（仅 `--gui -o <已有目录>` 重新打开 GUI 时可省略）。 |
| `-o`, `--out_dir` | 可选 | `./ut_<top_module>` | 生成的 UT 验证工程输出根目录（若目录已存在默认拒绝覆盖以保护手写代码）；搭配 `--gui` 且省略 `-f/-m` 时用于指定要重新打开的已有 UT 目录。 |
| `--force` | 可选 | 关闭 | 当目标输出目录已存在时，显式允许强制覆盖重新生成。 |
| `-t`, `--template_dir` | 可选 | `<脚本同级目录>/templates` | 自定义层次化 `.tpl` 模板根目录路径。 |
| `--clk` | 可选 | 自动识别 | 手动指定时钟信号名（覆盖自动识别的 `clk`/`aclk`/`pclk` 等；若无时钟则创建虚拟 `tb_clk`）。 |
| `--rst` | 可选 | 自动识别 | 手动指定复位信号名（覆盖自动识别的 `rst_n`/`aresetn`/`rst` 等）。 |
| `--rst_pol` | 可选 | 按命名自动推断 | 手动强制指定复位有效极性：`low`（低有效，`negedge`）或 `high`（高有效，`posedge`）。 |
| `--gui` | 可选 | 关闭 | 生成 UT 环境后弹出 `tkinter` 图形配置界面；若仅传 `-o <已有目录> --gui`（不传 `-f/-m`），则直接读取该目录下 `ut_gui_config.json` 打开 GUI（目录或配置不存在时报错退出）。 |
| `-I <dir>` | 可选（可重复） | 无 | RTL 头文件搜索目录（供内置预处理器解析 `` `include ``，并自动写入 `rtl/rtl.f` 的 `+incdir+`）。 |
| `-D <NAME[=VAL]>` | 可选（可重复） | 无 | 预处理宏定义（供 `` `ifdef ``/`` `define `` 展开，并自动写入 `rtl/rtl.f` 的 `+define+`）。 |

> [!TIP]
> **复位极性自动推断规则**：凡信号名以 `_n`、`_b`、`_l`、`_ni`、`_bi`、`_li` 结尾，或包含 `rstn`、`resetn`、`rst_n`、`reset_n` 字样，工具自动判定为**低有效下降沿异步复位**（`negedge`）；其余复位命名自动判定为**高有效上升沿异步复位**（`posedge`）。组合逻辑模块若无时钟/复位端口，工具会自动生成仅用于 TB 节拍调度的虚拟 `tb_clk` / `tb_rst_n` 并给出 `[WARN]` 提示，不会向 DUT 例化连接多余引脚。

### 2.3 生成与仿真三步走示例

**第 1 步：一键生成 UT 验证环境（以待测文件 `./rtl/delay1.v` 为例，仓库本身不附带示例 RTL，请替换为您的实际路径）**
```bash
# 基础用法：生成纯 SV UT 环境
python3 gen_sv_ut.py -f ./rtl/delay1.v -m delay1 -o ./ut_delay1

# 生成后直接启动 GUI 图形界面配置
python3 gen_sv_ut.py -f ./rtl/delay1.v -m delay1 -o ./ut_delay1 --gui

# 已有 UT 目录直接重新打开 GUI（不重新生成环境）
python3 gen_sv_ut.py -o ./ut_delay1 --gui

# 进阶用法：手动覆盖非标准命名的时钟与高有效复位
python3 gen_sv_ut.py -f ./rtl/my_core.sv -m my_core -o ./ut_my_core --clk core_ck --rst por_rst --rst_pol high
```

**第 2 步：进入 `sim/` 目录编译与运行**

生成的 `sim/Makefile` 已内置合见工软 **UVS + UVD** 的完整构建规则：
```bash
cd ./ut_delay1/sim

# 使用内置 Makefile（合见工软 UVS + UVD）
make comp                               # 仅编译（生成 ./uvsim）
make all TC=tc_sanity SEED=42 WAVE=1    # 编译 + 指定用例/种子运行并导出 USDB 波形
make run TC=tc_sanity TXN_NUM=200       # 仅运行（sim 的别名，复用已编译的 ./uvsim）
make gui TC=tc_sanity SEED=42           # 用 UVD 打开设计库与波形
make regress                            # 一次编译，按 REGRESS_TCS x REGRESS_SEEDS 批量回归并汇总报告
make all TC=tc_sanity SEED=42 COV=1     # 编译 + 运行并收集覆盖率（COV 默认 0）
make cov_gui TC=tc_sanity SEED=42       # 用 UVD 打开上一步生成的覆盖率数据库 cov/<TC>_<SEED>/uvs.cdb
make clean                              # 清理除 Makefile 外的全部临时产物
```

> [!NOTE]
> **`sim/Makefile` 默认变量**：`TC ?= tc_sanity`、`SEED ?= 123456`（置空则 `-nonfixed_seed`）、`TXN_NUM ?= 100`、`WAVE ?= 1`、`COV ?= 0`、`TIMESCALE := 1ns/1ps`；回归配置 `REGRESS_TCS := all`、`REGRESS_SEEDS := 101 102 103 104 105`、`REGRESS_WAVE := 0`、`REGRESS_COV := 1`，回归日志按 `FAIL_PATTERN` 关键字与仿真退出码判定 PASS/FAIL 并写入 `log/regress_summary.log`。编译/仿真日志位于 `log/`，波形位于 `wave/wave_<TC>_<SEED>.usdb`，覆盖率位于 `cov/`。

> [!TIP]
> **时间精度兜底说明**：生成的验证环境代码不包含硬编码 `` `timescale `` / `timeunit`，所有延时均带显式 `1ns` 单位字面量，统一由仿真器编译参数（如 `-timescale 1ns/1ps`）兜底。若您的被测 RTL 内部自带粗糙精度指令（如 `` `timescale 1ns/1ns ``），请在仿真器编译参数中统一覆盖时间精度，避免半周期小数（如 `0.5ns`）被取整。

**第 3 步：零改码首跑看波形与免重编译切换用例（Plusargs）**
```bash
# 0) 零改码冒烟首跑（在填写 RM 算法前，跳过计分板报错，快速确认编译/时钟/复位/激励链路通畅）
./uvsim +TC=tc_sanity +TXN_NUM=20 +BYPASS_SCB

# 1) 填入 RM 算法后运行基础冒烟测试
./uvsim +TC=tc_sanity +TXN_NUM=200 +VERBOSITY=INFO

# 2) 一键顺序回归所有已注册测试用例（用例间自动隔离并施加硬件异步复位）
./uvsim +TC=all +TXN_NUM=100 +TIMESCALE=1ns/1ps +TIMEOUT=1000000
```

### 2.4 仿真运行时命令行参数汇总（Plusargs）

| 运行时参数 | 默认值 | 作用范围 | 说明 |
| :--- | :--- | :--- | :--- |
| `+TC=<tc_name\|all>` | `tc_sanity` | `dut_test_mgr` | 指定运行的测试用例类名；传入 `+TC=all` 时按名称顺序依次运行全部已注册用例并在用例间自动施加硬件异步复位与汇总报表；传入未注册名称时自动打印可用列表并报错退出。 |
| `+TXN_NUM=<int>` | `100` | `dut_test_mgr` -> `base_test` | 动态控制本次测试发送的有效握手事务总数（支持任意正整数，包括 `1~3` 笔小规模单步调试）。 |
| `+TIMESCALE=<u/p>` | `1ns/1ps` | `dut_logger` | 动态配置仿真日志时间显示单位与精度（如 `1ns/1ps`、`1us/1ns`），由 `dut_logger::init_timeformat()` 解析并调用 `$timeformat(...)` 格式化全局 `%0t` 时间戳打印。 |
| `+TIMEOUT=<ns>` | `1000000` (`1ms`) | `tb_top` | Watchdog 仿真超时时间（单位固定为 `ns`，直接传入数值即可），超期未结束自动报错并触发 `$fatal(1, ...)` 退出。 |
| `+BYPASS_SCB` | 关闭 | `dut_scb` / `tb_top` | 旁路计分板比对检查，用于未编写 RM 算法时的零改码首跑；结束横幅明确标注 `PASS (BYPASS_SCB UNCHECKED)` 以区分正式校验。 |
| `+VERBOSITY=<lvl>` | `INFO` | `dut_logger` | 日志打印级别过滤，支持 `DEBUG`、`INFO`、`WARN`、`ERROR`、`FATAL`。 |
| `+MAX_ERR=<int>` | `20` | `dut_logger` | 最大允许 `ERROR` 数量阈值，达到该阈值立即触发 `FATAL` 熔断退出。 |

---

## 三、生成工程目录结构与全文件职责详解

脚本执行后，输出目录严格划分为 `rtl/`、`sim/`、`tb/` 三个一级目录，共计 **21 个文件**：

```text
ut_<top_module>/
├── ut_gui_config.json               # [GUI配置] 仅在使用 --gui 时自动生成/维护，持久化 DUT 元数据与界面配置
├── rtl/
│   └── rtl.f                        # [编译列表] DUT RTL 源文件绝对路径列表
├── sim/
│   └── Makefile                     # [构建脚本] 预置合见工软 UVS + UVD 编译/仿真/回归/波形/覆盖率规则
└── tb/
    ├── tb.f                         # [编译列表] TB 顶层编译单元列表（严禁重复列出已 include 的类文件）
    ├── tb_top.sv                    # [仿真顶层] 时钟/复位驱动、接口/DUT 例化、Watchdog、委托调度（SVA 绑定默认注释）
    ├── env/
    │   ├── dut_if.sv                # [硬件接口] 0ns 复位硬件门控、inout 三态、drv_cb(#0)/mon_cb(#1step)
    │   ├── dut_pkg.sv               # [中心包]   唯一参数真源、SVA 错误计数、DPI-C 预留、统一 `include
    │   ├── dut_logger.sv            # [日志中心] 五级日志过滤、+TIMESCALE 时间格式化、惰性 `DUT_LOG_DBG 宏、错误熔断
    │   ├── dut_txn.sv               # [事务对象] rand 输入字段、beat_valid 标志、check_<port> 掩码（默认 0）、channel 通道键
    │   ├── dut_protocol.sv          # [协议收口] ★ 集中配置声明式指令表、包首/握手判定与控制位默认值
    │   ├── dut_driver.sv            # [总线驱动] 闭环数据驱动线程
    │   ├── dut_stim_lib.sv          # [激励库]   基类（带进程隔离防误杀）及随机、定向、边界、翻转 4 类激励
    │   ├── dut_monitor.sv           # [总线监听] 无竞争采样、按 kind 输出位置化窗口、多 RM 内联扇出与 0ps 同步事件
    │   ├── dut_rm.sv                # [参考模型] ★ 虚基类（填黄金算法并置 check_<port>=1）及 0拍组合、N拍流水线、K拍多周期 3 套模板
    │   ├── dut_scb.sv               # [计分板]   按 channel 分桶比对、0 事务/0 启用字段防假 PASS、十六进制差异报表
    │   ├── dut_cov.sv               # [覆盖率]   cg_in/cg_out 解耦采样、标量翻转、有符号正负极值及数组分类
    │   └── dut_env.sv               # [环境容器] 组件例化连接、SVA 错误汇总、异步复位全局广播与恢复
    ├── sva/
    │   ├── dut_sva.sv               # [断言模块] 输出去 X/Z 检查（接入全局 g_sva_err_cnt 参与 FAIL 判定）
    │   └── dut_sva_bind.sv          # [断言绑定] bind 封装模块（在 tb_top 中取消注释即可单 -top tb_top 激活）
    └── tests/
        ├── base_test.sv             # [测试基类] 标准生命周期管理、customize_txn 钩子与自适应排空等待 (wait_drain)
        ├── dut_test_mgr.sv          # [用例管家] 自注册宏 `DUT_REGISTER_TEST 与 +TC=<name|all> 隔离调度
        └── tc_sanity.sv             # [基础用例] 默认冒烟测试（组合运行定向、边界、翻转与随机激励）
```

> [!IMPORTANT]
> **`tb.f` 防重复编译原则**：所有位于 `tb/env/`（除 `dut_if.sv`、`dut_pkg.sv` 外）和 `tb/tests/` 下的 class 文件，均已通过 `dut_pkg.sv` 集中 `` `include ``。因此在 `tb/tb.f` 中只配置 `+incdir+../tb/env` 与 `+incdir+../tb/tests` 搜索路径，并严格按 **`dut_if.sv` -> `dut_pkg.sv` -> `dut_sva.sv` -> `dut_sva_bind.sv` -> `tb_top.sv`** 五个顶层编译单元顺序编译，切勿将单个 class 文件重复加入 `tb.f`。

### 各核心模块职责速查表

| 文件路径 | 核心类 / 模块 | 是否通常需用户修改 | 关键作用说明 |
| :--- | :--- | :---: | :--- |
| `rtl/rtl.f` | — | 按需（多文件时） | 默认包含顶层 DUT 文件路径；若 DUT 含有子模块或外部 RTL package，按依赖顺序加在前面。 |
| `sim/Makefile` | — | 按需 | 预置合见工软 **UVS + UVD** 完整构建脚本（`all`/`comp`/`sim`/`run`/`regress`/`gui`/`cov_gui`/`clean`），按需配置 `INC_DIRS`、`DEFINES`、`DPI_SRCS` 及环境变量（如 `UNICORE_GIT_ROOT`）。 |
| `tb/tb_top.sv` | `module tb_top` | 按需（启 SVA 时） | 产生时钟与上电异步复位，连接 `dut_if` 与 `u_dut`（参数直接导入自 `dut_pkg` 唯一真源）；`dut_sva_bind u_dut_sva_bind();` 默认已注释，需启用 SVA 断言时取消注释。 |
| `tb/env/dut_if.sv` | `interface dut_if` | 无需修改 | 承载全部端口信号、0ns 异步复位门控、`drv_cb`（只写）/`mon_cb`（只读）及 `mon_step_ev` 0ps 同步事件。 |
| `tb/env/dut_pkg.sv` | `package dut_pkg` | 改参数/加TC时 | **DUT 参数唯一真源**；维护 `g_sva_err_cnt` SVA 失败计数器；预留 DPI-C 接口并集中管理 `` `include ``。 |
| `tb/env/dut_logger.sv` | `class dut_logger` | 无需修改 | 分级日志过滤、`+TIMESCALE` 全局时间戳格式化（`$timeformat`）、错误数熔断及惰性求值宏 `` `DUT_LOG_DBG ``。 |
| `tb/env/dut_txn.sv` | `class dut_txn` | 按需加业务约束 | 封装单笔激励与响应快照，含递增 `txn_id`、`channel` 多通道键、`beat_valid` 标志、非随机 `idle_cycles` 与 `check_<port>` 比对掩码（默认 `1'b0`）。 |
| `tb/env/dut_protocol.sv` | `class dut_protocol` | **必改（填协议）** | **协议唯一收口处**：声明式指令表（name/N/out_lat 延迟列表，一行一条指令）、各指令包首判定 `is_kind_head`（默认 `1'b0`）、输入有效握手判定 `is_in_handshake`，以及可选的 `apply_ctrl_defaults` 与 `is_out_handshake`。 |
| `tb/env/dut_driver.sv` | `class dut_driver` | 无需修改 | 委托 `dut_protocol` 执行闭环数据驱动。 |
| `tb/env/dut_stim_lib.sv` | `dut_stim_base` 等 5 类 | 按需扩展 | 内置 `disable fork` 守卫进程隔离，提供随机/定向/边界/翻转 4 类激励，自动调用 `base_test::customize_txn`（默认回落 `dut_protocol::apply_ctrl_defaults`）规整控制位。 |
| `tb/env/dut_monitor.sv` | `class dut_monitor` | 额外通道时扩展 | 委托 `dut_protocol` 无竞争采样输入/输出，维护按 kind 的输出位置化窗口（`out_lat` 延迟列表逐拍倒计数）、多 RM 内联扇出与 `monitor_extra_channels()` 钩子。 |
| `tb/env/dut_rm.sv` | `dut_rm_base` 等 4 类 | **必改（填算法）** | 提供 0 拍组合、N 拍流水线、K 拍 per-kind 并行窗口聚合三套骨架（`dut_rm_pipe` 与 `dut_rm_multicycle` 均按指令表 `out_lat` 逐拍倒计数发射、0ps `mon_step_ev` 同步、复位清空在途队列，多包首重叠与背靠背交错均严格对齐），用户实现 `calc_expected()` / `calc_pipe_expected()`（1 进多出）/ `calc_multicycle()` 并置位需校验输出的 `exp_txn.check_<port> = 1'b1;`；kind→RM 对应在 TC 中用 `env.add_rm()` 一行声明。 |
| `tb/env/dut_scb.sv` | `class dut_scb` | 无需修改 | 按 `txn.channel`（默认 `"default"`）分通道维护 `exp_q` 与 `act_q` 进行独立比对、复位清队、0 事务 / 0 启用 `check_<port>` 字段防假 PASS、结束时残留 `MISSING` / `UNEXPECTED` 事务检查及十六进制差异打印；多通道时额外打印每通道统计。 |
| `tb/env/dut_cov.sv` | `class dut_cov` | 按需加 `cross` | 拆分为 `cg_in`（输入握手采样）与 `cg_out`（输出握手采样），自动采集标量翻转、多比特范围/极值及数组分类覆盖率。 |
| `tb/env/dut_env.sv` | `class dut_env` | 无需修改 | 组装环境（`drv_req_mbx` 深度 1）、提供唯一 RM 挂载 API `add_rm(rm, kinds)`（TC 未挂载任何 RM 时 `connect()` 自动兜底挂载默认 `dut_rm_comb` 并打印 WARN），监控 `vif.wait_reset_assert()` 实现仿真中途异步复位自动清理与无缝重启，并汇总 SVA 错误。 |
| `tb/sva/dut_sva*.sv` | `module dut_sva` | 按需加协议断言 | 自动断言复位释放后所有标量/向量输出无 `X/Z` 未知态，并通过 `bind` 挂载。 |
| `tb/tests/dut_test_mgr.sv` | `class dut_test_mgr` | 无需修改 | 维护 `static dut_test_creator registry[string]`，解析 `+TC=` 与 `+TXN_NUM=` 动态构造用例。 |
| `tb/tests/base_test.sv` | `class base_test` | 无需修改 | 串联 `build -> connect -> env.run -> wait_reset_release -> run_stim -> wait_drain -> env.stop_and_wait -> check_and_report`；`wait_drain` 在 scb 队列空且 monitor 无在途输出窗口连续 8 拍后结束（上限 `drain_cycles = 1024` 拍）。 |
| `tb/tests/tc_*.sv` | `tc_sanity` | **常改 / 新增用例** | 具体测试场景定义：选择匹配的 RM 子类、编排多阶段激励序列或注入中途复位。 |

---

## 四、激励产生、流转、检测与统计全链路流程图

### 4.1 验证环境全局架构与数据流转图

下图完整展示了从 `tb_top` 启动、用例自注册调度、激励产生、闭环驱动、总线无竞争采样，直至参考模型计算、计分板比对、SVA 监测与覆盖率统计的全模块串联关系：

```mermaid
flowchart TD
    subgraph TOP["仿真顶层与调度层 (tb_top & tests)"]
        TB["tb_top.sv (时钟/上电复位产生 + Watchdog)"]
        MGR["dut_test_mgr (解析 +TC / +TXN_NUM 查找自注册表)"]
        TC["base_test / tc_sanity (编排阶段 & add_rm)"]
        STIM["dut_stim_lib (random / directed / boundary / toggle)"]
    end

    subgraph ENV["核心验证环境容器 (dut_env)"]
        PROTO["dut_protocol (握手/控制位协议唯一收口)"]
        REQ_MBX["drv_req_mbx (有界深度 mailbox 1)"]
        DRV["dut_driver (闭环数据驱动线程)"]
        MON["dut_monitor (逐拍输入采样 + 按 kind out_lat 输出位置化窗口)"]
        RM["dut_rm_base 多态句柄 (comb 0拍 / pipe N拍 / multicycle K拍)"]
        SCB["dut_scb 多通道计分板 (按 channel 分桶比对 + 0事务防假PASS)"]
        COV["dut_cov 功能覆盖率 (cg_in 输入握手 & cg_out 输出握手独立统计)"]
        LOG["dut_logger (五级日志过滤 & 惰性求值宏 & 错误熔断)"]
        RST_W["异步复位守护进程 (广播 on_reset 清空各组件缓存)"]
    end

    subgraph HW["硬件接口与待测设计层 (Interface, DUT & SVA)"]
        VIF["dut_if (drv_cb #0 只写 / mon_cb #1step 只读)"]
        DUT["DUT top_module (待测 RTL 硬件模块)"]
        SVA["dut_sva (tb_top 取消 u_dut_sva_bind 注释后激活 & 错误计入 g_sva_err_cnt)"]
    end

    PROTO -.->|"统一协议规则"| STIM
    PROTO -.->|"统一协议规则"| DRV
    PROTO -.->|"统一协议规则"| MON

    TB -->|"1. run_test"| MGR
    MGR -->|"2. create & configure"| TC
    TC -->|"3. start_stim"| STIM
    STIM -->|"4. req_mbx.put(txn)"| REQ_MBX
    REQ_MBX -->|"5. 取出一笔事务"| DRV
    DRV -.->|"6b. 握手达成触发 item_done_ev (闭环释放激励)"| STIM
    DRV -->|"6a. drv_cb 同步驱动输入"| VIF
    VIF <-->|"端口物理连接"| DUT
    DUT -.->|"bind 无侵入监听"| SVA
    VIF -->|"7. mon_cb #1step 无竞争采样"| MON
    MON -->|"8a. 每拍采样内联扇出至各 RM 输入邮箱"| RM
    MON -->|"8b. 有效输入握手 mon2cov_in_mbx"| COV
    MON -->|"8c. 有效输出握手 mon2scb_mbx"| SCB
    MON -->|"8d. 有效输出握手 mon2cov_out_mbx"| COV
    RM -->|"9. 期望结果 rm2scb_mbx"| SCB
    SCB -->|"10. 比对结果与失配快照"| LOG
    COV -->|"覆盖率汇总报告"| TB
    LOG -->|"全局 PASS / FAIL 汇总"| TB
    VIF -.->|"rst_assert_ev 异步复位触发"| RST_W
    RST_W -.->|"安全停驱 + 队列清零 + 释放后续跑"| ENV
```

### 4.2 单笔事务在“闭环驱动 + 采样比对”下的时序生命周期

为了直观理解**Driver 闭环驱动如何逐笔释放激励发生器**并保证 Monitor / RM / Scoreboard 严格对齐不丢不重，请参考以下时序交互流程：

```mermaid
sequenceDiagram
    autonumber
    participant S as Stimulus (dut_stim_lib)
    participant D as Driver (dut_driver)
    participant IF as Interface / DUT (dut_if + u_dut)
    participant M as Monitor (dut_monitor)
    participant R as RefModel (dut_rm_pipe)
    participant C as Scoreboard & Cov

    S->>D: req_mbx.put(txn#1)，阻塞等待 @(drv.item_done_ev)
    D->>IF: drv_cb 驱动 valid_i <= 1, payload <= txn#1
    Note over D,IF: 第 N 拍上升沿：单拍驱动完成，总线握手成功！
    D-->>S: 触发 -> item_done_ev，释放 Stimulus 生成下一笔 txn#2
    IF->>M: mon_cb (#1step) 采样有效输入握手（is_in_handshake）
    M->>M: is_kind_head 命中 -> 打 channel=kind，并把指令表 out_lat 各项追加进该 kind 输出倒计数队列
    M->>R: RM 输入邮箱.put(in_txn#1)（每拍内联扇出），随后 -> mon_step_ev
    M->>C: mon2cov_in_mbx.put(in_txn#1) -> cg_in.sample()
    R->>R: @(mon_step_ev) 后 calc_expected() / calc_pipe_expected()，按 out_lat 逐拍倒计数

    Note over IF,M: 包首后第 out_lat 拍：Monitor 该 kind 倒计数归零 -> auto_out_fire（可经 is_out_handshake 追加 valid_o 门控）
    IF->>M: mon_cb (#1step) 采样输出拍
    M->>C: mon2scb_mbx.put(act_txn#1, channel=kind)
    R->>C: 同拍倒计数归零 -> rm2scb_mbx.put(exp_txn#1)（携带原始输入快照）
    C->>C: 按 channel 分桶 exp_txn.compare_fields(act_txn)：一致则 match_cnt++，失配则打印十六进制对比表
```

---

## 五、用户定制修改指南与分类实战示例

工具将所有必改钩子高度收敛在 **`tb/env/dut_protocol.sv`** 与 **`tb/env/dut_rm.sv`** 两个文件中，终端生成报告置顶列出全部 **`[MUST-DO 必改项 (5)]`**（仅涉上述 2 个文件），以及 **`[OPTIONAL 可选项 (20)]`**（含 `rtl/rtl.f`、`sim/Makefile`、`tb_top.sv` 等按需扩展位点），底层基础设施文件无需手动修改。

> [!NOTE]
> 本章各小节的代码片段均以一个**假想的典型握手流水线算术模块**（含端口 `valid_i`、`ready_o`、`op_i[1:0]`、`a_i`、`b_i`、`valid_o`、`result_o`、`tag_o`）为例演示定制写法；实际使用时请替换为您待测模块的真实端口名。

### 5.1 上手必改与选改清单（Checklist）

1. **【必改 1/2】在 `tb/env/dut_protocol.sv` 中集中填写协议**（指令表 + 判定/握手钩子，一处修改全局生效）：
   - **声明式指令表 `get_instruction_table(tbl)`**（`[必改]`）：一行一条指令（`name` / `in_beats` 拼包窗口拍数 N / `out_lat` **每输出拍延迟列表**——列表长度即单指令输出拍数 B，第 b 个元素 = 包首 → 该 ACT 输出拍的延迟拍数，**允许间距不等**，如 `'{2, 5}` 表示两个输出拍分别在包首后 2、5 拍），一张表集中全部数值维度；Monitor 依据 `out_lat` 列表对每个输出拍独立倒计数做**输出侧位置化窗口追踪**（输出拍上没有信号能指示归属，唯一信息是位置）；
   - **`is_kind_head(kind, beat)`**（`[必改]`）：各指令按自己的 vld 端口判定包首（**当前默认返回 `1'b0`**，无论单指令还是多指令都必须填写，否则 Monitor 不会触发输出位置窗口采样）；
   - **`is_in_handshake(vif)`**（`[必改]`）：输入有效握手判定（遵循 **`drv_cb` 只写、`mon_cb` 只读**），若有输入有效/握手信号，请在默认的 `(vif.mon_cb.ut_slot_active === 1'b1)` 后以 `&&` 追加；
   - 【可选】`apply_ctrl_defaults(txn)`：固定 `valid`/`en`/`ready` 等全局控制信号默认工作电平（该函数作为 `base_test::customize_txn()` 的默认实现，也可在各用例中按需覆写 `customize_txn()`）；
   - 【可选】`is_out_handshake(vif, auto_out_fire)`：默认 `return auto_out_fire;` 已由指令表 `out_lat` 自动推导，仅当 DUT 有物理 `valid_o` 且需额外门控时改为 `return auto_out_fire && (vif.mon_cb.valid_o === 1'b1);`；
   - 【可选】**kind→RM 对应**在 TC 的 `build()` 中一行声明：`env.add_rm(rm, '{"A"})`（kinds 空名单 = 全消费，详见 5.4），无需再重写 `accepts_*` 过滤钩子。
2. **【必改 2/2】在 `tb/env/dut_rm.sv`（或各用例自定义 RM 子类）中补充黄金参考算法**：
   - 单拍单输出（`dut_rm_comb` / `dut_rm_pipe`）实现 `calc_expected()`（`[必改]`）；单拍多输出（`dut_rm_pipe` 且指令表 `out_lat` 含多个延迟）可重写 `calc_pipe_expected(in_txn, out_beat_idx, exp_txn)` 按输出拍序号分别计算；多拍拼包/多输出指令（`dut_rm_multicycle`）实现 `calc_multicycle()`（`[必改-多拍]`）；
   - **务必显式开启输出比对掩码**：`dut_txn` 中所有 `bit check_<port>` 默认值为 **`1'b0`**（不比对），对需要计分板校验的输出端口必须显式置位 **`exp_txn.check_<port> = 1'b1;`**，否则计分板将报 `0 enabled check_<port> fields` 错误以防漏检；
   - **关于 `dut_rm_comb` 与 `dut_rm_pipe` 的选择提示**：由于 `dut_scb` 按通道 FIFO 顺序比对，对于**单输入单输出且按序输出（In-Order）**的固定延迟流水线，直接使用 `dut_rm_comb` 也可兼容；若需按指令表 `out_lat` 周期精确延迟发射，或存在**单拍输入对应多拍输出**（`calc_pipe_expected`），则选用 `dut_rm_pipe #(N)`。
3. **【可选】按需扩展**：补充 `dut_txn.sv` 业务数据约束、`dut_pkg.sv` 参数与用例 include、`tb/tests/tc_*.sv` 自定义用例与父类继承、`rtl/rtl.f` 子模块列表、`sim/Makefile` 环境变量与编译选项、取消 `tb_top.sv` 中 `dut_sva_bind` 注释以启用 SVA 断言、`dut_cov.sv` 交叉覆盖率（`cross`）以及 `dut_monitor.sv` 中 `monitor_extra_channels()` 额外输出通道采样。

---

### 5.2 `tb/env/dut_protocol.sv`：协议适配与指令表定制（必改）

`dut_protocol.sv` 是整套环境**唯一的协议收口文件**，Driver、Monitor、RM 与 Stimulus 均统一委托其中的 5 个静态钩子工作（**重要约定**：`vif.drv_cb` 只写，`vif.mon_cb` 只读）。

| 钩子函数 | 是否必改 | 作用说明 |
| :--- | :---: | :--- |
| `get_instruction_table(tbl)` | **必改** | 声明式配置全部指令的 `{name, in_beats, out_lat}`（`name` 同时作为 SCB 比对通道名；`out_lat` 列表长度即单指令输出拍数，支持多输出不同延迟如 `'{2, 5}`）。 |
| `is_kind_head(kind, beat)` | **必改** | 判定当前拍是否为某类指令的包首拍；**模板默认返回 `1'b0`**，不填则 Monitor 不会触发输出位置化窗口采样。 |
| `is_in_handshake(vif)` | **必改** | 判定有效输入握手拍；必须在默认 `(vif.mon_cb.ut_slot_active === 1'b1)` 后用 `&&` 追加 `valid_i`/`ready_o` 条件。 |
| `apply_ctrl_defaults(txn)` | 可选 | 设置全局输入控制信号（如 `valid_i`、`out_ready_i`）默认工作电平，作用于全部激励（也可在具体 TC 中通过 `customize_txn()` 覆盖）。 |
| `is_out_handshake(vif, auto_out_fire)` | 可选 | 默认 `return auto_out_fire;`（由 `out_lat` 自动推导）；若 DUT 带物理 `valid_o` 且需额外门控时再追加 `&& (vif.mon_cb.valid_o === 1'b1)`。 |

**典型定制完整示例**（涵盖单拍单输出、单拍多不同延迟输出、多拍拼包三类指令）：

```systemverilog
// 位于 tb/env/dut_protocol.sv
// 1) 声明式指令表：name / 输入拍数 N / 各输出拍相对包首的延迟列表 out_lat（建议升序）
static function void get_instruction_table(ref instr_cfg_t tbl[$]);
    tbl = '{
        // name          in_beats  out_lat
        '{"COMB_ADD",    1,        '{0}},      // 当拍组合输出
        '{"PIPE_SPLIT",  1,        '{2, 5}},   // 单拍输入，包首后第 2 拍出 fast_o、第 5 拍出 slow_o
        '{"PKT_SUM",     3,        '{3}}       // 3 拍拼包输入，包首后第 3 拍输出 1 拍
    };
endfunction

// 2) 各指令包首判定（直接通过 beat.<输入端口> 判定；同拍允许多个 kind 同时成立）
static function bit is_kind_head(string kind, dut_txn beat);
    case (kind)
        "COMB_ADD":   return (beat.valid_i === 1'b1 && beat.op_i == 2'd0);
        "PIPE_SPLIT": return (beat.valid_i === 1'b1 && beat.op_i == 2'd1);
        "PKT_SUM":    return (beat.pkt_vld_i === 1'b1);
        default:      return 1'b0;
    endcase
endfunction

// 3) 全局控制信号默认工作态（可选，避免随机激励把 ready/en 随到 0 导致长时间不工作）
static function void apply_ctrl_defaults(dut_txn txn);
    txn.valid_i     = 1'b1;
    txn.out_ready_i = 1'b1;
endfunction

// 4) 输入侧有效握手判定（必须保留 ut_slot_active 硬件复位门控）
static function bit is_in_handshake(dut_vif_t vif);
    return (vif.mon_cb.ut_slot_active === 1'b1)
        && (vif.mon_cb.valid_i === 1'b1)
        && (vif.mon_cb.ready_o === 1'b1);
endfunction

// 5) 输出侧有效握手判定（无物理 valid_o 时保持默认 return auto_out_fire 即可）
static function bit is_out_handshake(dut_vif_t vif, bit auto_out_fire);
    return auto_out_fire && (vif.mon_cb.valid_o === 1'b1);
endfunction
```

> [!TIP]
> **单指令模块极简写法**：若模块只有一种固定 2 拍延迟的指令且无区分 `op_i`，只需把 `get_instruction_table` 改为 `'{"default", 1, '{2}}`，并把 `is_kind_head` 改为 `return beat.beat_valid;`（或 `return (beat.valid_i === 1'b1);`）即可。

---

### 5.3 `tb/env/dut_txn.sv` 与激励（Stimulus）定制参考示例

#### 场景 A：为随机激励添加业务约束、动态开关约束与派生/容差比对（修改 `dut_txn.sv`）
`dut_txn.sv` 中最常修改 4 处：
1. **`constraint c_user_custom`**：补充合法输入取值范围、权重分布（`dist`）、蕴含关系（`->`）或位对齐约束（若使用 GUI，托管区块外的复杂手写约束、`soft` 软约束与 `:/` 权重均会完整保留）；
2. **独立命名约束块 + `pre_randomize()`**：按模式或条件通过 `constraint_mode(0/1)` 动态开关某组约束；
3. **`post_randomize()`**：在随机化完成后自动计算校验位（奇偶校验/CRC）或字段联动派生值；
4. **`compare_fields()`**：默认对所有 `check_<port> == 1'b1` 的端口做全比特精确比对（`===`）；若某端口需要按字节掩码或 ±1 容差比对，直接在此微调对应字段逻辑。

```systemverilog
// 位于 tb/env/dut_txn.sv
// 1) 业务随机约束
constraint c_user_custom {
    // 限制操作码仅在合法编码 0~2 内取值，且权重偏向算术运算
    op_i dist { 2'b00 := 40, 2'b01 := 40, 2'b10 := 20 };
    // 防止有符号减法在特定模式下产生非法配置（示例）
    (op_i == 2'b01) -> (a_i >= b_i);
    // 地址 4 字节对齐
    addr_i[1:0] == 2'b00;
}

// 2) 独立可开关的命名约束块（可在 TC 或 pre_randomize 中通过 constraint_mode(0) 关闭）
constraint c_small_range {
    a_i inside {[0:63]};
    b_i inside {[0:63]};
}

function void pre_randomize();
    // 示例：按需动态开关指定约束块
    // if (op_i == 2'b10) c_small_range.constraint_mode(0);
endfunction

// 3) 随机化后计算派生字段
function void post_randomize();
    timestamp = $realtime;
    // 示例：随机化完成后自动根据数据计算奇偶校验位（若存在 parity_i 端口）
    // parity_i = ^a_i;
endfunction

// 4) 可选：自定义掩码/容差比对（仅当默认精确 === 比对不满足需求时修改）
virtual function bit compare_fields(dut_txn rhs, output int unsigned checked_cnt);
    bit all_match = 1'b1;
    checked_cnt   = 0;
    if (rhs == null) return 1'b0;
    if (this.check_result_o) begin
        checked_cnt++;
        // 示例：忽略低 2 bit（掩码比对）或允许 ±1 舍入误差
        if ((this.result_o & 16'hFFFC) !== (rhs.result_o & 16'hFFFC)) all_match = 1'b0;
    end
    return all_match;
endfunction
```

#### 场景 B：定制先写配置表、再发定向数据向量的激励（扩展 `directed_stim`）
可以在测试用例文件或 `dut_stim_lib.sv` 中继承 `directed_stim`，按节拍序号 `step_idx` 精确控制每一笔事务：

```systemverilog
class alu_op_sweep_stim extends directed_stim;
    function new(string name = "alu_op_sweep_stim");
        super.new(name);
    endfunction

    virtual function dut_txn create_txn(int unsigned step_idx);
        dut_txn txn = super.create_txn(step_idx);
        txn.valid_i     = 1'b1;
        txn.op_i        = step_idx[1:0];          // 循环遍历 4 种操作码 00 -> 01 -> 10 -> 11
        txn.a_i         = (step_idx + 1) * 16'sd10;
        txn.b_i         = 16'sd5;
        txn.idle_cycles = (step_idx % 4 == 3) ? 2 : 0; // 每 4 笔插入 2 拍空闲气泡
        return txn;
    endfunction
endclass
```

#### 场景 C：组合极值边界、翻转 Walking-1 与随机激励 + 中途异步复位（在 `tc_*.sv` 中编排）
在 `run_stim()` 中可将多种激励器串联运行，并在两段流量之间直接调用 `vif.apply_async_reset()` 验证硬件复位清理能力：

```systemverilog
virtual task run_stim();
    boundary_stim bnd_s = new("bnd_s");      // 覆盖全0、全1、1、Max-1、MSB 极值
    toggle_stim   tog_s = new("tog_s");      // Walking-1 / Walking-0 快速拉满 Toggle 覆盖率
    random_stim   rnd_s = new("rnd_s");      // 约束随机激励

    // 阶段 1：极值与翻转测试（各发 50 笔）
    start_stim(bnd_s, 50);
    start_stim(tog_s, 50);

    // 阶段 2：在活跃流量中途注入持续 25ns 的异步复位，验证状态机与流水线清零
    log.info(name, "Injecting mid-simulation async reset...");
    vif.apply_async_reset(25);
    vif.wait_reset_release();

    // 阶段 3：复位释放后无缝继续运行随机激励测试（数量由 +TXN_NUM 决定）
    start_stim(rnd_s, txn_num);
endtask
```

#### 场景 D：按 TC 用例定制每笔 txn 的控制信号（重写 `customize_txn`）
激励库在每笔 `create_txn()`（即 randomize 及 directed/boundary/toggle 赋值体完成）之后，都会回调所属 TC 的 `base_test::customize_txn()`。默认实现仅调用 `dut_protocol::apply_ctrl_defaults()`；不同 TC 需要不同控制信号配置时，直接在 TC 中重写：

```systemverilog
// 位于 tb/tests/tc_my_case.sv
class tc_my_case extends base_test;
    `DUT_REGISTER_TEST(tc_my_case)

    // ... build() / run_stim() 略 ...

    // 本用例专属控制信号定制：先保留协议默认规整，再叠加用例级覆盖
    virtual function void customize_txn(dut_txn txn);
        dut_protocol::apply_ctrl_defaults(txn); // 建议先执行默认规整（继承自定义父类时改为 super.customize_txn(txn)）
        txn.valid_i = 1'b1;                     // 本用例强制 valid 拉高
        txn.op_i    = 2'b01;                    // 本用例仅测减法
    endfunction
endclass
```

> [!NOTE]
> `customize_txn` 的调用链由 `base_test::start_stim()` 自动完成绑定（`stim.parent_tc = this`），无需手动连接。若激励类未经 `start_stim()` 启动（例如独立调用 `start()`），则回退为直接调用 `dut_protocol::apply_ctrl_defaults()`。

---

### 5.4 `tb/env/dut_rm.sv`：不同类型参考模型（Reference Model）定制（必改）

`dut_rm.sv` 原生内置了 3 套经典检测模板，测试用例在 `build()` 中通过**唯一挂载 API** `env.add_rm(rm, kinds)` 挂载（`kinds` 为该 RM 认领的指令类型名单，空名单 `'{}` = 未声明 = 消费全部 kind，适用于单 RM 场景）。

> [!NOTE]
> **单用例多 RM 并行挂载**：`dut_env` 内部维护 RM 队列，每次 `env.add_rm(rm, kinds)` 追加一个并行 RM（各 RM 拥有独立输入邮箱、共用 `rm2scb_mbx` 通道化比对，输入采样流由 `dut_monitor` 每拍**内联扇出**至全部 RM、且在 `mon_step_ev` 触发前完成，保证 pipe RM 的 0ps 周期同步不受调度竞争破坏）。适用于"当拍组合输出 + 延迟 N 拍输出 + 多拍拼窗输出相互交织"的 DUT：为每种输出语义各挂一个 RM，期望事务以 `channel` 区分通道、计分板分桶独立比对。推荐组合如 `comb + pipe`、`pipe + multicycle`、`comb + multicycle`、`multicycle × N`（不同指令族）；`comb × N` 无意义（互相等价）。多个 kind 的输出窗口同拍激活时 Monitor 打印 WARN 并向各通道全部投递（不裁决，由 scb 分通道比对暴露错误）。

**按指令 kind 划分 RM 职责**（如 A 指令归 `dut_rm_pipe`、B 指令归 `dut_rm_multicycle`）：monitor 会把每条采样扇出给**全部** RM，因此各 RM 通过 **`env.add_rm(rm, kinds)` 一行声明**自己认领的指令（基类内置 `owned_kinds` 名单 + 唯一 `accepts(kind)` 过滤钩子自动按认领名单过滤，默认未声明=全消费，单 RM 用例零感知）：

```systemverilog
// 1) A 指令的 RM：init_exp_from_in(in_txn) 已自动继承包首的 channel="A"，无需手动赋值
class a_pipe_rm #(int LATENCY = 1) extends dut_rm_pipe #(LATENCY);
    virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);
        exp_txn = init_exp_from_in(in_txn);
        exp_txn.result_o       = in_txn.a_data_i + in_txn.a_bias_i; // A 算法
        exp_txn.check_result_o = 1'b1;                             // 开启 result_o 比对
    endfunction
endclass

// 2) B 指令的 RM：3 拍拼包算法（从包首 win[0] 复制，自动携带 channel="B"）
class b_pkt_rm extends dut_rm_multicycle #(3);
    virtual function void calc_multicycle(string kind, const ref dut_txn win[$],
                                          int unsigned out_beat_idx, output dut_txn exp_txn);
        exp_txn = init_exp_from_in(win[0]);
        exp_txn.sum_o       = win[0].b_data_i + win[1].b_data_i + win[2].b_data_i;
        exp_txn.check_sum_o = 1'b1;                                // 开启 sum_o 比对
    endfunction
endclass

// 3) TC 的 build()：一行一条 kind→RM 声明（无需再重写任何 accepts_* 过滤钩子）
virtual function void build();
    a_pipe_rm #(1) a_rm;
    b_pkt_rm      b_rm;
    super.build();
    a_rm = new("a_pipe_rm");
    b_rm = new("b_pkt_rm", 3);
    env.add_rm(a_rm, '{"A"});  // A 指令的期望由 a_rm 计算
    env.add_rm(b_rm, '{"B"});  // B 指令的期望由 b_rm 计算
endfunction
```

> [!IMPORTANT]
> 1. **认领纪律：每个 kind 必须恰好被一个 RM 认领**。双认领 → 同通道期望双份（结束时报 `MISSING DUT outputs`）；零认领 → 该通道缺少期望（结束时报 `UNEXPECTED extra DUT outputs`）——两类错误都会被 scb 自动暴露。
> 2. **一般无需手动给 `exp_txn.channel` 赋值**：Monitor 在采样包首拍时已自动打上 `channel = kind`，RM 中调用 `init_exp_from_in(in_txn)` 或 `init_exp_from_in(win[0])` 会自动复制该 `channel`（且 `dut_rm_pipe` / `dut_rm_multicycle` 发射时也会自动同步 `channel = kind`），天然与 Monitor 输出侧通道同名对齐；仅在通过 `monitor_extra_channels()` 自定义指令表之外的额外通道时，才需要显式指定 `channel`。

#### 检测模式 1：当拍立即检测（0-Cycle 纯组合逻辑模块）
适用于组合译码器、多路仲裁器、桶形移位器等输入当拍即产生有效输出的模块，继承或直接修改 `dut_rm_comb`：

```systemverilog
class my_comb_alu_rm extends dut_rm_comb;
    function new(string name = "my_comb_alu_rm");
        super.new(name);
    endfunction

    virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);
        exp_txn = init_exp_from_in(in_txn); // 自动克隆输入快照与 txn_id
        case (in_txn.op_i)
            2'b00: exp_txn.result_o = in_txn.a_i + in_txn.b_i;
            2'b01: exp_txn.result_o = in_txn.a_i - in_txn.b_i;
            2'b10: exp_txn.result_o = in_txn.a_i & in_txn.b_i;
            default: exp_txn.result_o = in_txn.a_i ^ in_txn.b_i;
        endcase
        exp_txn.check_result_o = 1'b1;      // check_<port> 默认 0，需显式置 1 开启比对
    endfunction
endclass
```

#### 检测模式 2：固定延迟流水线检测（N-Cycle Pipeline，含内部状态复位清零）
适用于 1 拍或多拍流水线模块（如带 1 拍延迟、内部递增标签寄存器 `tag_o` 的流水线算术模块）。`dut_rm_pipe` 在 `mon_step_ev` 边沿按指令表 `out_lat` 延迟列表对在途期望队列 `pending_q` 逐拍倒计数发射（仅当 `out_lat` 为空或为 `'{0}` 且 `LATENCY > 0` 时回落使用构造参数 `LATENCY`）：

```systemverilog
class pipe_alu_rm #(int LATENCY = 1) extends dut_rm_pipe #(LATENCY);
    logic [CNT_W-1:0] ref_tag_cnt = '0; // 模拟 DUT 内部状态计数器

    function new(string name = "pipe_alu_rm");
        super.new(name, LATENCY);
    endfunction

    // 关键：当仿真中途发生异步复位时，同步清零 RM 内部的计数器状态！
    virtual function void on_reset();
        super.on_reset(); // 自动清空 pending_q 在途延迟队列
        ref_tag_cnt = '0;
    endfunction

    virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);
        exp_txn = init_exp_from_in(in_txn);
        ref_tag_cnt = ref_tag_cnt + 1'b1;
        exp_txn.tag_o       = ref_tag_cnt;
        exp_txn.check_tag_o = 1'b1;
        case (in_txn.op_i)
            2'b00: exp_txn.result_o = in_txn.a_i + in_txn.b_i;
            2'b01: exp_txn.result_o = in_txn.a_i - in_txn.b_i;
            2'b10: exp_txn.result_o = in_txn.a_i & in_txn.b_i;
            default: exp_txn.result_o = in_txn.a_i ^ in_txn.b_i;
        endcase
        exp_txn.check_result_o = 1'b1;
    endfunction
endclass
```
然后在测试用例 `build()` 中挂载该 RM：
```systemverilog
virtual function void build();
    pipe_alu_rm #(1) rm_inst = new("pipe_alu_rm_1cyc");
    super.build();
    env.add_rm(rm_inst, '{}); // 空名单 = 该 RM 消费全部 kind
endfunction
```

#### 检测模式 2B：单指令多拍不同延迟输出（`out_beat_idx` 分支 + `check_<port>` 掩码比对）
当**同一个指令**在不同拍产出不同输出端口（例如指令 `"PIPE_SPLIT"` 在包首后第 2 拍输出 `fast_o`、第 5 拍输出 `slow_o`）时，只需 3 步：
1. 在 `dut_protocol::get_instruction_table()` 中把该指令的 `out_lat` 按升序写为 `'{2, 5}`（下标 `0, 1, ...` 即对应 RM 的 `out_beat_idx`；若同一延迟拍同时出多个端口，只需写一个延迟并在同一分支置位多个 `check_*`）；
2. **采样机制**：包首命中时，Monitor 把 `'{2, 5}` 全部追加进 `out_lat_left["PIPE_SPLIT"]` 独立倒计数；第 2 拍与第 5 拍到期时，Monitor 各采一次**整拍所有输出端口快照**并打上 `channel = "PIPE_SPLIT"` 投递计分板；
3. **RM 写法与掩码比对**：RM 在 `calc_pipe_expected`（单拍输入）或 `calc_multicycle`（多拍输入）中按 `out_beat_idx` 分支，**每一拍只赋值并置位该拍有效的 `exp_txn.check_<port> = 1'b1`**；计分板比对时自动忽略未置位的其他端口（第 2 拍只比 `fast_o`、第 5 拍只比 `slow_o`）。

```systemverilog
// 1) 单拍输入 + 多不同延迟输出（in_beats = 1, out_lat = '{2, 5}）-> 继承 dut_rm_pipe 重写 calc_pipe_expected
class split_pipe_rm extends dut_rm_pipe #(5);
    function new(string name = "split_pipe_rm");
        super.new(name, 5);
    endfunction

    virtual function void calc_pipe_expected(dut_txn in_txn, int unsigned out_beat_idx, ref dut_txn exp_txn);
        exp_txn = init_exp_from_in(in_txn); // 全部 check_* 默认清 0
        case (out_beat_idx)
            0: begin // 对应 out_lat[0] = 2（包首后第 2 拍）
                exp_txn.fast_o       = in_txn.a_i + in_txn.b_i;
                exp_txn.check_fast_o = 1'b1; // 本拍仅比对 fast_o，忽略尚未算完的 slow_o
            end
            1: begin // 对应 out_lat[1] = 5（包首后第 5 拍）
                exp_txn.slow_o       = in_txn.a_i * in_txn.b_i;
                exp_txn.check_slow_o = 1'b1; // 本拍仅比对 slow_o，忽略已变化的 fast_o
            end
        endcase
    endfunction
endclass

// 2) 多拍拼包输入 + 多不同延迟输出（in_beats = 3, out_lat = '{2, 5}）-> 继承 dut_rm_multicycle
class split_mc_rm extends dut_rm_multicycle #(3);
    function new(string name = "split_mc_rm");
        super.new(name, 3);
    endfunction

    virtual function void calc_multicycle(string kind, const ref dut_txn win[$],
                                          int unsigned out_beat_idx, output dut_txn exp_txn);
        exp_txn = init_exp_from_in(win[0]);
        case (out_beat_idx)
            0: begin // 对应 out_lat[0] = 2
                exp_txn.fast_o       = win[0].a_i + win[1].a_i;
                exp_txn.check_fast_o = 1'b1;
            end
            1: begin // 对应 out_lat[1] = 5
                exp_txn.slow_o       = win[0].a_i + win[1].a_i + win[2].a_i;
                exp_txn.check_slow_o = 1'b1;
            end
        endcase
    endfunction
endclass
```

> [!NOTE]
> **`dut_rm_pipe` 与 `dut_rm_multicycle` 的多输出逐拍倒计数对齐机制**：
> - **`dut_rm_pipe`**：每收到有效包首拍，按 `out_lat` 列表将各输出拍（`b = 0..B-1`）直接以 `lat_left = out_lat[b]` 压入 `pending_q`，与 Monitor 的 `out_lat_left` **逐拍镜像对齐**。
> - **`dut_rm_multicycle`**：同样内置 `pending_q` 并同步在 `vif.mon_step_ev` 上。当第 `in_beats` 拍凑满窗口时（距包首已过去 `elapsed = in_beats - 1` 拍），RM 计算各输出拍期望并以剩余延迟 `lat_left = out_lat[b] - elapsed`（下限 0）压入 `pending_q` 逐拍倒计数发射。因此即使**同一 5 拍输入窗口内包含多个连续重叠的包首**（如间隔 1 拍连发多笔指令），或 `out_lat` 未按升序填写，只要满足因果条件 **`out_lat[b] >= in_beats - 1`**（每拍输出不早于输入窗口收齐拍），EXP 与 Monitor 的 ACT 均严格在 `head + out_lat[b]` 同拍发射、同通道 FIFO 绝不错位。
> - 若某个设计在输入窗口尚未收齐前就提前产生了早拍输出（即存在 `out_lat[b] < in_beats - 1`），`dut_rm_multicycle` 需等第 `in_beats` 拍凑齐后才能发射该拍期望；此时若并发多笔包首导致跨拍乱序，建议通过 §5.6 的 `monitor_extra_channels()` 或独立 kind 拆分比对通道。

#### 检测模式 3：多拍输入共同计算检测（多指令并行追踪，K 拍累加 / 串转并拼包）
适用于需要连续接收 K 拍输入才输出 1 笔计算结果的模块，基于 `dut_rm_multicycle` 定制；**支持一个 TC 混合多类拼包指令**（如 A 指令 2 拍、B 指令 3 拍，各指令有独立 vld 与数据端口）。

> [!NOTE]
> **采拍与归属机制**：Monitor 每拍都会采样全部端口并投递 RM（仅有效握手拍计 `txn_id`）。关键点：**数据拍本身没有指令标识**——其归属完全由"该指令 vld 拉高后的时间位置"决定。RM 对每类指令 kind 维护独立并行窗口：本拍该 kind 的 vld 有效则开窗（本拍入窗），窗口在途时后续拍无条件作为该 kind 的数据拍入窗（各 kind 各取自己的端口字段，互不干扰），窗口凑满即发射期望事务（`exp_txn.channel = kind`）。同一物理采样拍可同时进入多个 kind 窗口，天然支持交织/重叠：
> - A 的数据拍与 B 的 vld 包首拍同拍 → 该拍既入 A 窗口（数据）又开 B 窗口（vld）；
> - A 的数据拍与 B 的数据拍同拍 → 两窗口各自入窗计算；
> - 同 kind 在上一窗口**未凑满前**（窗口中途）又来新包首 → 该包首拍正常入窗，作为**下一窗口的首拍锚点**保留在窗内（流式滑窗语义，非异常）；
> - **滑窗弹出**：窗口凑满发射期望后**不整窗删除**，而是先 `pop_front` 弹出窗首（本窗已消费的包首拍），随后**持续 `pop_front` 直到窗首是下一个 head 为止**——窗首的 head 即下一窗口的锚点；两 head 之间的数据拍属于刚完成的窗口、随之弹出；若一路弹出至窗空，则等待下一个 vld 重新开窗。
> `dut_rm_comb` / `dut_rm_pipe` 仅消费 `beat_valid==1` 的拍，不受多指令窗口影响。

**单指令场景**（默认）直接继承并实现 `calc_multicycle` 即可：

```systemverilog
class fir_4tap_rm extends dut_rm_multicycle #(4);
    function new(string name = "fir_4tap_rm");
        super.new(name, 4); // 每凑齐 4 拍输入触发一次输出计算
    endfunction

    virtual function void calc_multicycle(string kind, const ref dut_txn win[$],
                                          int unsigned out_beat_idx, output dut_txn exp_txn);
        exp_txn = init_exp_from_in(win[0]); // 从包首拍 win[0] 复制，自动继承包首输入快照与 channel
        exp_txn.result_o = '0;
        foreach (win[i]) begin
            exp_txn.result_o += win[i].a_i; // 4 拍输入累加示例
        end
        exp_txn.check_result_o = 1'b1;
    endfunction
endclass
```

**多指令混合场景**（A：2 拍 / B：3 拍），在 `dut_protocol.sv` 填一张**指令表** + 各指令 vld 包首判定，再在 RM 中按 kind 分支计算：

```systemverilog
// ===== 1) tb/env/dut_protocol.sv：一张指令表（name/N/out_lat 延迟列表）+ 包首判定 =====
static function void get_instruction_table(ref instr_cfg_t tbl[$]);
    tbl = '{
        // name     N   out_lat (每输出拍各自的延迟, 列表长度 = 输出拍数)
        '{"A",     2,  '{1}},      // A: 2 拍拼包, 包首后 1 拍输出 1 拍
        '{"B",     3,  '{2}}       // B: 3 拍拼包, 包首后 2 拍输出 1 拍
    };
endfunction

static function bit is_kind_head(string kind, dut_txn beat); // 各指令看各的 vld 端口
    case (kind)
        "A":    return (beat.a_vld_i === 1'b1);
        "B":    return (beat.b_vld_i === 1'b1);
        default: return beat.beat_valid;
    endcase
endfunction

// ===== 2) tb/env/dut_rm.sv：按 kind 分支实现期望算法 =====
virtual function void calc_multicycle(string kind, const ref dut_txn win[$],
                                      int unsigned out_beat_idx, output dut_txn exp_txn);
    exp_txn = init_exp_from_in(win[0]);
    case (kind)
        "A": begin
            exp_txn.sum_o       = win[0].a_data_i + win[1].a_data_i;               // A：2 拍累加
            exp_txn.check_sum_o = 1'b1;
        end
        "B": begin
            exp_txn.sum_o       = win[0].b_data_i + win[1].b_data_i + win[2].b_data_i; // B：3 拍累加
            exp_txn.check_sum_o = 1'b1;
        end
    endcase
endfunction
```

**重叠拍时序示例**（A 数据拍与 B 包首同拍）：

```text
cycle N  : a_vld=1 (A 开窗, A 窗口=[beatN])          b_vld=0
cycle N+1: a_vld=0  a_data=D1 (A 窗口=[beatN, beatN+1] 凑满 2 拍 -> 发射 EXP_A)
           b_vld=1 (B 开窗, B 窗口=[beatN+1])         <- 同一拍双窗口并行归属！
cycle N+2: b_data=E1 (B 窗口=[beatN+1, beatN+2])
cycle N+3: b_data=E2 (B 窗口凑满 3 拍 -> 发射 EXP_B)
```

**输出侧位置化窗口归属**：输出采样拍上**没有任何信号能指示它属于哪个 kind**，其归属唯一由"输入 vld 包首拍之后的时间位置"决定。Monitor 镜像输入侧窗口思想做输出侧追踪：K 的包首到达 → 指令表 `out_lat` 延迟列表各项**追加**进 K 的共享倒计数队列（多条在途指令的延迟项共存、各自独立倒计时，**背靠背流式安全**）→ 某项归零的拍即该指令的 ACT 输出拍（`channel=K` 投递 scb）。**列表允许间距不等**（`'{2, 5}` = 两输出拍分别在包首后 2、5 拍），延迟 0 表示输出与包首同拍。

```text
输入侧（win_q 拼包窗口）             输出侧（位置化输出窗口，out_lat_A='{1}）
cycle N  : a_vld=1  A 开窗           cycle N+1: A 输出窗口激活 -> out_txn.channel="A"
cycle N+1: A 凑满 -> RM 发射 EXP_A   cycle N+2: B 输出窗口激活 -> out_txn.channel="B"
           b_vld=1  B 开窗           （A/B 窗口可同拍重叠 -> Monitor WARN 并各通道全投递）
cycle N+3: B 凑满 -> RM 发射 EXP_B
```

> [!NOTE]
> 1. **计分板通道比对**：RM 各 kind 发射的期望事务 `channel=kind`（`out_lat` 列表长度 >1 时逐拍发射对应份数），Monitor 采样到的**输入包首拍自动打 `channel=kind`**（经 `init_exp_from_in()` 克隆进 EXP 自动继承，用户无需在 `calc_expected` 手动设置），输出拍经位置化窗口打上同名通道，`dut_scb` 按通道分桶独立 FIFO 比对（A/B 流各自比对互不串扰，全局 0 事务比对时自动判 FAIL 防空跑假 PASS）。
> 2. 单指令路径说明：指令表默认 `{"default", 0, '{0}}`（N=0 跟随 `dut_rm_multicycle` 构造拍数、out_lat=`'{0}` 当拍单拍输出），但 `is_kind_head` 默认返回 `1'b0`——**使用前务必在 `is_kind_head` 中填写包首判定条件**（如 `return beat.beat_valid;` 或 `return (beat.vld_i === 1'b1);`）；无物理 `valid_o` 的流水线模块把表中 `out_lat` 设为 `'{M}` 即可表达延迟 M 拍。
> 3. 变长分片（帧尾触发）可重写 `is_window_complete(kind, latest)`，滑窗模式可重写 `run()` 内窗口关闭逻辑。

#### 检测模式 4：无缝调用 C/C++ DPI-C 黄金算法模型
对于图像编解码、加密哈希或浮点 DSP 模块：
1. 在 `sim/Makefile` 中配置 `DEFINES := USE_DPI_C_MODEL` 并在 `DPI_SRCS` 中添加 `.c`/`.cpp` 源文件（或直接向仿真器传入对应宏定义与 C/C++ 源文件）；
2. 在 `dut_pkg.sv` 中核对 `import "DPI-C" context function ...` 声明；
3. 在 `dut_rm` 的 `calc_expected()` 中直接调用 C 函数：
   ```systemverilog
   `ifdef USE_DPI_C_MODEL
       void'(c_pipe_alu_golden_calc(in_txn.a_i, exp_txn.result_o));
       exp_txn.check_result_o = 1'b1;
   `endif
   ```

---

### 5.5 `tb/env/dut_pkg.sv` 与 `tb/tests/tc_*.sv`：包管理、新增用例与父类继承

#### 1. `tb/env/dut_pkg.sv` 常见修改点
`dut_pkg` 是整套验证环境的**中心包**，常改 4 类内容：
- **修改 DUT 参数值**：`dut_pkg` 是 DUT 参数的**唯一真源**，`tb_top`、`dut_if`、`dut_sva` 均直接导入这里的 `parameter`/`localparam`——修改此处一处即可全局切换测试位宽或深度；
- **导入外部 RTL package**：若自定义 RM 或用例需要用到 RTL 枚举/结构体类型，在包顶部补充 `import <rtl_pkg>::*;`；
- **声明 DPI-C 函数签名**：按 C 侧函数原型更新 `` `ifdef USE_DPI_C_MODEL `` 中的 `import "DPI-C"` 声明；
- **注册新增用例/公共基类 `` `include ``**：按**依赖顺序**（公共父类/自定义 RM 在前、子用例在后）追加 `` `include ``，**切勿重复加入 `tb/tb.f`**。

```systemverilog
// 位于 tb/env/dut_pkg.sv
package dut_pkg;
    // 1) 外部 RTL 包导入
    import my_alu_types_pkg::*;

    // 2) DUT 参数唯一真源（修改此处即同步改变 dut_if、u_dut、dut_sva 例化参数）
    parameter int DATA_W = 32;  // 例如从默认 16 改为 32 做宽位宽回归
    parameter int DEPTH  = 16;

    // ... 中间由工具生成的 typedef / SVA 计数 / DPI-C 声明略 ...

`ifdef USE_DPI_C_MODEL
    import "DPI-C" context function int c_my_alu_golden_calc(
        input  int unsigned in_a,
        input  int unsigned in_b,
        output int unsigned exp_res
    );
`endif

    // 3) 按依赖顺序 include：公共测试基类 / 自定义 RM 必须在子用例之前！
    `include "base_test.sv"
    `include "dut_test_mgr.sv"
    `include "tc_sanity.sv"
    `include "tc_alu_base.sv"       // 自定义公共父类（未注册，仅供继承）
    `include "tc_corner_stress.sv"  // 子用例（使用 `DUT_REGISTER_TEST 注册）
endpackage : dut_pkg
```

#### 2. 完整新增一个独立测试用例（3 步零侵入，无需改 `tb_top` 或 `dut_test_mgr`）
1. 在 `tb/tests/` 下新建 `tc_corner_stress.sv`，继承 `base_test`（或自定义父类），调用一行 `` `DUT_REGISTER_TEST(tc_corner_stress) ``；
2. 在 `tb/env/dut_pkg.sv` 末尾追加一行 `` `include "tc_corner_stress.sv" ``；
3. 编译后直接通过 `make all TC=tc_corner_stress TXN_NUM=1000`（或 `./uvsim +TC=tc_corner_stress +TXN_NUM=1000`）运行。

```systemverilog
// 位于 tb/tests/tc_corner_stress.sv
`ifndef ALU_TC_CORNER_STRESS_SV
`define ALU_TC_CORNER_STRESS_SV

// 1) 本用例专属 RM（也可复用于多个用例，放在公共文件里）
class corner_pipe_rm extends dut_rm_pipe #(2);
    function new(string name = "corner_pipe_rm");
        super.new(name, 2);
    endfunction

    virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);
        exp_txn = init_exp_from_in(in_txn);
        exp_txn.result_o       = in_txn.a_i + in_txn.b_i;
        exp_txn.check_result_o = 1'b1;
    endfunction
endclass

// 2) 测试用例类：必须调用 `DUT_REGISTER_TEST(<类名>) 完成自注册
class tc_corner_stress extends base_test;
    `DUT_REGISTER_TEST(tc_corner_stress)

    function new(string name = "tc_corner_stress");
        super.new(name);
        drain_cycles = 2048; // 可选：超深流水线可按需调大排空等待上限（默认 1024 拍）
    endfunction

    // 挂载本用例使用的 RM
    virtual function void build();
        corner_pipe_rm rm_inst;
        super.build();
        rm_inst = new("corner_pipe_rm");
        env.add_rm(rm_inst, '{"ADD"});
    endfunction

    // 定制本用例每笔 txn 的固定控制信号
    virtual function void customize_txn(dut_txn txn);
        dut_protocol::apply_ctrl_defaults(txn);
        txn.valid_i = 1'b1;
        txn.op_i    = 2'b00;
    endfunction

    // 编排激励阶段（边界 + 翻转 + 中途复位 + 随机）
    virtual task run_stim();
        boundary_stim bnd_s = new("bnd_s");
        toggle_stim   tog_s = new("tog_s");
        random_stim   rnd_s = new("rnd_s");
        start_stim(bnd_s, 50);
        start_stim(tog_s, 50);
        vif.apply_async_reset(25);
        vif.wait_reset_release();
        start_stim(rnd_s, txn_num);
    endtask
endclass : tc_corner_stress

`endif // ALU_TC_CORNER_STRESS_SV
```

#### 3. 多用例共享公共父类（减少重复代码）
当一组用例共用相同的 RM 挂载和基础控制配置、仅在个别控制信号或激励编排上不同时，可抽取未注册的公共父类 `tc_alu_base`（**不加** `` `DUT_REGISTER_TEST ``），子用例继承并覆写差异部分：

```systemverilog
// 位于 tb/tests/tc_alu_base.sv（公共基类，不注册为独立运行用例）
class tc_alu_base extends base_test;
    function new(string name = "tc_alu_base");
        super.new(name);
    endfunction

    virtual function void build();
        pipe_alu_rm #(2) rm_inst = new("pipe_alu_rm");
        super.build();
        env.add_rm(rm_inst, '{"ALU"});
    endfunction

    virtual function void customize_txn(dut_txn txn);
        dut_protocol::apply_ctrl_defaults(txn);
        txn.valid_i = 1'b1;
    endfunction
endclass

// 子用例 1：专注加法，直接复用父类的 build() 与 RM，仅叠加 op_i 覆盖
class tc_alu_add extends tc_alu_base;
    `DUT_REGISTER_TEST(tc_alu_add)
    function new(string name = "tc_alu_add");
        super.new(name);
    endfunction

    virtual function void customize_txn(dut_txn txn);
        super.customize_txn(txn); // 先继承父类的 valid_i=1 等公共设置
        txn.op_i = 2'b00;
    endfunction
endclass

// 子用例 2：专注减法
class tc_alu_sub extends tc_alu_base;
    `DUT_REGISTER_TEST(tc_alu_sub)
    function new(string name = "tc_alu_sub");
        super.new(name);
    endfunction

    virtual function void customize_txn(dut_txn txn);
        super.customize_txn(txn);
        txn.op_i = 2'b01;
    endfunction
endclass
```

---

### 5.6 其他常改文件速查（`rtl.f`、`Makefile`、`dut_monitor`、`dut_cov`、`tb_top` & `dut_sva`）

#### 1. `rtl/rtl.f`：补充外部 Package、子模块 RTL 与宏定义
当顶层 DUT 依赖其他 package、头文件或子模块时，**必须按编译依赖顺序把被依赖文件放在顶层 DUT 之前**：

```text
// 位于 rtl/rtl.f
+incdir+/proj/rtl/include
+define+SYNTHESIS
/proj/rtl/pkg/my_common_pkg.sv
/proj/rtl/sub/sub_adder.sv
/proj/rtl/top/my_alu.sv
```

#### 2. `sim/Makefile`：编译宏、回归配置、DPI-C 与环境变量
常用调整项集中在 `sim/Makefile` 顶部第 1–6 节：

```makefile
# 位于 sim/Makefile
TC             ?= tc_sanity
SEED           ?= 123456
TXN_NUM        ?= 200

# 批量回归用例列表与种子列表（make regress）
REGRESS_TCS    := tc_sanity tc_corner_stress tc_alu_add tc_alu_sub
REGRESS_SEEDS  := 101 102 103 104 105

# 额外头文件目录、编译宏与 DPI-C 源文件
INC_DIRS       := ../rtl/include
DEFINES        ?= USE_DPI_C_MODEL
DPI_SRCS       := ../tb/dpi/golden_model.c

# 按项目环境补充的环境变量
export UNICORE_GIT_ROOT := /path/to/unicore_repo
```

#### 3. `tb/env/dut_monitor.sv`：为独立 `valid_o` 的异构输出通道增加采样（`monitor_extra_channels`）
当模块存在独立于指令表位置窗口之外的异步/乱序输出通道（带独立 `err_vld_o` 等握手信号）时，在 `dut_monitor.sv` 中覆写 `monitor_extra_channels()` 并赋予独立 `channel`；RM 侧可克隆一份独立的 `err_exp` 设同名 `channel` 直接投递至 `exp_mbx`（或挂载独立 `dut_rm_comb` 子类），由 `dut_scb` 自动分桶比对（注意：仅此自定义额外通道场景才需要手动设置 `channel`，常规指令表通道均自动继承包首 `kind`）：

```systemverilog
// 位于 tb/env/dut_monitor.sv
virtual task monitor_extra_channels();
    dut_txn err_txn;
    forever begin
        @(vif.mon_cb);
        if (vif.is_reset_active() || (vif.mon_cb.ut_enabled !== 1'b1)) continue;
        if (vif.mon_cb.err_vld_o === 1'b1) begin
            err_txn           = new();
            err_txn.timestamp = $realtime;
            sample_outputs(err_txn);
            err_txn.channel   = "ERR_CH"; // 与 RM 侧投递的额外通道期望保持同名
            if (mon2scb_mbx != null) mon2scb_mbx.put(err_txn);
        end
    end
endtask
```

#### 4. `tb/env/dut_cov.sv`：补充交叉覆盖率（`cross`）
`dut_cov.sv` 已为所有输入/输出端口自动生成 `cp_<port>` 与 `cp_<port>_corner` 覆盖点，日常只需在 `cg_in` 或 `cg_out` 中补充业务关键的 `cross`：

```systemverilog
// 位于 tb/env/dut_cov.sv -> covergroup cg_in 内
cx_op_a_corner: cross cp_op_i, cp_a_i_corner;
cx_op_b_corner: cross cp_op_i, cp_b_i_corner;
```

#### 5. `tb/tb_top.sv` 与 `tb/sva/dut_sva.sv`：时钟复位调整与 SVA 断言启用/定制
1. **在 `tb/tb_top.sv` 中**：按需修改时钟周期/复位脉宽，或取消 `dut_sva_bind` 注释以激活 SVA 断言：
   ```systemverilog
   // 位于 tb/tb_top.sv
   parameter real CLK_PERIOD_NS      = 5.0;  // 调整为 200MHz（默认 10.0ns = 100MHz）
   parameter int  INIT_RST_HOLD_NS   = 50;   // 上电复位保持 50ns

   // 取消下方注释即可通过单顶层 -top tb_top 激活全部 SVA 断言
   dut_sva_bind u_dut_sva_bind();
   ```
2. **在 `tb/sva/dut_sva.sv` 中**：若某数据输出仅在 `valid_o` 有效时才保证非 `X/Z`，给自动生成的去 `X/Z` 断言加上前置蕴含条件，并用 `report_sva_error()` 上报自定义协议违规（自动计入 `g_sva_err_cnt` 参与最终 PASS/FAIL 判定）：
   ```systemverilog
   // 位于 tb/sva/dut_sva.sv
   // 1) 为数据输出去 X/Z 断言加上 valid_o 门控（避免无效拍误报 X）
   a_no_xz_result_o: assert property (
       @(posedge clk) disable iff (!rst_n)
       (valid_o === 1'b1) |-> !$isunknown(result_o)
   ) else report_sva_error("a_no_xz_result_o", $sformatf("Output 'result_o' is X/Z at %0t", $time));

   // 2) 自定义时序协议断言：输入握手后 2 拍内必须拉高 valid_o
   property p_req_rsp_lat;
       @(posedge clk) disable iff (!rst_n)
       (valid_i && ready_o) |-> ##2 valid_o;
   endproperty
   a_req_rsp_lat: assert property (p_req_rsp_lat)
       else report_sva_error("a_req_rsp_lat", $sformatf("valid_o latency violation at %0t", $time));
   ```

---

## 六、图形界面（GUI）使用指南

`gen_sv_ut` 内置了一套纯 Python 标准库 `tkinter` 实现的图形界面（位于 `gui/` 目录，零第三方依赖），用于可视化查看 DUT 信息、配置协议与激励约束、创建与编辑测试用例、一键受控回写代码，以及直接调用 `sim/Makefile` 完成编译仿真与波形查看。

### 6.1 启动方式

```bash
# 方式 1：生成 UT 环境后自动弹出 GUI
python3 gen_sv_ut.py -f ./rtl/delay1.v -m delay1 -o ./ut_delay1 --gui

# 方式 2：不重新生成环境，直接打开已有 UT 目录的 GUI（自动加载 ut_gui_config.json）
python3 gen_sv_ut.py -o ./ut_delay1 --gui
```

> [!NOTE]
> * 仅传 `-o <dir> --gui`（省略 `-f` / `-m`）时，脚本会检查 `<dir>` 及 `<dir>/ut_gui_config.json` 是否存在且含有效 `dut` 元数据，否则报错退出；若省略 `-f/-m` 同时未传 `-o` 亦会直接报错。
> * GUI 启动时会自动探测并配置中文字体（覆盖 Windows、macOS、Linux fontconfig 及 X11 核心字体，支持 `fc-list` 兜底，并为代码编辑区单独选择等宽字体），统一应用至全部基础与自定义 `ttk` 控件样式；装饰符号开关 `USE_UNICODE_SYMBOLS` 默认关闭，采用纯文本/ASCII 显示。

### 6.2 界面分区与功能详解

GUI（最小窗口 `1060×620`）从上至下分为固定顶部的 **UT 工程信息栏**、**中部上下滚动配置区**（位于 `UT 工程` 行以下、`生成代码` 行以上，内容超出可视高度时自动显示纵向滚动条并支持鼠标滚轮滚动；新增表项时窗口在屏幕高度上限内平滑适配并自动滚入视图，与底部之间可通过纵向分隔条自由调节高度）以及固定底部的 **操作栏卡片与可拖拽双输出面板**：

1. **UT 工程顶栏与端口/参数信息区**：
   - 顶栏固定于窗口最上方（不随下方配置区滚动），只读回显当前 UT 工程路径与顶层 `Module` 名称，右侧并排放置 **`编辑 rtl/rtl.f`** 与 **`编辑 sim/Makefile`** 按钮；
   - 紧接其下（位于可滚动配置区首张卡片内）并排展示从 DUT 自动解析得到的 **参数**（名称左对齐 + 默认值右对齐）、**输入端口**（名称左对齐 + 位宽右对齐）、**输出端口**（名称左对齐 + 位宽右对齐，含非 `input` 端口如 `inout`）；信息框会完整展示 `clk`/`rst` 端口（而下方激励/自定义信号下拉框自动剔除 `clk`/`rst`）；
   - 每个信息框标题栏带条目数徽标，超过 10 项自动出现纵向滚动条（并标注 `可滚动`）且滚轮优先滚动框内列表，未超出 10 项时滚轮自动透传至外层配置区；始终支持横向滚动；框内完全只读，支持 `Ctrl+A` 全选、`Ctrl+C` 复制选中内容，以及右键菜单 **`复制选中 (无选中则复制全部)`**。
2. **文件快速编辑（`编辑 rtl/rtl.f` / `编辑 sim/Makefile`）**：
   - 点击按钮以**非模态**二级弹窗打开对应文件（弹窗打开时仍可自由切换回主窗口选择和复制信号名；重复点击已打开的弹窗会将其置顶而非重复创建）；
   - 编辑器支持撤销、双向滚动条及顶部 `保存并关闭` 按钮，关闭弹窗时自动检查内容（以 LF 换行符比对），仅在内容确有改动时回写原文件（无改动则记录“无修改”）；
   - 内置防抖（60ms）实时语法高亮（仅着前景色，不影响中文字体）并在顶栏显示当前语言徽标：`rtl/rtl.f`（`Filelist`）高亮注释、字符串、编译开关/plusargs、环境变量与常见后缀源文件路径；`sim/Makefile`（`Makefile`）高亮注释、字符串、指令/伪目标、`export`/`override`、目标名、变量赋值与引用（含自动变量 `$@`/`$<` 等）、Make 内置函数及常见 shell 关键字。
3. **输入采样条件**：
   - 填写有效输入采样条件（直接写端口名，如 `vld_i === 1'b1`）；
   - 回写 `dut_protocol.sv` 的 `is_in_handshake()` 时，自动为已识别的非时钟/复位端口名（输入与输出端口均支持）补全 `vif.mon_cb.` 前缀、整体加括号并以 `&&` 拼接到默认条件 `(vif.mon_cb.ut_slot_active === 1'b1)` 之后。
4. **指令类型表（回写 `dut_protocol.sv`）**：
   - 点击 `+` 新增行、每行末尾 `-` 删除行；无表项时自动隐藏表头并收紧空白，鼠标悬停列名显示提示；第 1 列在失焦/回车/选择变更时自动校验禁止重复；**所有动态表格（含激励配置表、用例配置表与自定义信号弹窗表）均支持拖拽表头列分隔线自由调整列宽（最小列宽 48px），双击分隔线可复原默认列宽与拉伸权重**；
   - 包含 4 列：**指令类型名**（同时作为计分板比对通道名，需为合法标识符）、**输入拍数**（N，留空默认 `1`，非负整数）、**输出延迟**（多输出拍用空格或英文逗号隔开，如 `2 5`，留空默认 `0`，非负整数）、**指令判定条件**（直接写端口名，留空默认 `beat.beat_valid`；回写 `is_kind_head()` 时自动为输入端口及 `inout` 的 `_drv`/`_oe` 补全 `beat.` 前缀并整体加括号）；
   - 用于生成 `dut_protocol::get_instruction_table()` 与 `dut_protocol::is_kind_head()`（空表时回落默认 `'{"default", 0, '{0}}` 且 `is_kind_head()` 返回 `1'b0`）。
5. **激励配置表（回写 `dut_txn.sv`）**：
   - 3 列：**信号名**（下拉选择 `dut_txn` 可驱动输入信号，表内自动去重）、**随机类型**（`fixed` / `dist` / `inside` / `rand`）、**信号值范围**；
   - 语法约定：
     - `fixed`：任意 SV 字面量/表达式（如 `'ha`、`8'd10`、`1'b1`），生成 `<sig> == <val>;`；
     - `dist`：英文逗号分隔 `值:权重` 或范围权重（如 `(0:10,1:90)`、`[0:3]:50,4:50`，外层圆括号可选），生成 `<sig> dist { 0 := 10, 1 := 90 };`；
     - `inside`：SV `inside` 集合写法（如 `(1,2,5,[8:10])` 或 `{...}`），生成 `<sig> inside {1,2,5,[8:10]};`；
     - `rand`：自动清空并禁用第 3 列输入，保持完全随机（在托管区块写入注释说明，不施加约束）。
   - 约束回写至 `dut_txn.sv` 的 `constraint c_user_custom` 内的 GUI 托管区块；`soft` 软约束、含 `:/` 区间均分权重的 `dist`、同信号多条约束以及其他独立命名约束块（如 `c_default_handshake` 或可开关 `constraint_mode` 的自定义块）保持原样不动。
6. **用例配置表（管理 GUI 托管用例与手写用例）**：
   - 4 列：**用例名**（GUI 新建用例自动转小写并补 `tc_` 前缀作为文件名、类名、注册名与 `new()` 默认名；从手写文件回读的用例保留原始 SV 注册名与类名）、**指令类型**（下拉来自指令类型表第 1 列）、**自定义信号**（按钮实时显示 `自定义信号 (n)` 并在非空时高亮）、**RM 判定**（已自定义代码时追加 `*` 标记并高亮）；每行末尾 `-` 删除 GUI 托管用例前弹窗二次确认并自动关闭关联弹窗，对手写用例则拒绝自动删文件并可一键打开源文件编辑；
   - **RM 自动推断规则**：
     - `输入拍数 <= 1`（含留空默认 `1` 或 `0`）且单个输出延迟为 `0`（或未选指令类型）→ `dut_rm_comb`（`calc_expected`）；
     - `输入拍数 <= 1` 且含非零延迟或**多个输出延迟** → `dut_rm_pipe #(max(out_lat))`（单输出编辑 `calc_expected`，多输出编辑 `calc_pipe_expected` 按 `out_beat_idx` 分别计算各输出拍）；
     - `输入拍数 > 1` → `dut_rm_multicycle #(N)`（`calc_multicycle`）；
     - 对从手写代码回读且指令类型为空的用例，优先按其实际继承的内置 RM 基类与参数（如 `dut_rm_multicycle #(N)` / `dut_rm_pipe #(N)`）推断目标函数，避免退化为 `dut_rm_comb`；
     - GUI 新建用例的派生 RM 类名与 `new()` 名称统一为 `<base>_dut_rm_<comb|pipe|multicycle>`（`build()` 局部变量名为 `rm_inst`，未选指令类型时 `env.add_rm` 传入 `'{}`），`run_stim()` 统一使用 `random_stim`。
   - **自定义信号弹窗**：非模态窗口（最小尺寸 `560×300`），打开及增删行时按信号数量自适应高度并夹紧至屏幕上限（手动拖拽调整窗口大小后尊重用户尺寸）；卡片头部固定展示标题、`+` 新增按钮与条目计数徽标（超出可视高度时显示 `(可滚动)` 提示），下方列表区独立纵向滚动（自动显示滑块、支持鼠标滚轮，下拉框滚轮透传防误改），点击 `+` 新增行自动滚入可视区域；手写用例顶栏显示源文件与继承关系并提供 **`打开源文件`** 快捷按钮；信号名自动去重，关闭弹窗自动清理全空行并保存，用于生成或原地回写 `customize_txn()`（父类无 `customize_txn()` 时调用 `dut_protocol::apply_ctrl_defaults(txn)`，父类已有时保留 `super.customize_txn(txn)`）。
   - **RM 判定弹窗**：选择指令类型、已有回读的 RM 代码或为手写用例时解锁点击，非模态打开并去掉前导 4 空格回显推断出的 `calc_expected`、`calc_pipe_expected` 或 `calc_multicycle` 完整函数（手写用例顶栏显示 RM 源文件、类名、`[共享RM]` 标识及 **`打开源文件`** 按钮）；**内置 `SystemVerilog` 实时语法高亮**（按不同颜色区分关键字、内置与自定义类型名、变量名、成员字段、函数/方法名、数字字面量、宏/系统函数、字符串与注释，编辑/粘贴/撤销即时生效）；关闭弹窗自动保存（与默认模板一致时存为空串），生成代码时校验目标 `function void <...>` 存在并自动补回 4 空格类内缩进。
7. **`生成代码` 按钮与安全回写机制**：
   - 先在内存中完成所有表项合法性、重复性、原地补丁生成、目标文件安全校验与共享 RM 变更确认，全部通过后再按序落盘回写（未改动项直接跳过，内容未变化的文件不重复写入并在日志提示“无变化”）；
   - `tb/env/dut_protocol.sv`：仅当指令类型表或输入采样条件在 GUI 中发生变更时才替换对应函数（`get_instruction_table` / `is_kind_head` / `is_in_handshake`），未改动时保留手写参数化延迟（如 `'{PIPE_LAT}`）或复杂手写逻辑不被覆写；
   - `tb/env/dut_txn.sv` 与 `tb/env/dut_pkg.sv`：`dut_txn.sv` 仅在激励配置表有改动时迁移 `c_user_custom` 内可无损表达的简单约束并更新 `// >>> GUI-MANAGED BEGIN ... // <<< GUI-MANAGED END` 托管区块，完整保留 `soft`、`:/`、`if`/`->`、多约束信号及其他独立命名约束块；`dut_pkg.sv` 仅在托管区块内维护 GUI 新建用例的 `` `include ``，并按完整路径与文件名双重去重，绝不为手写用例追加重复 `` `include ``；
   - **GUI 新建用例（`tb/tests/tc_*.sv`）**：文件头带 `// GUI-GENERATED-TESTCASE (ut_gui)` 标记；拒绝覆盖内置 `tc_sanity.sv`、任何无 GUI 托管标记的手写 `.sv` 文件，以及与已有手写用例重名的类；已删除的 GUI 托管用例文件会在下次点击 `生成代码` 时同步清理并移除 `dut_pkg.sv` 失效 include；
   - **手写用例原地精准回写**：
     - **未在 GUI 修改的手写用例完全跳过**，绝不新建 `tb/tests/tc_*.sv`，保留原文件路径、原父类 `extends`、`run_stim()` 与同文件其他类；
     - **在 GUI 修改过的手写用例直接原地 Patch 原源文件 / RM 文件**：保留原 `class ... extends <parent>;`、构造函数 `new()`、`run_stim()` 及同文件所有其他类，仅精准更新改动过的 `customize_txn()`、`build()` 中单条 `env.add_rm` 的 kind 参数，或 RM 类中的 `calc_*` 函数；
     - **复杂场景安全拦截**：禁止在 GUI 直接改名手写用例；若 `build()` 来自父类、挂载多 RM / 多 kind、切换后的指令与原 RM 基类不兼容、`customize_txn()` 含条件分支等复杂手写逻辑，或试图在子类删除父类 `customize_txn()` 设置的信号，均中止写入并给出明确源文件提示；修改多用例共享 RM 或内置 `dut_rm.sv` 前弹窗二次确认，确认后原地回写并同步刷新共用该 RM 的其余用例缓存。
8. **底部操作栏（`生成代码` / `执行`）与双输出面板**：
   - 同一工具栏卡片左侧布置 `生成代码` 按钮、分隔线与 `执行` 标签，接着是 **用例下拉框**（含 `tc_sanity` 及用例配置表中全部用例，手写用例保留原始注册名，展开时动态刷新）、**随机种子输入框**（纯数字整数，留空使用 Makefile 默认 `SEED`）、**激励笔数输入框**（正整数，传入 `TXN_NUM`，留空使用 Makefile 默认值）；右侧为 **编译运行**（在 `sim/` 下异步执行 `make all TC=<tc> [SEED=<seed>] [TXN_NUM=<n>]`，运行期间禁用按钮防重入，关闭主窗口时自动中止运行中的编译/仿真进程）与 **查看波形**（执行 `make gui TC=<tc> [SEED=<seed>]`）；
   - 底部为可拖拽分隔条的 `ttk.PanedWindow` 左右双输出面板（默认比例 35% / 65%）：左侧 **操作日志**（带 `[HH:MM:SS]` 时间戳与状态着色）记录新增、保存、删除、生成与执行记录；右侧 **编译运行输出**（深色终端着色 + `自动滚底` 复选框）实时流式显示合并后的编译与仿真 stdout/stderr 输出；两侧均提供 `清空` 按钮。
9. **配置持久化与手改代码自动回读（`ut_gui_config.json`）**：
   - 生成 UT 后首次带 `--gui` 启动时会立即刷新并写入 `dut` 元数据与文件指纹（保留已有 `gui` 配置）；此后在点击 `生成代码` **成功**时或关闭 GUI 时自动保存全部配置至 `<ut_dir>/ut_gui_config.json`（校验/写入失败时不会覆盖原配置；关闭主窗口前会自动保存所有仍处于打开状态的二级弹窗），下次通过 `--gui` 打开时自动恢复；
   - **手改代码按需回显与继承链追溯**：重新打开已有 UT 目录的 GUI 时，工具先通过 `file_stats`（`mtime_ns` + 文件大小）与 `file_hashes`（SHA-256，2 秒内修改兜底防同刻写入冲突）做轻量变更检测——**若磁盘文件均未改动且配置版本一致则跳过全部文件读取与代码解析，直接从 `ut_gui_config.json` 快速加载**；仅当检测到文件变更时才按模块按需解析回读 `dut_protocol.sv`、`dut_txn.sv`（识别 `c_user_custom` 内无损可托管的 `==` / `inside` / `:=` `dist` / `// <sig>: rand` 顶层约束）及所有使用 `` `DUT_REGISTER_TEST `` 注册的测试用例（不含内置 `tc_sanity`，但 `tc_sanity` 与未注册父类均纳入类索引，同时记录源文件路径、父类名、RM 定义位置、共享状态及基线快照供增量原地回写使用）；若子用例未重写 `build()` / `customize_txn()` 或其绑定的 RM 继承自父类/内置 `dut_rm.sv`，自动沿 TC 与 RM 继承链向上追溯生效配置并回显至界面；当依赖的父类或 RM 文件发生修改、或手写用例源文件被移除时自动触发同步更新。

### 6.3 `gui/` 目录模块说明

| 文件 | 职责说明 |
| :--- | :--- |
| `gui/__init__.py` | 对外暴露 `launch_gui(out_dir, dut_info=None)` 入口供 `gen_sv_ut.py` 调用。 |
| `gui/app.py` | 主窗口装配与状态编排（`App` 与 `launch()` 入口）。 |
| `gui/theme.py` | 跨平台 CJK 字体探测（含 X11 核心字体与 `fc-list` 兜底）、`ttk clam` 主题样式加固、卡片容器与 `USE_UNICODE_SYMBOLS` 符号总开关。 |
| `gui/widgets.py` | 可复用控件：`ToolTip`、自适应宽度与滚轮的纵向滚动容器 `ScrollableFrame`、支持鼠标拖拽调宽与双击复原的动态表格 `GridTable`、端口/参数只读复制框及可拖拽双输出面板 `OutputPanels`。 |
| `gui/popups.py` | 非模态二级弹窗管理 `PopupManager`（集成语法高亮的 `rtl.f`/`Makefile`/RM 判定编辑器与自定义信号表）。 |
| `gui/syntax.py` | 零依赖 `tk.Text` 实时语法高亮器 `SyntaxHighlighter`，支持 `SystemVerilog`、`Makefile` 与 `Filelist` 语言模式。 |
| `gui/runner.py` | 后台 `make` 异步执行器 `MakeRunner`（参数校验、子进程流式输出采集与安全中止）。 |
| `gui/patcher.py` | 纯标准库代码生成器与回写引擎（不依赖 `tkinter`），负责校验表项并 patch `dut_protocol.sv`、`dut_txn.sv`、`dut_pkg.sv` 与 `tc_*.sv`。 |
| `gui/sync.py` | 纯标准库代码反向解析与同步引擎（不依赖 `tkinter`），启动时检测手改 SV 文件并自动回读至 GUI 配置，同时通过文件指纹保护未生成草稿。 |
| `gui/config.py` | `ut_gui_config.json` 的加载、保存以及 `DutInfo` 到 JSON 元数据的序列化。 |

---

## 七、模板变量与模板引擎参考手册

`gen_sv_ut.py` 内置严格双向契约校验：`UtContextBuilder.build()` 生成的 **45 个标量占位符**（`@@VAR_NAME@@`）与 `templates/**/*.tpl` 中引用的占位符保持 100% 一一对应，任何残留未解析的 `@@...@@` 均会直接报错中止。此外，引擎还提供 **9 个结构化上下文变量** 供用户自定义模板使用 `@@FOR` / `@@IF` / `@@IFNOT` 控制指令。

### 7.1 标量模板变量一览（共 45 个）

#### 1. 全局与文件列表变量（5 个）

| 模板变量 | 使用模板 | 含义说明 |
| :--- | :--- | :--- |
| `@@TOP_MODULE@@` | 全局各 `.tpl` | 目标 DUT 模块名（原样）。 |
| `@@TOP_MODULE_UPPER@@` | 各 `.sv.tpl` | 目标 DUT 模块名全大写，用于 `` `ifndef `` 头文件宏保护。 |
| `@@DUT_FILE_PATH@@` | `rtl/rtl.f.tpl` | 解析后的 DUT 源文件 POSIX 绝对路径。 |
| `@@GEN_TIMESTAMP@@` | `rtl/rtl.f.tpl` | 生成时间戳（`YYYY-MM-DD HH:MM:SS`）。 |
| `@@RTL_EXTRA_LINES@@` | `rtl/rtl.f.tpl` | 由命令行 `-I` / `-D` 自动转换的 `+incdir+...` 与 `+define+...` 编译选项行。 |

#### 2. 时钟、复位与包/参数镜像变量（10 个）

| 模板变量 | 使用模板 | 含义说明 |
| :--- | :--- | :--- |
| `@@CLK_NAME@@` | `dut_if`、`dut_sva`、`tb_top` | 时钟信号名（未检测到时自动回退为虚拟 `tb_clk`）。 |
| `@@RST_NAME@@` | `dut_if`、`tb_top` | 复位信号名（未检测到时自动回退为虚拟 `tb_rst_n`）。 |
| `@@RST_POL@@` | `dut_if.sv.tpl` | 复位有效极性描述字符串（`low` 或 `high`）。 |
| `@@RST_ACTIVE_VAL@@` | `dut_if.sv.tpl` | 复位有效电平字面量（`1'b0` 或 `1'b1`）。 |
| `@@RST_INACTIVE_VAL@@` | `dut_if.sv.tpl` | 复位释放电平字面量（`1'b1` 或 `1'b0`）。 |
| `@@RST_ACTIVE_EDGE@@` | `dut_if.sv.tpl` | 异步复位触发沿关键字（`negedge` 或 `posedge`）。 |
| `@@PKG_IMPORTS@@` | `dut_if`、`dut_pkg`、`dut_sva` | 自动提取的 DUT 外部 `import pkg::*;` 语句（已隔离前置其他模块内的 `import`）。 |
| `@@PKG_PARAM_DECLS@@` | `dut_pkg.sv.tpl` | 在 `dut_pkg` 中声明的唯一真源 DUT `parameter` 与被端口依赖的 `localparam`（`tb_top` 直接 `import` 复用，避免多处声明不一致）。 |
| `@@IF_PARAM_DECL@@` | `dut_if`、`dut_sva` | `interface` / `module` 头部的 `#( parameter ... )` 参数列表声明（无参数时为空）。 |
| `@@IF_PARAM_INST@@` | `dut_pkg`、`dut_sva_bind`、`tb_top` | 例化与 `virtual dut_if` typedef 使用的 `#( .P(P), ... )` 参数映射（无参数时为空）。 |

#### 3. 顶层与接口变量（7 个）

| 模板变量 | 使用模板 | 含义说明 |
| :--- | :--- | :--- |
| `@@DUT_PORT_CONNS@@` | `tb/tb_top.sv.tpl` | `u_dut` 端口连接列表（自动区分时钟/复位/普通端口）。 |
| `@@TB_INOUT_COMMENT_OR_LOGIC@@` | `tb/tb_top.sv.tpl` | `inout` 三态门控说明或示例注释。 |
| `@@IF_SIGNAL_DECLS@@` | `tb/env/dut_if.sv.tpl` | `dut_if` 内所有输入/输出/`inout` 信号声明、0ns `ut_enabled` 复位门控 `assign` 及 `ut_zero_<port>` 常量声明。 |
| `@@IF_ZERO_INIT_BODY@@` | `tb/env/dut_if.sv.tpl` | `initial` 块中对多维 unpacked 数组 / 自定义 typedef 的 `ut_zero_<port>` 嵌套 `'{default: ...}` 初始化语句。 |
| `@@IF_DRV_CB_SIGNALS@@` | `tb/env/dut_if.sv.tpl` | `drv_cb` clocking block 内的所有驱动信号声明。 |
| `@@IF_MON_CB_SIGNALS@@` | `tb/env/dut_if.sv.tpl` | `mon_cb` clocking block 内的所有采样信号声明。 |
| `@@IF_RESET_SIGS_BODY@@` | `tb/env/dut_if.sv.tpl` | `drive_reset_values()` 中将各输入与 `inout` 驱动寄存器清零的语句。 |

#### 4. 事务对象变量（7 个）

| 模板变量 | 使用模板 | 含义说明 |
| :--- | :--- | :--- |
| `@@TXN_IN_RAND_DECLS@@` | `tb/env/dut_txn.sv.tpl` | 输入端口与 `inout` (`_drv`/`_oe`) 的 `rand` 随机字段声明。 |
| `@@TXN_OUT_DECLS@@` | `tb/env/dut_txn.sv.tpl` | 输出端口字段及对应的 `bit check_<port> = 1'b0;` 按字段比对开关声明（默认关闭，由 RM 置 1 开启）。 |
| `@@TXN_DEFAULT_CONSTRAINTS@@` | `tb/env/dut_txn.sv.tpl` | `inout` 默认 `oe==0` 的软约束代码体（控制信号默认电平统一在 `dut_protocol.sv` 中设置）。 |
| `@@TXN_COPY_BODY@@` | `tb/env/dut_txn.sv.tpl` | `copy()` 深拷贝全部输入/输出/掩码字段的赋值体。 |
| `@@TXN_COMPARE_BODY@@` | `tb/env/dut_txn.sv.tpl` | `compare_fields()` 按 `check_<port>` 与四态 `!==` 逐元素比对的代码体。 |
| `@@TXN_SPRINT_IN_BODY@@` | `tb/env/dut_txn.sv.tpl` | `sprint()` 格式化打印输入字段的代码体（自定义 typedef 自动使用 `%p`）。 |
| `@@TXN_SPRINT_OUT_BODY@@` | `tb/env/dut_txn.sv.tpl` | `sprint()` 格式化打印输出字段的代码体（自定义 typedef 自动使用 `%p`）。 |

#### 5. 驱动、激励与监听变量（7 个）

| 模板变量 | 使用模板 | 含义说明 |
| :--- | :--- | :--- |
| `@@DRV_DRIVE_PAYLOAD_BODY@@` | `tb/env/dut_driver.sv.tpl` | `drive_payload()` 将全部输入事务字段及 `ut_valid_slot <= 1'b1` 写入 `drv_cb` 的赋值体。 |
| `@@DRV_DRIVE_IDLE_BODY@@` | `tb/env/dut_driver.sv.tpl` | `drive_idle()` 空闲拍拉低 `ut_valid_slot` 并将全部输入归零的赋值体。 |
| `@@STIM_DIRECTED_BODY@@` | `tb/env/dut_stim_lib.sv.tpl` | `directed_stim` 定向向量表的字段赋值体。 |
| `@@STIM_BOUNDARY_BODY@@` | `tb/env/dut_stim_lib.sv.tpl` | `boundary_stim` 全 0 / 全 1 / `+1` / `Max-1` / 有符号负极值 `MinNeg` / 有符号正极值 `MaxPos` 赋值体。 |
| `@@STIM_TOGGLE_BODY@@` | `tb/env/dut_stim_lib.sv.tpl` | `toggle_stim` Walking-1 / Walking-0 逐位翻转赋值体。 |
| `@@MON_SAMPLE_IN_BODY@@` | `tb/env/dut_monitor.sv.tpl` | `sample_inputs()` 从 `mon_cb` 采集全部输入端口的代码体。 |
| `@@MON_SAMPLE_OUT_BODY@@` | `tb/env/dut_monitor.sv.tpl` | `sample_outputs()` 从 `mon_cb` 采集全部输出端口的代码体。 |

#### 6. 参考模型、计分板与覆盖率变量（5 个）

| 模板变量 | 使用模板 | 含义说明 |
| :--- | :--- | :--- |
| `@@RM_DEFAULT_CALC_BODY@@` | `tb/env/dut_rm.sv.tpl` | `dut_rm_base::init_exp_from_in()` 默认安全初始化输出字段的占位代码体。 |
| `@@SCB_DIFF_BODY@@` | `tb/env/dut_scb.sv.tpl` | `dut_scb::format_mismatch_report()` 逐字段（含多维数组展开与 `[SKIP]`/`[DIFF]`/`[ OK ]`）差异打印体。 |
| `@@COV_HELPERS_BODY@@` | `tb/env/dut_cov.sv.tpl` | 为 unpacked 数组端口生成的 `classify_<port>()` 边界归类辅助函数。 |
| `@@COV_IN_COVERPOINTS_BODY@@` | `tb/env/dut_cov.sv.tpl` | `cg_in` 内自动生成的输入端口标量翻转、多比特范围/极值以及数组分类 coverpoint 定义体。 |
| `@@COV_OUT_COVERPOINTS_BODY@@` | `tb/env/dut_cov.sv.tpl` | `cg_out` 内自动生成的输出端口标量翻转、多比特范围/极值以及数组分类 coverpoint 定义体。 |

#### 7. SVA 断言与绑定变量（4 个）

| 模板变量 | 使用模板 | 含义说明 |
| :--- | :--- | :--- |
| `@@SVA_PORT_DECLS@@` | `tb/sva/dut_sva.sv.tpl` | `dut_sva` 模块的只读 `input` 端口列表声明。 |
| `@@SVA_DISABLE_EXPR@@` | `tb/sva/dut_sva.sv.tpl` | SVA `disable iff (...)` 复位屏蔽条件表达式。 |
| `@@SVA_AUTO_CHECKS@@` | `tb/sva/dut_sva.sv.tpl` | 自动生成的全部输出端口复位释放后去 X/Z 断言。 |
| `@@SVA_BIND_CONNS@@` | `tb/sva/dut_sva_bind.sv.tpl` | `bind` 语句绑定 DUT 与 `dut_sva` 的端口连接列表。 |

### 7.2 结构化上下文变量与模板控制指令

除上述标量变量外，用户自定义模板还可使用轻量级控制指令与结构化数据上下文：

* **控制指令语法**：
  * 循环：`@@FOR item IN list_key@@ ... @@ENDFOR@@`（循环体内支持 `@@item.attr@@`）
  * 条件：`@@IF cond@@ ... @@ENDIF@@` 与 `@@IFNOT cond@@ ... @@ENDIF@@`（`cond` 同时支持顶层键名与循环项点属性，如 `@@IF p.is_scalar@@`、`@@IFNOT p.has_unpacked@@`）
* **内置结构化变量（共 9 个）**：

| 变量名 | 类型 | 元素字段 / 说明 |
| :--- | :--- | :--- |
| `params` | `list[dict]` | DUT 参数列表，每项含 `name`、`kind`、`type`、`default`、`is_local` |
| `all_ports` | `list[dict]` | 全部端口列表，每项含 `name`、`direction`、`sv_type`、`packed_dim`、`unpacked_dim`、`is_scalar`、`has_unpacked` |
| `data_inputs` | `list[dict]` | 剔除时钟与复位后的输入端口列表（字段同 `all_ports`） |
| `outputs` | `list[dict]` | 全部输出端口列表（字段同 `all_ports`） |
| `inouts` | `list[dict]` | 全部双向端口列表（字段同 `all_ports`） |
| `has_params` | `bool` | DUT 是否包含需要镜像的参数 |
| `has_inouts` | `bool` | DUT 是否包含 `inout` 端口 |
| `has_clk_port` | `bool` | DUT 端口列表中是否实际存在时钟端口 |
| `has_rst_port` | `bool` | DUT 端口列表中是否实际存在复位端口 |

---

## 八、常见问题与解答 (FAQ)

### Q1：生成的环境编译通过，但一跑仿真就报 `0 transactions compared` 或 `0 enabled check_<port> fields`？
* **原因**：
  1. `dut_protocol.sv` 中的 `is_kind_head()` 默认返回 `1'b0`，未填写时 Monitor 不会开启输出窗口，导致计分板未收到实际输出（`0 transactions compared`）；
  2. `dut_txn.sv` 中各输出端口的比对掩码 `check_<port>` 默认值为 `1'b0`，若 RM 未对需要校验的输出置 `exp_txn.check_<port> = 1'b1;`，计分板会报 `0 enabled check_<port> fields` 错误防止漏检。
* **解决**：
  1. 若只想先看波形确认时钟/复位/激励链路通畅，直接加上 **`+BYPASS_SCB`** 运行（如 `./uvsim +TC=tc_sanity +TXN_NUM=20 +BYPASS_SCB`）；
  2. 正式比对时，打开 `tb/env/dut_protocol.sv` 与 `tb/env/dut_rm.sv` 按终端打印的 `[MUST-DO 必改项]` 填入指令表、包首/输入握手判定与黄金算法（并置位 `exp_txn.check_<port> = 1'b1;`），或在 `--gui` 界面中配置后点击 `生成代码`。

### Q2：DUT 的时钟或复位信号命名非常特殊（例如 `i_sys_ck`、`por_rst_b`），自动识别不准怎么办？
* **解决**：无需修改 RTL 或模板，直接在运行 Python 生成脚本时通过命令行参数显式指定：
  ```bash
  python3 gen_sv_ut.py -f dut.sv -m dut --clk i_sys_ck --rst por_rst_b --rst_pol low
  ```

### Q3：如果待测模块是纯组合逻辑（没有任何 `clk` 和 `rst` 端口），还能使用该脚本生成 UT 吗？
* **完全可以**。当解析器未检测到时钟或复位端口时，会在终端打印 `[WARN]` 提示，并在 `tb_top` 与 `dut_if` 中自动创建仅用于驱动测试节拍的虚拟 `tb_clk` 与 `tb_rst_n`，**不会向 `u_dut` 实例连接不存在的时钟/复位引脚**。测试时直接使用默认的 `dut_rm_comb` 即可。

### Q4：为什么编译时报类型重定义（`Redefinition of class dut_txn`）？
* **原因**：将 `tb/env/` 或 `tb/tests/` 下的某个类文件手动又加进了 `tb/tb.f` 中。
* **解决**：遵循单包编译规范——所有组件类和测试用例类统一只在 `tb/env/dut_pkg.sv` 内 `` `include ``，`tb/tb.f` 中永远只保留 `dut_if.sv`、`dut_pkg.sv`、`dut_sva.sv`、`dut_sva_bind.sv`、`tb_top.sv` 五个编译单元。

### Q5：仿真出现期望值与实际值错位，或仿真结束时报 `MISSING` / `UNEXPECTED` 事务怎么排查？
* **排查步骤**：
  1. 检查 `dut_protocol.sv` 中的 `get_instruction_table()`（`in_beats` 与 `out_lat` 延迟列表）和 `is_kind_head()`（默认 `1'b0`）是否与 DUT 真实时序一致；
  2. 若使用 `dut_rm_pipe`，确认指令表 `out_lat`（优先）与构造参数 `LATENCY`（`out_lat` 为空或为 `'{0}` 且 `LATENCY > 0` 时回落）均与 DUT 真实流水线延迟一致；
  3. 检查 `dut_protocol.sv` 中的 `is_in_handshake()` 与（如修改了）`is_out_handshake()` 条件是否准确，避免漏采或重复采样；
  4. 若启用了中途异步复位，检查自定义 RM 子类若有内部状态变量（如计数器、累加器），是否在重写的 `on_reset()` 中执行清零并调用 `super.on_reset()`。

### Q6：某些输出信号在特定模式下是“无关项（Don't Care）”或受字节使能 `wstrb` 掩码控制，如何精准控制比对？
* **解决**：每个输出字段在 `dut_txn` 中均内置了独立的 `bit check_<port>` 控制位且**默认为 `1'b0`（不比对）**。您只需在 RM 的 `calc_expected()` / `calc_pipe_expected()` / `calc_multicycle()` 中**仅对当前模式有效的输出字段**置 `exp_txn.check_<port> = 1'b1;` 即可；未置 `1'b1` 的字段会自动跳过比对并在计分板差异表中标注 `[SKIP]`。若需按字节局部掩码比对，再覆写 `dut_txn::compare_fields()` 即可。

### Q7：如果发送大量激励（例如 `+TXN_NUM=100000` 或 `+TC=all`）时触发了 `[WATCHDOG] Simulation timed out` 怎么办？
* **解决**：无需重新编译，直接在仿真运行命令中调大 `+TIMEOUT`（单位 `ns`，默认 `1000000` 即 `1ms`）即可，例如追加 `+TIMEOUT=50000000`（50ms）。

### Q8：团队想统一增加自定义的记分板报表头或新的通用文件模板（如 `.gitignore`、覆盖率豁免文件），需要改 `gen_sv_ut.py` 吗？
* **不需要**。`gen_sv_ut.py` 使用 `Path.rglob("*.tpl")` 递归扫描整个 `templates/` 目录树，并且模板引擎同时支持所有 `@@VAR_NAME@@` 占位符以及 `@@FOR p IN data_inputs@@` / `@@IF has_inouts@@` / `@@IFNOT has_params@@` 等结构化控制指令。新增 `<filename>.tpl` 后即可自动按目录镜像生成。

### Q9：如果想修改 DUT 的 `parameter` 位宽（如将 `DATA_W = 16` 改为 `32`）测试不同配置，应该改哪里？
* **解决**：只需修改 **`tb/env/dut_pkg.sv`** 一处参数声明即可。`tb_top`、`dut_if`、`u_dut`、`dut_sva_bind` 与 `dut_txn` 均统一引用 `dut_pkg` 中的参数定义，确保全环境接口类型与事务字段位宽严格同步，不会发生隐式截断或虚接口类型不匹配。

### Q10：为什么仿真时 `dut_sva.sv` 中的输出去 X/Z 断言没有触发？
* **原因**：当前模板在 `tb/tb_top.sv` 中默认注释了 `// dut_sva_bind u_dut_sva_bind();`，以便在未完成复位/协议适配阶段减少 X/Z 断言干扰。
* **解决**：取消 `tb/tb_top.sv` 中 `dut_sva_bind u_dut_sva_bind();` 行的注释即可激活所有 SVA 断言，失败次数会自动计入 `g_sva_err_cnt` 并参与最终 PASS/FAIL 判定。

### Q11：在 Linux EDA 服务器上运行 `--gui` 时提示缺少 `tkinter` 或 `Cannot open display` 怎么办？
* **解决**：
  1. 若报 `No module named 'tkinter'`：安装系统对应 Python 版本的 Tk 支持包（如 Ubuntu/Debian 安装 `python3-tk`，RHEL/CentOS 安装 `python3-tkinter`）；
  2. 若报 `Cannot open display`：确认已通过 `ssh -X` / `ssh -Y` 或 VNC 启用图形转发，并检查 `DISPLAY` 环境变量配置正确。
