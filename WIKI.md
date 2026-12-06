# 纯 SystemVerilog 模块级 UT 自动生成工具 (`gen_sv_ut`) 使用指南 Wiki

欢迎使用 **`gen_sv_ut`** —— 一款专为数字芯片前端设计与验证工程师打造的**零依赖、纯 SystemVerilog（Non-UVM）、高可扩展模块级单元测试（Unit Test, UT）自动生成工具**。只需提供顶层 RTL 文件与模块名，即可在数秒内生成一套符合 IEEE 1800-2017 标准、具备反压闭环与中途异步复位恢复能力的完整验证环境。

---

## 目录

1. [核心架构优势](#一核心架构优势)
2. [工具快速上手与使用方法](#二工具快速上手与使用方法)
3. [生成工程目录结构与全文件职责详解](#三生成工程目录结构与全文件职责详解)
4. [激励产生、流转、检测与统计全链路流程图](#四激励产生流转检测与统计全链路流程图)
5. [用户定制修改指南与分类实战示例](#五用户定制修改指南与分类实战示例)
6. [模板变量与模板引擎参考手册](#六模板变量与模板引擎参考手册)
7. [常见问题与解答 (FAQ)](#七常见问题与解答-faq)

---

## 一、核心架构优势

相较于手工搭建传统 Verilog Testbench 或动辄数千行样板代码的重量级 UVM 环境，本工具生成的纯 SV UT 架构具备以下六大核心优势：

| 维度 | 核心亮点说明 |
| :--- | :--- |
| **1. 零第三方依赖，内网即拿即用** | [gen_sv_ut.py](file:///d:/AI/gemini/gen_sv_ut/gen_sv_ut.py) **100% 仅使用 Python 3.8+ 标准库**（`re`、`argparse`、`pathlib`、`dataclasses` 等），无需安装 `jinja2`、`pyverilog` 等任何外部包，直接拷贝至离线隔离的 Linux EDA 服务器即可运行。 |
| **2. 纯 SV 轻量面向对象，零 UVM 负担** | 不依赖 UVM 库，免去宏展开与编译期开销；保留 OOP 虚方法多态、去 `case` 化的**自注册工厂模式**（`` `DUT_REGISTER_TEST ``）与运行时 Plusargs 动态配置，遵循 IEEE 1800-2017 标准语法（适配 VCS、Xcelium、Questa 等主流商业仿真器）。 |
| **3. 迷你预处理与高鲁棒 RTL 解析** | 内置纯标准库预处理器，支持 `-I`（`` `include ``）与 `-D`（`` `define `` / `` `ifdef `` / `` `elsif `` / `` `else `` / `` `endif ``）；自动剥离注释与 `(* ... *)` 属性，兼容 **ANSI / 非 ANSI**、粘性端口、`wire logic` 双修饰符、`localparam` 依赖闭包裁剪、`signed`、`inout` 三态及**多维非打包数组全展开**。 |
| **4. 协议集中收口（仅需改 2 个文件即可跑通）** | 所有握手、反压、控制位默认值统一收口至单一文件 `tb/env/dut_protocol.sv`，黄金算法收口至 `tb/env/dut_rm.sv`，无需改动底层驱动/监听/接口组件，隐藏 `ut_epoch` 等内部机制。 |
| **5. 0ns 异步复位硬件门控与无 `valid_o` 延迟对齐** | `dut_if` 内置独立 `drv_cb`/`mon_cb`（`#1step`/`#0`，约定 `drv_cb` 只写、`mon_cb` 只读）及 **`ut_enabled + ut_epoch` 0ns 硬件门控**；`dut_monitor` 内置 `set_out_latency(N)` 移位链与 `0ps` `mon_step_ev` 同步事件，无 `#1ps` 延时技巧。 |
| **6. 多通道分桶计分、防假 PASS 与防误覆盖保护** | `dut_scb` 支持按 `txn.channel` 分通道比对，0 事务比对自动判 FAIL（防空跑假 PASS），且接入全局 SVA 断言错误计数；`dut_cov` 拆分为 `cg_in`/`cg_out` 并覆盖有符号正负极值；生成时默认防覆盖保护（`--force`）。 |

---

## 二、工具快速上手与使用方法

> [!IMPORTANT]
> **极速上手工作流（日常仅需关注 2 个核心文件）**：
> 1. **生成环境**：`python3 gen_sv_ut.py -f <dut.sv> -m <top_module> -o ./ut_<top_module>`
> 2. **零改码冒烟首跑**：在 `sim/` 下编译后运行 `./simv +TC=tc_sanity +TXN_NUM=20 +BYPASS_SCB`（将打印 `SIMULATION PASS (BYPASS_SCB UNCHECKED)`，确认编译与时钟复位链路通畅）。
> 3. **正式闭环验证（仅改 2 处 `[MUST-DO]` 文件）**：
>    - 打开 `tb/env/dut_protocol.sv`：填入控制信号默认工作态及握手/反压引脚名（纯组合或无物理握手模块可保持默认）；
>    - 打开 `tb/env/dut_rm.sv`：在 `calc_expected()` 中填入黄金参考计算逻辑；
>    - 去掉 `+BYPASS_SCB` 运行 `./simv +TC=all +TXN_NUM=200` 即可完成全用例比对回归！

### 2.1 运行环境要求
* **Python 版本**：Python 3.8 及以上（Linux / Windows / macOS 均可）。
* **EDA 仿真器**：支持 SystemVerilog IEEE 1800-2017 标准的商业仿真器（Synopsys VCS、Cadence Xcelium、Mentor Questa 等）。

### 2.2 Python 生成脚本命令行参数

在终端执行 `python3 gen_sv_ut.py -h` 可查看完整参数说明：

| 参数选项 | 是否必选 | 默认值 | 功能说明 |
| :--- | :---: | :--- | :--- |
| `-f`, `--dut_file` | **必选** | 无 | 待测设计（DUT）顶层 Verilog/SystemVerilog 文件路径（支持相对或绝对路径）。 |
| `-m`, `--top_module` | **必选** | 无 | DUT 顶层 `module` 名称（若单文件含多个模块，精准提取指定模块）。 |
| `-o`, `--out_dir` | 可选 | `./ut_<top_module>` | 生成的 UT 验证工程输出根目录（若目录已存在默认拒绝覆盖以保护手写代码）。 |
| `--force` | 可选 | 关闭 | 当目标输出目录已存在时，显式允许强制覆盖重新生成。 |
| `-t`, `--template_dir` | 可选 | `<脚本同级目录>/templates` | 自定义层次化 `.tpl` 模板根目录路径。 |
| `--clk` | 可选 | 自动识别 | 手动指定时钟信号名（覆盖自动识别的 `clk`/`aclk`/`pclk` 等；若无时钟则创建虚拟 `tb_clk`）。 |
| `--rst` | 可选 | 自动识别 | 手动指定复位信号名（覆盖自动识别的 `rst_n`/`aresetn`/`rst` 等）。 |
| `--rst_pol` | 可选 | 按命名自动推断 | 手动强制指定复位有效极性：`low`（低有效，`negedge`）或 `high`（高有效，`posedge`）。 |
| `-I <dir>` | 可选（可重复） | 无 | RTL 头文件搜索目录（供内置预处理器解析 `` `include ``，并自动写入 `rtl/rtl.f` 的 `+incdir+`）。 |
| `-D <NAME[=VAL]>` | 可选（可重复） | 无 | 预处理宏定义（供 `` `ifdef ``/`` `define `` 展开，并自动写入 `rtl/rtl.f` 的 `+define+`）。 |

> [!TIP]
> **复位极性自动推断规则**：凡信号名以 `_n`、`_b`、`_l`、`_ni` 结尾，或包含 `rstn`、`resetn`、`rst_n`、`reset_n` 字样，工具自动判定为**低有效下降沿异步复位**（`negedge`）；其余复位命名自动判定为**高有效上升沿异步复位**（`posedge`）。组合逻辑模块若无时钟/复位端口，工具会自动生成仅用于 TB 节拍调度的虚拟 `tb_clk` / `tb_rst_n` 并给出 `[WARN]` 提示，不会向 DUT 例化连接多余引脚。

### 2.3 生成与仿真三步走示例

**第 1 步：一键生成 UT 验证环境**
```bash
# 基础用法（以示例模块 pipe_alu 为例）
python3 gen_sv_ut.py -f ./examples/pipe_alu.v -m pipe_alu -o ./ut_pipe_alu

# 进阶用法：手动覆盖非标准命名的时钟与高有效复位
python3 gen_sv_ut.py -f ./rtl/my_core.sv -m my_core -o ./ut_my_core --clk core_ck --rst por_rst --rst_pol high
```

**第 2 步：进入 `sim/` 目录编译工程（以 VCS 和 Xcelium 为例）**
```bash
cd ./ut_pipe_alu/sim

# 方式 A：使用 Synopsys VCS 编译
vcs -full64 -sverilog -timescale=1ns/1ps -debug_access+all \
    -f ../rtl/rtl.f -f ../tb/tb.f -top tb_top -o simv

# 方式 B：使用 Cadence Xcelium 编译并运行
xrun -64bit -sv -timescale 1ns/1ps -access +rwc \
    -f ../rtl/rtl.f -f ../tb/tb.f -top tb_top +TC=tc_sanity +TXN_NUM=200
```

> [!TIP]
> **时间精度兜底说明**：生成的验证环境代码不包含硬编码 `` `timescale `` / `timeunit`，所有延时均带显式 `1ns` 单位字面量，统一由仿真器编译参数（如 `-timescale=1ns/1ps`）兜底。若您的被测 RTL 内部自带粗糙精度指令（如 `` `timescale 1ns/1ns ``），编译时建议使用 `-override_timescale=1ns/1ps`（VCS）统一时间精度，避免半周期小数（如 `0.5ns`）被取整。

**第 3 步：零改码首跑看波形与免重编译切换用例（Plusargs）**
```bash
# 0) 零改码冒烟首跑（在填写 RM 算法前，跳过计分板报错，快速确认编译/时钟/复位/激励链路通畅）
./simv +TC=tc_sanity +TXN_NUM=20 +BYPASS_SCB

# 1) 填入 RM 算法后运行基础冒烟测试
./simv +TC=tc_sanity +TXN_NUM=200 +VERBOSITY=INFO

# 2) 切换至流水线反压闭环 + 中途异步复位压力用例
./simv +TC=tc_backpressure +TXN_NUM=500 +TIMESCALE=1ns/1ps +TIMEOUT=500000 +VERBOSITY=DEBUG

# 3) 一键顺序回归所有已注册测试用例（用例间自动隔离并施加硬件异步复位）
./simv +TC=all +TXN_NUM=100 +TIMESCALE=1ns/1ps +TIMEOUT=1000000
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

脚本执行后，输出目录严格划分为 `rtl/`、`sim/`、`tb/` 三个一级目录，共计 **22 个文件**：

```text
ut_<top_module>/
├── rtl/
│   └── rtl.f                      # [编译列表] DUT RTL 源文件绝对路径列表
├── sim/
│   └── Makefile                   # [构建脚本] 默认空文件，供用户填入团队标准编译脚本
└── tb/
    ├── tb.f                       # [编译列表] TB 顶层编译单元列表（严禁重复列出已 include 的类文件）
    ├── tb_top.sv                  # [仿真顶层] 时钟/复位驱动、接口/DUT/SVA绑定例化、Watchdog、委托调度
    ├── env/
    │   ├── dut_if.sv              # [硬件接口] 0ns 复位硬件门控、inout 三态、drv_cb(#0)/mon_cb(#1step)
    │   ├── dut_pkg.sv             # [中心包]   唯一参数真源、SVA 错误计数、DPI-C 预留、统一 `include
    │   ├── dut_logger.sv          # [日志中心] 五级日志过滤、+TIMESCALE 时间格式化、惰性 `DUT_LOG_DBG 宏、错误熔断
    │   ├── dut_txn.sv             # [事务对象] rand 输入字段、输出 check_<port> 掩码、channel 通道键
    │   ├── dut_protocol.sv        # [协议收口] ★ 集中配置控制位默认值、反压驱动、输入/输出握手与冻结条件
    │   ├── dut_driver.sv          # [总线驱动] 闭环数据驱动线程 + 解耦局部 Stall 控制线程（自动防覆盖）
    │   ├── dut_stim_lib.sv        # [激励库]   基类（带进程隔离防误杀）及随机、定向、边界、翻转、突发 5 类激励
    │   ├── dut_monitor.sv         # [总线监听] 无竞争采样、无 valid_o 移位链 (set_out_latency) 与 0ps 同步事件
    │   ├── dut_rm.sv              # [参考模型] ★ 虚基类（填黄金算法）及 0拍组合、N拍流水线、K拍多周期 3 套模板
    │   ├── dut_scb.sv             # [计分板]   按 channel 分桶比对、0 事务防假 PASS、十六进制差异报表
    │   ├── dut_cov.sv             # [覆盖率]   cg_in/cg_out 解耦采样、标量翻转、有符号正负极值及数组分类
    │   └── dut_env.sv             # [环境容器] 组件例化连接、SVA 错误汇总、异步复位全局广播与恢复
    ├── sva/
    │   ├── dut_sva.sv             # [断言模块] 输出去 X/Z 检查（接入全局 g_sva_err_cnt 参与 FAIL 判定）
    │   └── dut_sva_bind.sv        # [断言绑定] bind 封装模块（已由 tb_top 自动例化，单 -top tb_top 即生效）
    └── tests/
        ├── base_test.sv           # [测试基类] 标准生命周期管理与自适应排空等待 (wait_drain)
        ├── dut_test_mgr.sv        # [用例管家] 自注册宏 `DUT_REGISTER_TEST 与 +TC=<name|all> 隔离调度
        ├── tc_sanity.sv           # [基础用例] 默认冒烟测试（组合运行定向、边界、翻转与随机激励）
        └── tc_backpressure.sv     # [压力用例] 流水线反压闭环 + 仿真中途异步复位恢复示范
```

> [!IMPORTANT]
> **`tb.f` 防重复编译原则**：所有位于 `tb/env/`（除 `dut_if.sv`、`dut_pkg.sv` 外）和 `tb/tests/` 下的 class 文件，均已通过 `dut_pkg.sv` 集中 `` `include ``。因此在 `tb/tb.f` 中只配置 `+incdir+../tb/env` 与 `+incdir+../tb/tests` 搜索路径，并严格按 **`dut_if.sv` -> `dut_pkg.sv` -> `dut_sva.sv` -> `dut_sva_bind.sv` -> `tb_top.sv`** 五个顶层编译单元顺序编译，切勿将单个 class 文件重复加入 `tb.f`。

### 各核心模块职责速查表

| 文件路径 | 核心类 / 模块 | 是否通常需用户修改 | 关键作用说明 |
| :--- | :--- | :---: | :--- |
| `rtl/rtl.f` | — | 按需（多文件时） | 默认包含顶层 DUT 文件路径；若 DUT 含有子模块或外部 RTL package，按依赖顺序加在前面。 |
| `sim/Makefile` | — | 按需 | 预留空白构建文件，可直接填入团队标准 `vcs` / `xrun` / `verdi` 目标规则。 |
| `tb/tb_top.sv` | `module tb_top` | 极少修改 | 产生时钟与上电异步复位，连接 `dut_if`、`u_dut` 并例化 `u_dut_sva_bind`（参数直接导入自 `dut_pkg` 唯一真源）。 |
| `tb/env/dut_if.sv` | `interface dut_if` | 无需修改 | 承载全部端口信号、0ns 异步复位门控、`drv_cb`（只写）/`mon_cb`（只读）及 `mon_step_ev` 0ps 同步事件。 |
| `tb/env/dut_pkg.sv` | `package dut_pkg` | 改参数/加TC时 | **DUT 参数唯一真源**；维护 `g_sva_err_cnt` SVA 失败计数器；预留 DPI-C 接口并集中管理 `` `include ``。 |
| `tb/env/dut_logger.sv` | `class dut_logger` | 无需修改 | 分级日志过滤、`+TIMESCALE` 全局时间戳格式化（`$timeformat`）、错误数熔断及惰性求值宏 `` `DUT_LOG_DBG ``。 |
| `tb/env/dut_txn.sv` | `class dut_txn` | 按需加业务约束 | 封装单笔激励与响应快照，含递增 `txn_id`、`channel` 多通道键、`check_<port>` 比对掩码。 |
| `tb/env/dut_protocol.sv` | `class dut_protocol` | **必改（填协议）** | **协议唯一收口处**：集中定义控制位默认工作电平、反压驱动、反压判定、输入/输出有效握手及流水线冻结条件。 |
| `tb/env/dut_driver.sv` | `class dut_driver` | 无需修改 | 委托 `dut_protocol` 执行闭环数据驱动与独立局部反压驱动（自动保证同拍反压引脚不被普通数据覆盖）。 |
| `tb/env/dut_stim_lib.sv` | `dut_stim_base` 等 6 类 | 按需扩展 | 内置 `disable fork` 守卫进程隔离，自动调用 `dut_protocol::apply_ctrl_defaults` 规整 5 类激励控制位。 |
| `tb/env/dut_monitor.sv` | `class dut_monitor` | 多通道时扩展 | 委托 `dut_protocol` 无竞争采样输入/输出，内置无 `valid_o` 移位链 `set_out_latency(N)` 与 `monitor_extra_channels()` 钩子。 |
| `tb/env/dut_rm.sv` | `dut_rm_base` 等 4 类 | **必改（填算法）** | 提供 0 拍组合、N 拍可冻结流水线（0ps 事件同步）、K 拍聚合三套骨架，用户只需实现 `calc_expected()`。 |
| `tb/env/dut_scb.sv` | `class dut_scb` | 无需修改 | 按 `txn.channel`（默认 `"default"`）分通道维护 `exp_q` 与 `act_q` 进行独立比对、复位清队、孤儿事务检查及十六进制差异打印。 |
| `tb/env/dut_cov.sv` | `class dut_cov` | 按需加 `cross` | 拆分为 `cg_in`（输入握手采样）与 `cg_out`（输出握手采样），自动采集标量翻转、多比特范围/极值及数组分类覆盖率。 |
| `tb/env/dut_env.sv` | `class dut_env` | 无需修改 | 组装环境并监控 `vif.wait_reset_assert()`，实现仿真中途异步复位自动清理与无缝重启。 |
| `tb/sva/dut_sva*.sv` | `module dut_sva` | 按需加协议断言 | 自动断言复位释放后所有标量/向量输出无 `X/Z` 未知态、反压期间 `valid` 不违规跌落，并通过 `bind` 挂载。 |
| `tb/tests/dut_test_mgr.sv` | `class dut_test_mgr` | 无需修改 | 维护 `static dut_test_creator registry[string]`，解析 `+TC=` 与 `+TXN_NUM=` 动态构造用例。 |
| `tb/tests/base_test.sv` | `class base_test` | 无需修改 | 串联 `build -> connect -> env.run -> wait_reset_release -> run_stim -> wait_drain -> check_and_report`。 |
| `tb/tests/tc_*.sv` | `tc_sanity` / `tc_backpressure` | **常改 / 新增用例** | 具体测试场景定义：选择匹配的 RM 子类、配置反压概率、编排多阶段激励序列或注入中途复位。 |

---

## 四、激励产生、流转、检测与统计全链路流程图

### 4.1 验证环境全局架构与数据流转图

下图完整展示了从 `tb_top` 启动、用例自注册调度、激励产生、反压闭环驱动、总线无竞争采样，直至参考模型计算、计分板比对、SVA 监测与覆盖率统计的全模块串联关系：

```mermaid
flowchart TD
    subgraph TOP["仿真顶层与调度层 (tb_top & tests)"]
        TB["tb_top.sv (时钟/上电复位产生 + Watchdog)"]
        MGR["dut_test_mgr (解析 +TC / +TXN_NUM 查找自注册表)"]
        TC["base_test / tc_sanity / tc_backpressure (编排阶段 & set_rm)"]
        STIM["dut_stim_lib (random / directed / boundary / toggle / burst_stall)"]
    end

    subgraph ENV["核心验证环境容器 (dut_env)"]
        PROTO["dut_protocol (握手/反压/控制位协议唯一收口)"]
        REQ_MBX["drv_req_mbx (有界深度 mailbox 1)"]
        DRV["dut_driver (数据驱动线程 + dut_stall_cfg 反压线程)"]
        MON["dut_monitor (输入/输出采样 + 无 valid_o 移位链)"]
        RM["dut_rm_base 多态句柄 (comb 0拍 / pipe N拍 / multicycle K拍)"]
        SCB["dut_scb 多通道计分板 (按 channel 分桶比对 + 0事务防假PASS)"]
        COV["dut_cov 功能覆盖率 (cg_in 输入握手 & cg_out 输出握手独立统计)"]
        LOG["dut_logger (五级日志过滤 & 惰性求值宏 & 错误熔断)"]
        RST_W["异步复位守护进程 (广播 on_reset 清空各组件缓存)"]
    end

    subgraph HW["硬件接口与待测设计层 (Interface, DUT & SVA)"]
        VIF["dut_if (drv_cb #0 只写 / mon_cb #1step 只读)"]
        DUT["DUT top_module (待测 RTL 硬件模块)"]
        SVA["dut_sva (u_dut_sva_bind 例化激活 & 错误计入 g_sva_err_cnt)"]
    end

    PROTO -.->|"统一协议规则"| STIM
    PROTO -.->|"统一协议规则"| DRV
    PROTO -.->|"统一协议规则"| MON
    PROTO -.->|"统一冻结规则"| RM

    TB -->|"1. run_test"| MGR
    MGR -->|"2. create & configure"| TC
    TC -->|"3. start_stim"| STIM
    STIM -->|"4. req_mbx.put(txn)"| REQ_MBX
    REQ_MBX -->|"5. 取出一笔事务"| DRV
    DRV -.->|"6b. 握手达成触发 item_done_ev (反压时挂起激励)"| STIM
    DRV -->|"6a. drv_cb 同步驱动输入与 stall_i"| VIF
    VIF <-->|"端口物理连接"| DUT
    DUT -.->|"bind 无侵入监听"| SVA
    VIF -.->|"ready_o / stall_i 反压反馈"| DRV
    VIF -->|"7. mon_cb #1step 无竞争采样"| MON
    MON -->|"8a. 有效输入握手 mon2rm_mbx"| RM
    MON -->|"8b. 有效输入握手 mon2cov_in_mbx"| COV
    MON -->|"8c. 有效输出握手 mon2scb_mbx"| SCB
    MON -->|"8d. 有效输出握手 mon2cov_out_mbx"| COV
    VIF -.->|"流水线全局 stall 冻结感知"| RM
    RM -->|"9. 期望结果 rm2scb_mbx"| SCB
    SCB -->|"10. 比对结果与失配快照"| LOG
    COV -->|"覆盖率汇总报告"| TB
    LOG -->|"全局 PASS / FAIL 汇总"| TB
    VIF -.->|"rst_assert_ev 异步复位触发"| RST_W
    RST_W -.->|"安全停驱 + 队列清零 + 释放后续跑"| ENV
```

### 4.2 单笔事务在“反压闭环 + 采样比对”下的时序生命周期

为了直观理解**反压信号如何反向挂起激励发生器**并保证 Monitor / RM / Scoreboard 严格对齐不丢不重，请参考以下时序交互流程：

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
    Note over D,IF: 第 N 拍上升沿：检测到 ready_o==0 或 stall_i==1（反压生效！）
    IF-->>D: is_backpressured() == 1'b1
    Note over S,D: Driver 保持总线数据与 valid_i 不变；不触发 item_done_ev，Stimulus 持续挂起！
    Note over M,R: Monitor 判定非有效握手不重复采样；RM 感知 stall 冻结内部移位管道！

    Note over D,IF: 第 N+k 拍上升沿：反压释放 (ready_o==1 && stall_i==0)，总线握手成功！
    IF-->>D: is_backpressured() == 1'b0
    D-->>S: 触发 -> item_done_ev，释放 Stimulus 生成下一笔 txn#2
    IF->>M: mon_cb (#1step) 采样有效输入握手
    M->>R: mon2rm_mbx.put(in_txn#1)
    M->>C: mon2cov_mbx.put(in_txn#1) -> cg_dut.sample()
    R->>R: calc_expected() 并在有效拍推进 LATENCY 级管道

    Note over IF,M: 经过 LATENCY 拍有效推进后，DUT 输出 valid_o==1
    IF->>M: mon_cb (#1step) 采样有效输出握手
    M->>C: mon2scb_mbx.put(act_txn#1)
    R->>C: rm2scb_mbx.put(exp_txn#1)（携带原始输入快照）
    C->>C: exp_txn.compare(act_txn)：一致则 match_cnt++，失配则打印十六进制对比表
```

---

## 五、用户定制修改指南与分类实战示例

工具将所有必改钩子高度收敛在 **`tb/env/dut_protocol.sv`** 与 **`tb/env/dut_rm.sv`** 两个文件中，终端生成报告置顶列出全部 **`[MUST-DO 必改项 (7)]`**（仅涉上述 2 个文件），底层基础设施文件无需手动修改。

> [!NOTE]
> 本章各小节的代码片段均以一个**假想的典型握手流水线算术模块**（含端口 `valid_i`、`ready_o`、`op_i[1:0]`、`a_i`、`b_i`、`stall_i`、`valid_o`、`result_o`、`tag_o`）为例演示定制写法；实际使用时请替换为您待测模块的真实端口名。

### 5.1 上手必改与选改清单（Checklist）

1. **【必改 1/2】在 `tb/env/dut_protocol.sv` 中集中填写协议控制信号**（共 6 个短函数，一处修改全局生效）：
   - `apply_ctrl_defaults(txn)`：固定 `valid`/`en`/`stall` 等控制信号在正常激励下的有效工作电平；
   - `drive_stall(vif, stall_val)` / `is_backpressured(vif)` / `is_pipeline_stalled(vif)`：映射反压驱动引脚与反压判定条件（遵循 **`drv_cb` 只写、`mon_cb` 只读**）；
   - `is_in_handshake(vif)` / `is_out_handshake(vif, auto_out_fire)`：填写输入与输出有效握手条件；**若 DUT 无物理 `valid_o` 引脚**，`is_out_handshake` 直接保持默认 `return auto_out_fire;`，并在测试用例中调用 `env.mon.set_out_latency(N)` 即可自动按 N 拍移位对齐！
2. **【必改 2/2】在 `tb/env/dut_rm.sv` 中补充黄金参考算法**：
   - 在 `calc_expected()` 中填入期望输出计算逻辑；
   - **关于 `dut_rm_comb` 与 `dut_rm_pipe` 的选择提示**：由于 `dut_scb` 按有效握手先后顺序进行 FIFO 队列比对，对于**按序输出（In-Order）**的任意级数流水线模块，直接使用默认的 `dut_rm_comb` 即可天然兼容流水线延迟与反压，无需重复建模延迟拍数；仅当您需要周期精确地延迟发射期望事务时才需选用 `dut_rm_pipe`。
3. **【可选】补充 `dut_txn.sv` 业务数据约束、`monitor_extra_channels()` 多输出异构通道采样、`rtl/rtl.f` 子模块列表、`dut_sva.sv` 协议断言及 `dut_cov.sv` 交叉覆盖率（`cross`）**。

---

### 5.2 不同类型激励（Stimulus）定制参考示例

#### 场景 A：为随机激励添加业务约束与派生校验字段（修改 `dut_txn.sv`）
当协议要求特定操作码范围、地址 4 字节对齐以及偶校验位自动生成时，直接在 `dut_txn.sv` 中定制：

```systemverilog
// 位于 tb/env/dut_txn.sv
constraint c_user_custom {
    // 限制操作码仅在合法编码 0~2 内取值，且权重偏向算术运算
    op_i dist { 2'b00 := 40, 2'b01 := 40, 2'b10 := 20 };
    // 防止有符号减法在特定模式下产生非法配置（示例）
    (op_i == 2'b01) -> (a_i >= b_i);
}

function void post_randomize();
    timestamp = $realtime;
    // 示例：随机化完成后自动根据数据计算奇偶校验位（若存在 parity_i 端口）
    // parity_i = ^a_i;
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

#### 场景 C：组合极值边界、翻转 Walking-1 与突发反压 + 中途异步复位（在 `tc_*.sv` 中编排）
在 `run_stim()` 中可将多种激励器串联运行，并在两段流量之间直接调用 `vif.apply_async_reset()` 验证硬件复位清理能力：

```systemverilog
virtual task run_stim();
    boundary_stim    bnd_s   = new("bnd_s");      // 覆盖全0、全1、1、Max-1、MSB 极值
    toggle_stim      tog_s   = new("tog_s");      // Walking-1 / Walking-0 快速拉满 Toggle 覆盖率
    burst_stall_stim burst_s = new("burst_s");    // 满速突发与随机高强度反压交替冲击

    // 阶段 1：极值与翻转测试（各发 50 笔）
    start_stim(bnd_s, 50);
    start_stim(tog_s, 50);

    // 阶段 2：在活跃流量中途注入持续 25ns 的异步复位，验证状态机与流水线清零
    log.info(name, "Injecting mid-simulation async reset...");
    vif.apply_async_reset(25);
    vif.wait_reset_release();

    // 阶段 3：复位释放后无缝继续运行满载突发 + 反压混合测试（数量由 +TXN_NUM 决定）
    start_stim(burst_s, txn_num);
endtask
```

---

### 5.3 不同类型检测方法（Reference Model）定制参考示例

`dut_rm.sv` 原生内置了 3 套经典检测模板，不同测试用例还可在 `build()` 中通过 `env.set_rm(...)` 自由切换：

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
    endfunction
endclass
```

#### 检测模式 2：固定延迟 + 全局反压冻结流水线检测（N-Cycle Pipeline，含内部状态同步复位清零）
适用于 1 拍或多拍流水线模块（如带 1 拍延迟、内部递增标签寄存器 `tag_o` 且受 `stall_i` 反压冻结的流水线算术模块）：

```systemverilog
class pipe_alu_rm #(int LATENCY = 1) extends dut_rm_pipe #(LATENCY);
    logic [CNT_W-1:0] ref_tag_cnt = '0; // 模拟 DUT 内部状态计数器

    function new(string name = "pipe_alu_rm");
        super.new(name, LATENCY);
    endfunction

    // 关键：当仿真中途发生异步复位时，同步清零 RM 内部的计数器状态！
    virtual function void on_reset();
        super.on_reset(); // 自动清空 LATENCY 级移位管道
        ref_tag_cnt = '0;
    endfunction

    virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);
        exp_txn = init_exp_from_in(in_txn);
        ref_tag_cnt = ref_tag_cnt + 1'b1;
        exp_txn.tag_o = ref_tag_cnt;
        case (in_txn.op_i)
            2'b00: exp_txn.result_o = in_txn.a_i + in_txn.b_i;
            2'b01: exp_txn.result_o = in_txn.a_i - in_txn.b_i;
            2'b10: exp_txn.result_o = in_txn.a_i & in_txn.b_i;
            default: exp_txn.result_o = in_txn.a_i ^ in_txn.b_i;
        endcase
    endfunction
endclass
```
然后在测试用例 `build()` 中挂载该 RM：
```systemverilog
virtual function void build();
    pipe_alu_rm #(1) rm_inst = new("pipe_alu_rm_1cyc");
    super.build();
    env.set_rm(rm_inst);
endfunction
```

#### 检测模式 3：多拍输入共同计算检测（K 拍累加 / 串转并拼包 / 滑窗滤波）
适用于需要连续接收 K 拍有效输入（或等到 `last_i == 1'b1` 帧尾标志）才输出 1 笔计算结果的模块，基于 `dut_rm_multicycle` 定制：

```systemverilog
class fir_4tap_rm extends dut_rm_multicycle #(4);
    function new(string name = "fir_4tap_rm");
        super.new(name, 4); // 每凑齐 4 拍有效输入触发一次输出计算
    endfunction

    // 若为变长分片拼包协议，可重写完成条件：凑满 4 拍 或 遇到帧尾信号即触发
    virtual function bit is_window_complete(dut_txn latest_txn);
        return (acc_buf.size() >= target_beats) /* || (latest_txn.last_i == 1'b1) */;
    endfunction

    virtual function void calc_multicycle(const ref dut_txn win[$], output dut_txn exp_txn);
        exp_txn = init_exp_from_in(win[win.size() - 1]);
        exp_txn.result_o = '0;
        foreach (win[i]) begin
            exp_txn.result_o += win[i].a_i; // 4 拍输入累加示例
        end
    endfunction
endclass
```
> [!NOTE]
> 若设计为**滑动窗口滤波**（即前 4 拍产生第 1 个输出后，后续每来 1 拍新数据就滑动产生 1 个输出），只需将 `dut_rm_multicycle::run()` 末尾的 `acc_buf.delete();` 改为 `void'(acc_buf.pop_front());` 即可由批处理窗口切换为滑动窗口！

#### 检测模式 4：无缝调用 C/C++ DPI-C 黄金算法模型
对于图像编解码、加密哈希或浮点 DSP 模块：
1. 在编译命令中加入 `+define+USE_DPI_C_MODEL` 并将 `.c`/`.cpp` 文件一并传入 VCS/Xcelium；
2. 在 `dut_pkg.sv` 中核对 `import "DPI-C" context function ...` 声明；
3. 在 `dut_rm` 的 `calc_expected()` 中直接调用 C 函数：
   ```systemverilog
   `ifdef USE_DPI_C_MODEL
       void'(c_pipe_alu_golden_calc(in_txn.a_i, exp_txn.result_o));
   `endif
   ```

#### 附：如何 3 步零侵入新增一个测试用例（无需改 `tb_top` 或 `dut_test_mgr`）
1. 在 `tb/tests/` 下新建 `tc_corner_stress.sv`，继承 `base_test` 并调用一行 `` `DUT_REGISTER_TEST(tc_corner_stress) `` 宏；
2. 在 `tb/env/dut_pkg.sv` 末尾追加一行 `` `include "tc_corner_stress.sv" ``；
3. 编译后直接通过 `./simv +TC=tc_corner_stress +TXN_NUM=1000` 运行！

---

## 六、模板变量与模板引擎参考手册

`gen_sv_ut.py` 内置严格双向契约校验：`UtContextBuilder.build()` 生成的 **45 个标量占位符**（`@@VAR_NAME@@`）与 `templates/**/*.tpl` 中引用的占位符保持 100% 一一对应，任何残留未解析的 `@@...@@` 均会直接报错中止。此外，引擎还提供 **9 个结构化上下文变量** 供用户自定义模板使用 `@@FOR` / `@@IF` / `@@IFNOT` 控制指令。

### 6.1 标量模板变量一览（共 45 个）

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
| `@@IF_DRV_CB_SIGNALS@@` | `tb/env/dut_if.sv.tpl` | `drv_cb` clocking block 内的所有驱动/反压信号声明。 |
| `@@IF_MON_CB_SIGNALS@@` | `tb/env/dut_if.sv.tpl` | `mon_cb` clocking block 内的所有采样信号声明。 |
| `@@IF_RESET_SIGS_BODY@@` | `tb/env/dut_if.sv.tpl` | `drive_reset_values()` 中将各输入与 `inout` 驱动寄存器清零的语句。 |

#### 4. 事务对象变量（7 个）

| 模板变量 | 使用模板 | 含义说明 |
| :--- | :--- | :--- |
| `@@TXN_IN_RAND_DECLS@@` | `tb/env/dut_txn.sv.tpl` | 输入端口与 `inout` (`_drv`/`_oe`) 的 `rand` 随机字段声明。 |
| `@@TXN_OUT_DECLS@@` | `tb/env/dut_txn.sv.tpl` | 输出端口字段及对应的 `bit check_<port>` 按字段比对开关声明。 |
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

### 6.2 结构化上下文变量与模板控制指令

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

## 七、常见问题与解答 (FAQ)

### Q1：生成的环境编译通过，但一跑仿真 Scoreboard 就报大量 `[SCB MISMATCH]` 且 `EXP: 0x0`？
* **原因**：为了保证生成代码 100% 开箱即编，`dut_rm.sv` 默认将所有期望输出字段安全初始化为 `'0`。
* **解决**：
  1. 若只想先看波形确认时钟/复位/激励链路通畅，直接加上 **`+BYPASS_SCB`** 运行（如 `./simv +TC=tc_sanity +TXN_NUM=20 +BYPASS_SCB`）；
  2. 正式比对时，打开 `tb/env/dut_rm.sv` 定位到 `// TODO [必改]` 填入黄金计算逻辑，并在对应 TC 的 `build()` 中通过 `env.set_rm(...)` 挂载匹配的 RM 子类。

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

### Q5：运行 `tc_backpressure` 时出现期望值与实际值错位，或仿真结束时报 `Unmatched transactions remaining (exp_q != 0)` 怎么排查？
* **排查步骤**：
  1. 检查 `tc_backpressure.sv` 中的 `PIPE_LATENCY` 是否与 DUT 真实流水线级数一致；
  2. 检查 `dut_protocol.sv` 中的 `is_in_handshake()` 与 `is_out_handshake()` 是否同时包含了反压排除条件（例如下游 `stall_i == 1` 时，`valid_o` 虽然保持为 `1`，但不应重复采样输出，必须满足 `valid_o && !stall_i`）；
  3. 检查若启用了中途异步复位（`enable_mid_reset = 1'b1`），自定义 RM 子类若有内部静态/成员变量（如包计数器、历史累加器），是否在重写的 `on_reset()` 中执行了清零并调用了 `super.on_reset()`。

### Q6：某些输出信号在特定模式下是“无关项（Don't Care）”或受字节使能 `wstrb` 掩码控制，如何避免误报失配？
* **解决**：每个输出字段在 `dut_txn` 中均内置了独立的 `bit check_<port>` 控制位。您只需在 `dut_rm.sv` 的 `calc_expected()` 中根据模式动态置 `exp_txn.check_<port> = 1'b0;` 即可精准跳过该字段比对（计分板差异表将标注 `[SKIP]`），无需修改 `dut_txn::compare_fields()`；若需按字节局部掩码比对，再覆写 `compare_fields()` 即可。

### Q7：如果发送大量激励（例如 `+TXN_NUM=100000` 或 `+TC=all`）时触发了 `[WATCHDOG] Simulation timed out` 怎么办？
* **解决**：无需重新编译，直接在仿真运行命令中调大 `+TIMEOUT`（单位 `ns`，默认 `1000000` 即 `1ms`）即可，例如追加 `+TIMEOUT=50000000`（50ms）。

### Q8：团队想统一增加自定义的记分板报表头或新的通用文件模板（如 `.gitignore`、覆盖率豁免文件），需要改 `gen_sv_ut.py` 吗？
* **不需要**。`gen_sv_ut.py` 使用 `Path.rglob("*.tpl")` 递归扫描整个 `templates/` 目录树，并且模板引擎同时支持所有 `@@VAR_NAME@@` 占位符以及 `@@FOR p IN data_inputs@@` / `@@IF has_inouts@@` / `@@IFNOT has_params@@` 等结构化控制指令。新增 `<filename>.tpl` 后即可自动按目录镜像生成。

### Q9：如果想修改 DUT 的 `parameter` 位宽（如将 `DATA_W = 16` 改为 `32`）测试不同配置，应该改哪里？
* **解决**：只需修改 **`tb/env/dut_pkg.sv`** 一处参数声明即可。`tb_top`、`dut_if`、`u_dut`、`dut_sva_bind` 与 `dut_txn` 均统一引用 `dut_pkg` 中的参数定义，确保全环境接口类型与事务字段位宽严格同步，不会发生隐式截断或虚接口类型不匹配。
