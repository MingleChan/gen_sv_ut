# 纯 SystemVerilog 模块级 UT 自动生成工具 (`gen_sv_ut`) 使用指南 Wiki

欢迎使用 **`gen_sv_ut`** —— 一款专为数字芯片前端设计与验证工程师打造的**零依赖、纯 SystemVerilog（Non-UVM）、高可扩展模块级单元测试（Unit Test, UT）自动生成工具**。只需提供顶层 RTL 文件与模块名，即可在数秒内生成一套符合 IEEE 1800-2017 标准、具备反压闭环与中途异步复位恢复能力的完整验证环境。

---

## 目录

1. [核心架构优势](#一核心架构优势)
2. [工具快速上手与使用方法](#二工具快速上手与使用方法)
3. [生成工程目录结构与全文件职责详解](#三生成工程目录结构与全文件职责详解)
4. [激励产生、流转、检测与统计全链路流程图](#四激励产生流转检测与统计全链路流程图)
5. [用户定制修改指南与分类实战示例](#五用户定制修改指南与分类实战示例)
6. [常见问题与解答 (FAQ)](#六常见问题与解答-faq)

---

## 一、核心架构优势

相较于手工搭建传统 Verilog Testbench 或动辄数千行样板代码的重量级 UVM 环境，本工具生成的纯 SV UT 架构具备以下六大核心优势：

| 维度 | 核心亮点说明 |
| :--- | :--- |
| **1. 零第三方依赖，内网即拿即用** | [gen_sv_ut.py](file:///d:/AI/gemini/gen_sv_ut/gen_sv_ut.py) **100% 仅使用 Python 3.8+ 标准库**（`re`、`argparse`、`pathlib`、`dataclasses` 等），无需安装 `jinja2`、`pyverilog` 等任何外部包，直接拷贝至离线隔离的 Linux EDA 服务器即可运行。 |
| **2. 纯 SV 轻量面向对象，零 UVM 负担** | 不依赖 UVM 库，免去宏展开与编译期开销，仿真毫秒级启动；同时完整保留 OOP 虚方法多态、去 `case` 化的**自注册工厂模式**（`` `DUT_REGISTER_TEST ``）与运行时 Plusargs 动态配置，完美兼容 VCS、UVS、Xcelium 等主流仿真器。 |
| **3. 工业级预处理与高鲁棒 RTL 解析** | 内置纯标准库迷你预处理器，支持 `-I`（`` `include ``）、`-D`（`` `define `` / `` `ifdef `` / `` `elsif `` / `` `else `` / `` `endif ``）与 `--rtl-dep`；自动剥离注释与 `(* ... *)` 属性，兼容 **ANSI / 非 ANSI**、粘性端口、`wire logic` 双修饰符、`localparam` 依赖闭包裁剪、`signed`、`inout` 三态及**多维非打包数组全展开**；支持 `--expect OUT=IN` 快速生成直通参考比对。 |
| **4. 模板分离 + `@@FOR`/`@@IF` 增强引擎** | 层次化 `.tpl` 模板库直接镜像目标目录树，在防冲突 `@@VAR_NAME@@` 基础上支持轻量级 **`@@FOR` / `@@IF` / `@@IFNOT`** 控制指令，渲染后强校验杜绝残留未替换占位符；团队新增自定义模板无需改动 Python 源码。 |
| **5. 0ns 异步复位硬件门控与防复活闭环** | `dut_if` 内置独立 `drv_cb`/`mon_cb`（`#1step`/`#1ns`）及 **`ut_enabled + ut_epoch` 0ns 硬件门控**：时钟沿间发生异步复位瞬间 0ns 将全部输入归零、`inout` 置 `'z`，且彻底阻止复位前旧写回在复位释放后“复活”；配合深度 1 邮箱 + `item_done_ev` 实现相位严格对齐的反压闭环。 |
| **6. 逐字段精细比对、精准排障与自动化自测** | `dut_txn` 为每个输出配备 `check_<port>` 动态比对开关，计分板失配时精准打印 `txn_id`、触发输入快照、逐字段 `[DIFF]/[OK]/[SKIP]` 十六进制表，并分类统计 `MISSING`（漏输出）与 `UNEXPECTED`（多输出）；配套 `tests/test_gen_sv_ut.py` 单测与跨 VCS/Xcelium/Questa 的 `tests/run_sim.py`。 |

---

## 二、工具快速上手与使用方法

### 2.1 运行环境要求
* **Python 版本**：Python 3.8 及以上（Linux / Windows / macOS 均可）。
* **EDA 仿真器**：支持 SystemVerilog IEEE 1800-2017 的主流仿真器（Synopsys VCS、UVS、Cadence Xcelium、Mentor Questa 等）。

### 2.2 Python 生成脚本命令行参数

在终端执行 `python3 gen_sv_ut.py -h` 可查看完整参数说明：

| 参数选项 | 是否必选 | 默认值 | 功能说明 |
| :--- | :---: | :--- | :--- |
| `-f`, `--dut_file` | **必选** | 无 | 待测设计（DUT）顶层 Verilog/SystemVerilog 文件路径（支持相对或绝对路径）。 |
| `-m`, `--top_module` | **必选** | 无 | DUT 顶层 `module` 名称（若单文件含多个模块，精准提取指定模块）。 |
| `-o`, `--out_dir` | 可选 | `./ut_<top_module>` | 生成的 UT 验证工程输出根目录。 |
| `-t`, `--template_dir` | 可选 | `<脚本同级目录>/templates` | 自定义层次化 `.tpl` 模板根目录路径。 |
| `--clk` | 可选 | 自动识别 | 手动指定时钟信号名（覆盖自动识别的 `clk`/`aclk`/`pclk` 等；若无时钟则创建虚拟 `tb_clk`）。 |
| `--rst` | 可选 | 自动识别 | 手动指定复位信号名（覆盖自动识别的 `rst_n`/`aresetn`/`rst` 等）。 |
| `--rst_pol` | 可选 | 按命名自动推断 | 手动强制指定复位有效极性：`low`（低有效，`negedge`）或 `high`（高有效，`posedge`）。 |
| `--in_valid` / `--out_valid` | 可选 | 自动识别 | 手动指定非标准命名的输入/输出有效握手信号名（一键同步填充 `driver`/`monitor`/`sva`）。 |
| `--out_ready` / `--out_stall` | 可选 | 自动识别 | 手动指定 DUT 输出给上游的反压信号（高有效 `ready_o` 或高有效 `full_o`/`busy_o`）。 |
| `--in_stall` / `--in_ready` | 可选 | 自动识别 | 手动指定测试平台驱动给 DUT 下游的反压信号（高有效 `stall_i` 或高有效 `ready_i`）。 |
| `-I <dir>` | 可选（可重复） | 无 | RTL 头文件搜索目录（供内置预处理器解析 `` `include ``，并自动写入 `rtl/rtl.f` 的 `+incdir+`）。 |
| `-D <NAME[=VAL]>` | 可选（可重复） | 无 | 预处理宏定义（供 `` `ifdef ``/`` `define `` 展开，并自动写入 `rtl/rtl.f` 的 `+define+`）。 |
| `--rtl-dep <file>` | 可选（可重复） | 无 | 按顺序指定需先于 DUT 编译的外部 package / 子模块 RTL 路径，自动写入 `rtl/rtl.f`。 |
| `--expect OUT=IN` | 可选（可重复） | 无 | 快速为直通/打拍/FIFO 类模块生成黄金参考赋值 `exp_txn.OUT = in_txn.IN` 并自动开启 `check_OUT=1`。 |

> [!TIP]
> **复位极性自动推断规则**：凡信号名以 `_n`、`_b`、`_l`、`_ni` 结尾，或包含 `rstn`、`resetn`、`rst_n`、`reset_n` 字样，工具自动判定为**低有效下降沿异步复位**（`negedge`）；其余复位命名自动判定为**高有效上升沿异步复位**（`posedge`）。组合逻辑模块若无时钟/复位端口，工具会自动生成仅用于 TB 节拍调度的虚拟 `tb_clk` / `tb_rst_n` 并给出 `[WARN]` 提示，不会向 DUT 例化连接多余引脚。

### 2.3 生成与仿真三步走示例

**第 1 步：一键生成 UT 验证环境**
```bash
# 基础用法（以示例流水线算术单元 pipe_alu 为例）
python3 gen_sv_ut.py -f ./examples/pipe_alu.sv -m pipe_alu -o ./ut_pipe_alu

# 进阶用法：手动覆盖非标准命名的时钟与高有效复位
python3 gen_sv_ut.py -f ./rtl/my_core.sv -m my_core -o ./ut_my_core --clk core_ck --rst por_rst --rst_pol high
```

**第 2 步：进入 `sim/` 目录编译工程（以 VCS 和 Xcelium 为例）**
```bash
cd ./ut_pipe_alu/sim

# 方式 A：使用 Synopsys VCS 编译（如需 FSDB 波形可加 +define+FSDB -P ...）
vcs -full64 -sverilog -timescale=1ns/1ps -debug_access+all \
    -f ../rtl/rtl.f -f ../tb/tb.f -top tb_top -o simv

# 方式 B：使用 Cadence Xcelium 编译并运行
xrun -64bit -sv -timescale 1ns/1ps -access +rwc \
    -f ../rtl/rtl.f -f ../tb/tb.f -top tb_top +TC=tc_sanity +TXN_NUM=200
```

**第 3 步：零改码首跑看波形与免重编译切换用例（Plusargs）**
```bash
# 0) 零改码冒烟看波形（在填写 RM 算法前，跳过计分板报错，快速确认编译/时钟/复位/激励链路通畅）
./simv +TC=tc_sanity +TXN_NUM=20 +BYPASS_SCB +DUMP_VCD

# 1) 填入 RM 算法后运行基础冒烟测试（支持免重编译动态指定 RM 类型与流水线级数）
./simv +TC=tc_sanity +TXN_NUM=200 +RM_TYPE=pipe +PIPE_LATENCY=1 +VERBOSITY=INFO

# 2) 切换至流水线反压闭环 + 中途异步复位压力用例（可用 +NO_MID_RST 临时关闭中途复位定位问题）
./simv +TC=tc_backpressure +TXN_NUM=500 +PIPE_LATENCY=1 +TIMEOUT=100000 +VERBOSITY=DEBUG +DUMP_VCD
```

### 2.4 仿真运行时命令行参数汇总（Plusargs）

| 运行时参数 | 默认值 | 作用范围 | 说明 |
| :--- | :--- | :--- | :--- |
| `+TC=<tc_name>` | `tc_sanity` | `dut_test_mgr` | 指定运行的测试用例类名；若传入未注册名称，会自动打印所有已注册可用用例列表并报错退出。 |
| `+TXN_NUM=<int>` | `100` | `dut_test_mgr` -> `base_test` | 动态控制本次测试发送的有效握手事务总数（支持任意正整数，包括 `1~3` 笔小规模单步调试）。 |
| `+BYPASS_SCB` | 关闭 | `dut_scb` | 旁路计分板比对错误检查，用于尚未编写 RM 算法时的零修改首跑与波形 bring-up。 |
| `+RM_TYPE=<type>` | `comb` | `tc_sanity` | 动态选择 `tc_sanity` 所用参考模型模板：`comb`（0拍组合）、`pipe`（N拍流水线）、`multi`（K拍累加）。 |
| `+PIPE_LATENCY=<N>` | `1` | `tc_sanity` / `tc_backpressure` | 免重编译动态覆盖 `dut_rm_pipe` 的流水线延迟级数 `N`。 |
| `+MULTI_WINDOW=<K>` | `4` | `tc_sanity` | 当 `+RM_TYPE=multi` 时，动态指定多周期累加/拼包窗口拍数 `K`。 |
| `+NO_MID_RST` | 关闭 | `tc_backpressure` | 临时关闭 `tc_backpressure` 中的仿真中途异步复位注入，便于隔离定位纯反压问题。 |
| `+TIMEOUT=<cycles>` | `200000` | `tb_top` | Watchdog 最大允许时钟周期数，超期未结束自动报超时错误并终止仿真，防止死锁挂死回归机器。 |
| `+VERBOSITY=<lvl>` | `INFO` | `dut_logger` | 日志打印级别过滤，支持 `DEBUG`、`INFO`、`WARN`、`ERROR`、`FATAL`。 |
| `+MAX_ERR=<int>` | `20` | `dut_logger` | 最大允许 `ERROR` 数量阈值，达到该阈值立即触发 `FATAL` 熔断退出。 |
| `+DUMP_VCD` / `+DUMP_FSDB` | 关闭 | `tb_top` | 开启标准 VCD 波形导出，或在定义 `` `ifdef FSDB `` 时导出 Verdi FSDB 波形。 |

---

## 三、生成工程目录结构与全文件职责详解

脚本执行后，输出目录严格划分为 `rtl/`、`sim/`、`tb/` 三个一级目录，共计 **21 个文件**：

```text
ut_<top_module>/
├── rtl/
│   └── rtl.f                      # [编译列表] DUT RTL 源文件路径列表
├── sim/
│   └── Makefile                   # [构建脚本] 默认空文件，供用户填入团队标准编译脚本
└── tb/
    ├── tb.f                       # [编译列表] TB 顶层编译单元列表（严禁重复列出已 include 的类文件）
    ├── tb_top.sv                  # [仿真顶层] 时钟/复位驱动、接口与 DUT 例化、Watchdog、委托调度
    ├── env/
    │   ├── dut_if.sv              # [硬件接口] 同步端口信号、inout 三态线网、drv_cb/mon_cb、异步复位任务
    │   ├── dut_pkg.sv             # [中心包]   参数镜像、DPI-C 预留、按依赖顺序统一 `include 所有类文件
    │   ├── dut_logger.sv          # [日志中心] 五级日志过滤、时间戳格式化、错误计数与熔断控制
    │   ├── dut_txn.sv             # [事务对象] rand 输入字段、输出字段、约束块、clone/copy/compare/sprint
    │   ├── dut_driver.sv          # [总线驱动] 闭环数据驱动线程 + 解耦局部 Stall 控制线程 (dut_stall_cfg)
    │   ├── dut_stim_lib.sv        # [激励库]   基类及随机、定向、极值边界、翻转 Walking-1、突发反压 5 类发生器
    │   ├── dut_monitor.sv         # [总线监听] 输入/输出有效握手无竞争采样，分发事务至 RM / SCB / COV
    │   ├── dut_rm.sv              # [参考模型] 虚基类及 0拍组合、N拍反压冻结流水线、K拍多周期聚合 3 套模板
    │   ├── dut_scb.sv             # [计分板]   期望与实际队列自动比对、孤儿事务检查、十六进制差异报表
    │   ├── dut_cov.sv             # [覆盖率]   自动构建标量翻转及向量全0/全1/中间值边界 covergroup
    │   └── dut_env.sv             # [环境容器] 组件例化连接、多态 set_rm() 切换、异步复位全局广播与恢复
    ├── sva/
    │   ├── dut_sva.sv             # [断言模块] 输出信号去 X/Z 检查、反压期间 valid 稳定性断言及自定义扩展
    │   └── dut_sva_bind.sv        # [断言绑定] 使用 SV bind 语法将 dut_sva 无侵入挂载至 DUT
    └── tests/
        ├── base_test.sv           # [测试基类] 标准生命周期 (build/connect/run_stim/wait_drain) 管理
        ├── dut_test_mgr.sv        # [用例管家] 静态关联数组注册表、自注册宏 `DUT_REGISTER_TEST 与 Plusargs 分发
        ├── tc_sanity.sv           # [基础用例] 默认冒烟测试（组合运行定向、边界、翻转与随机激励）
        └── tc_backpressure.sv     # [压力用例] 多态切换流水线 RM + 反压闭环 + 仿真中途异步复位恢复示范
```

> [!IMPORTANT]
> **`tb.f` 防重复编译原则**：所有位于 `tb/env/`（除 `dut_if.sv`、`dut_pkg.sv` 外）和 `tb/tests/` 下的 class 文件，均已通过 `dut_pkg.sv` 集中 `` `include ``。因此在 `tb/tb.f` 中只配置 `+incdir+../tb/env` 与 `+incdir+../tb/tests` 搜索路径，并严格按 **`dut_if.sv` -> `dut_pkg.sv` -> `dut_sva.sv` -> `dut_sva_bind.sv` -> `tb_top.sv`** 五个顶层编译单元顺序编译，切勿将单个 class 文件重复加入 `tb.f`。

### 各核心模块职责速查表

| 文件路径 | 核心类 / 模块 | 是否通常需用户修改 | 关键作用说明 |
| :--- | :--- | :---: | :--- |
| `rtl/rtl.f` | — | 按需（多文件时） | 默认包含顶层 DUT 文件路径；若 DUT 含有子模块或外部 RTL package，按依赖顺序加在前面。 |
| `sim/Makefile` | — | 按需 | 预留空白构建文件，可直接填入团队标准 `vcs` / `xrun` / `verdi` 目标规则。 |
| `tb/tb_top.sv` | `module tb_top` | 极少修改 | 产生时钟与上电异步复位，连接 `dut_if` 与 `u_dut`，运行 Watchdog，并仅通过 `dut_test_mgr::run_test()` 启动测试（内部无任何 `case` 分支）。 |
| `tb/env/dut_if.sv` | `interface dut_if` | 极少修改 | 承载全部端口信号，通过单驱动源 `drv_cb` 驱动同步输入与复位初值（彻底杜绝 VCS `Error-[ICPSD]` 多驱动冲突），单独暴露异步复位信号及 `apply_async_reset()` 任务。 |
| `tb/env/dut_pkg.sv` | `package dut_pkg` | 新增 TC / DPI 时 | 镜像 DUT 参数使位宽表达式在所有类中直接可见；预留 `USE_DPI_C_MODEL` C 接口；集中管理 `` `include ``。 |
| `tb/env/dut_logger.sv` | `class dut_logger` | 无需修改 | 统一格式化打印时间戳与模块标签，统计各等级消息数并在错误超限时自动熔断。 |
| `tb/env/dut_txn.sv` | `class dut_txn` | **常改（加约束）** | 封装单笔激励与响应快照，自带递增 `txn_id`、`idle_cycles` 气泡控制及字段级拷贝与比对。 |
| `tb/env/dut_driver.sv` | `class dut_driver` | **核对握手/反压** | `drive_data_loop()` 负责闭环发送有效数据并在反压时保持总线不变；`drive_stall_loop()` 独立控制下游局部反压引脚。 |
| `tb/env/dut_stim_lib.sv` | `dut_stim_base` 等 6 类 | 按需扩展 | 提供 `send_txn()` 闭环发送阻塞与中途复位中断重同步机制，内置 5 种开箱即用激励发生器。 |
| `tb/env/dut_monitor.sv` | `class dut_monitor` | **核对有效握手** | 在 `mon_cb`（`#1step` 采样点）无竞争提取有效输入送往 RM/COV，提取有效输出送往 SCB。 |
| `tb/env/dut_rm.sv` | `dut_rm_base` 等 4 类 | **必改（填算法）** | 提供 0 拍组合、N 拍可冻结流水线、K 拍聚合三种黄金参考模型骨架，用户填入核心算法即可完成闭环校验。 |
| `tb/env/dut_scb.sv` | `class dut_scb` | 无需修改 | 维护 `exp_q` 与 `act_q` 进行逐笔比对、复位清队、结束时孤儿事务检查及失配详情打印。 |
| `tb/env/dut_cov.sv` | `class dut_cov` | 按需加 `cross` | 自动采集每个标量的 `0/1` 翻转与每个多比特向量的全0/全1/中间值覆盖率，支持补充交叉覆盖。 |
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
        REQ_MBX["drv_req_mbx (有界深度 mailbox 1)"]
        DRV["dut_driver (数据驱动线程 + dut_stall_cfg 反压线程)"]
        MON["dut_monitor (输入握手采样线程 + 输出握手采样线程)"]
        RM["dut_rm_base 多态句柄 (comb 0拍 / pipe N拍冻结 / multicycle K拍)"]
        SCB["dut_scb 计分板 (exp_q vs act_q 比对 + 十六进制差异定位)"]
        COV["dut_cov 功能覆盖率 (cg_dut 翻转与极值边界统计)"]
        LOG["dut_logger (五级日志过滤 & 错误数熔断)"]
        RST_W["异步复位守护进程 (广播 on_reset 清空各组件缓存)"]
    end

    subgraph HW["硬件接口与待测设计层 (Interface, DUT & SVA)"]
        VIF["dut_if (drv_cb #1ns / mon_cb #1step / apply_async_reset)"]
        DUT["DUT top_module (待测 RTL 硬件模块)"]
        SVA["dut_sva (bind 实时检查输出 X/Z & 握手稳定性)"]
    end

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
    MON -->|"8b. 有效输入握手 mon2cov_mbx"| COV
    MON -->|"8c. 有效输出握手 mon2scb_mbx"| SCB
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

生成环境已经将端口连接、位宽参数、事务拷贝打印、计分板对比表、基础断言与覆盖率全部填充完毕。拿到生成的工程后，只需在代码中全局搜索 **`// TODO [用户修改]`** 即可定位所有协议定制点。

### 5.1 上手必改与选改清单（Checklist）

1. **【必改】补充参考模型核心算法**（`tb/env/dut_rm.sv`）：在 `calc_expected()`（单拍/流水线）或 `calc_multicycle()`（多拍聚合）中填入 DUT 的业务逻辑期望计算公式（否则期望输出默认为 `'0`）。
2. **【必核对】握手与反压有效判定条件**（`tb/env/dut_driver.sv`、`dut_monitor.sv`、`dut_rm.sv`）：
   - 若 DUT 采用标准命名（如 `valid_i`、`ready_o`、`stall_i`、`valid_o`），工具**已自动生成完整布尔表达式**，核对无误即可直接使用；
   - 若 DUT 使用特殊自定义握手信号名（如 `cmd_vld`、`pipe_rdy_n`），请微调 `is_backpressured()`、`is_in_handshake()`、`is_out_handshake()` 与 `is_pipeline_stalled()`。
3. **【推荐】添加输入协议合法性约束**（`tb/env/dut_txn.sv`）：在 `constraint c_user_custom` 中约束非法操作码、地址对齐或包长范围。
4. **【推荐】在用例中选择匹配的 RM 模板与流水线级数**（`tb/tests/tc_sanity.sv`、`tc_backpressure.sv`）：例如将 `PIPE_LATENCY` 设为 DUT 的真实流水线级数。
5. **【可选】补充 `rtl/rtl.f` 子模块列表、`sim/Makefile` 编译脚本、`dut_sva.sv` 协议级时序断言及 `dut_cov.sv` 交叉覆盖率（`cross`）**。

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
适用于 1 拍或多拍流水线模块（如本仓库示例 [pipe_alu.sv](file:///d:/AI/gemini/gen_sv_ut/examples/pipe_alu.sv)，带 1 拍延迟、内部递增标签寄存器 `tag_o` 且受 `stall_i` 反压冻结）：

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

## 六、常见问题与解答 (FAQ)

### Q1：生成的环境编译通过，但一跑仿真 Scoreboard 就报大量 `[SCB MISMATCH]` 且 `EXP: 0x0`？
* **原因**：为了保证生成代码 100% 开箱即编，`dut_rm.sv` 默认将所有期望输出字段安全初始化为 `'0`。
* **解决**：
  1. 若只想先看波形确认时钟/复位/激励链路通畅，直接加上 **`+BYPASS_SCB`** 运行（如 `./simv +TC=tc_sanity +TXN_NUM=20 +BYPASS_SCB +DUMP_VCD`）；
  2. 正式比对时，打开 `tb/env/dut_rm.sv` 定位到 `// TODO [用户修改]` 填入黄金计算逻辑，并可通过 `+RM_TYPE=pipe +PIPE_LATENCY=1` 直接切换流水线延时模型。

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
  2. 检查 `dut_monitor.sv` 中的 `is_in_handshake()` 与 `is_out_handshake()` 是否同时包含了反压排除条件（例如下游 `stall_i == 1` 时，`valid_o` 虽然保持为 `1`，但不应重复采样输出，必须满足 `valid_o && !stall_i`）；
  3. 检查若启用了中途异步复位（`enable_mid_reset = 1'b1`），自定义 RM 子类若有内部静态/成员变量（如包计数器、历史累加器），是否在重写的 `on_reset()` 中执行了清零并调用了 `super.on_reset()`。

### Q6：某些输出信号在特定模式下是“无关项（Don't Care）”或受字节使能 `wstrb` 掩码控制，如何避免误报失配？
* **解决**：每个输出字段在 `dut_txn` 中均内置了独立的 `bit check_<port>` 控制位。您只需在 `dut_rm.sv` 的 `calc_expected()` 中根据模式动态置 `exp_txn.check_<port> = 1'b0;` 即可精准跳过该字段比对（计分板差异表将标注 `[SKIP]`），无需修改 `dut_txn::compare_fields()`；若需按字节局部掩码比对，再覆写 `compare_fields()` 即可。

### Q7：如果发送大量激励（例如 `+TXN_NUM=100000`）时触发了 `[WATCHDOG] Simulation timed out` 怎么办？
* **解决**：无需重新编译，直接在仿真运行命令中调大超时周期参数即可，例如追加 `+TIMEOUT=2000000`。

### Q8：团队想统一增加自定义的记分板报表头或新的通用文件模板（如 `.gitignore`、覆盖率豁免文件），需要改 `gen_sv_ut.py` 吗？
* **不需要**。`gen_sv_ut.py` 使用 `Path.rglob("*.tpl")` 递归扫描整个 `templates/` 目录树，并且模板引擎同时支持所有 `@@VAR_NAME@@` 占位符以及 `@@FOR p IN data_inputs@@` / `@@IF has_inouts@@` / `@@IFNOT has_params@@` 等结构化控制指令。新增 `<filename>.tpl` 后即可自动按目录镜像生成。

### Q9：升级工具或修改自定义模板后，如何快速回归验证工具自身没有改坏？
* **两级自动化自测**：
  1. **离线 Python 单测（无需仿真器）**：`python3 -m unittest discover -s tests -v`（运行 [test_gen_sv_ut.py](file:///d:/AI/gemini/gen_sv_ut/tests/test_gen_sv_ut.py)，校验占位符 100% 对齐、预处理器 `-I`/`-D`、多维数组、0ns 复位门控与 `@@FOR`/`@@IF` 引擎）。
  2. **跨商业仿真器端到端回归**：`python3 tests/run_sim.py --sim vcs`（亦支持 `xcelium` / `questa`，自动验证 `+BYPASS_SCB`、直通黄金比对、反压与中途复位、故障注入报错及 Watchdog）。
