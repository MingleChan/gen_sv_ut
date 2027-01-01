# 从一份 RTL 和一个被动检查器开始

在 SVUT Studio 选择 **从 DUT 新建工程**，打开一个 RTL 文件，点击 **已有 RM / Checker？**。也可通过 **工程 → 协议激励快速配置** 打开向导，或运行 `svut-studio --protocol`。激励、驱动、端口观察、并发断言、功能覆盖和测试台都由 `svut` 生成。工程师提供可单独导入的 RTL 和描述功能预期的被动 RM 或 Checker。

## 先跑一个例子

1. 在向导中选择 [axis_pack.v](../examples/own_dut/rtl/axis_pack.v) 和 [axis_pack.sv](../examples/own_dut/rm/axis_pack.sv)，填写一个尚不存在的输出目录。
2. 保持「自动识别协议」。确认显示「AXI4-Stream · 字宽转换」和 11/11 个端口，复位低有效。下拉框只列出方向相符的信号。遇到同分、缺失或误识别时，选定接口模板再改绑具体端口。
3. 保持混合回归，默认 `count=256`、`burst=8`、`stall=4`。源端会完成已开始的帧，本例实际发送 258 拍。收端交替拉低和拉高 READY。勾选「要求全部适用覆盖点命中」，点 **生成并仿真**。
4. 结果应有 1,204 次 RM 比对、3/3 条已触发且通过的断言、5/5 个功能点。点「打开结果目录」核查文件。点「仅生成环境」会跳过仿真。首次生成会建立协议工程，同工程后续操作自动写入 `runs/` 下的新目录。

只需要生成时无需仿真器。仿真使用完整安装的 Verilator 5.054 和同版 `verilator_coverage`、Make、C++20 工具链。Studio 与 `svut` 放在同一目录，两个 Verilator 可执行文件须在 PATH 中。仅对可信的本地 RTL 和检查器执行仿真。

## 从首错到覆盖补测

- **查看结果**　进入「运行记录与覆盖补测」。先区分运行失败、RM 比对失败、断言失败和覆盖未满。结果仅对应选中记录。Verilator 冒烟标为 LIMITED，不提供正式签核。仅生成验证环境或计算选测范围均为未执行。
- **定位问题**　选择「首错与缺口」查看原始属性名或首个 RM 不符字段、时间和可用的期望与实测值。生成的 `CHECK` 宏和 SVA 失败时打印最多 12 个检查前的下降沿样本，可在「首错前采样」中按列对照。「运行时 RTL」保留对应的只读版本。未采集的采样点不会补画。
- **修改与复测**　点「保存为回归」给当前记录加星。用编辑器修复 RTL 后点「同种子复测」，按保存的端口、时序、种子和策略重新识别、编译、运行。接口或常量驱动改变时返回核对。点「重放快照」按保存的 RTL 和 RM 再生成并运行，可验证旧故障。两种操作都保留父运行。用「工程 → 协议工程与历史回归」、向导的「打开历史工程」或 `svut-studio --protocol 工程目录` 重新打开。只对可信的本地工程执行仿真。
- **复现漏测并补足**　用 `rv_slice.v` 和 `rv_slice.sv`，选连续传输、事务数 3，开启严格覆盖。运行后能看到阻塞、保持等缺口。点「预览补测」，确认缺口和恢复的混合策略、反压、间隔与样本数量，再点「生成并仿真」。相同配置已经跑过混合策略时会建议增加样本、改变种子。预览不执行，父记录保持原判。仅当同版 RTL、检查器和相同检查范围的子运行有真实检查且全部适用点命中，才将目标记录为已补齐。不会跨版本累加数字。采样仍不足时应继续检查实际可达性和参数。
- **核对证据**　每次运行的 `studio.json` 记录文件摘要和父记录，补测另含 `targets`、`closed`、`same_scope`。加星后 `regression.json` 引用原记录。禁止手改原件，复测通过新目录保留版本。命令行单例仍要求指定新目录。

## 命令行复现

以下命令在源码根目录执行。已安装可执行程序时可跳过构建。

```bash
cmake -S . -B build -DSVUT_GUI=ON -DBUILD_TESTING=OFF
cmake --build build --target svut_studio -j 4
export PATH="$PWD/build:$PATH"
svut protocol list
svut protocol detect examples/own_dut/rtl/axis_pack.v
svut protocol generate examples/own_dut/rtl/axis_pack.v examples/own_dut/rm/axis_pack.sv out/preview
svut protocol run examples/own_dut/rtl/axis_pack.v examples/own_dut/rm/axis_pack.sv out/axis \
  --execute --strict --verilator "$(command -v verilator)" \
  --coverage-tool "$(command -v verilator_coverage)"
python3 -B examples/own_dut/run.py --run --jobs 4 --out out/ut22
```

构建 Studio 需要 Qt 6.2 以上的 Widgets 和 Concurrent 开发包。仅构建命令行可设 `-DSVUT_GUI=OFF`，目标改为 `svut`。批量运行需要 Python 3，单例生成和仿真由原生程序完成。

## 可选模板与约束

`svut protocol list` 输出模板 ID、角色名和相对于 DUT 的方向。当前 31 个模板含协议变体和设计类模板。同一协议可能对应多个模板。

| 接口 | 模板 ID | 典型行为或约束 |
|---|---|---|
| APB3 / APB4 | `apb3`、`apb4` | Setup、Access、等待、读写、错误应答。APB4 支持 PSTRB，可接 PPROT |
| AXI4-Lite | `axi_lite` | 32 或 64 位，从设备，独立 AW/W 握手，单笔在途，读写应答反压 |
| AXI4 | `axi4` | 从设备，全宽对齐，FIXED、INCR、WRAP，4 KiB 边界，按 ID 跟踪在途事务和返回顺序，校验 RLAST。先写后读，支持不同 ID 乱序应答 |
| AXI4-Stream | `axis`、`axis_sink`、`axis_source`、`axis_width` | 带 KEEP、LAST 的双向数据路径、单向接收或发送，以及输入无 KEEP 的二合一打包，覆盖帧尾和反压 |
| AHB-Lite / Wishbone | `ahb_lite`、`wishbone` | AHB-Lite 单拍 NONSEQ，地址和数据相差一拍。Wishbone Classic 读写、选通、错误和撤销 |
| 握手 | `ready_valid`、`fallthrough`、`request`、`req_ack`、`start_done` | 弹性流水或确认一拍直传，带 flush 的旁路，带期限的请求发起，DUT 应答，启动、忙和完成 |
| FIFO / RAM | `fifo`、`ram_be`、`sram` | 同步前显队列、字节使能简单双口 RAM、单口同步 SRAM |
| 串行 | `spi_master`、`uart_tx`、`i2c_target`、`serial` | SPI Mode 0 主机、带 baud_tick 的 UART 8N1 发送、分离 SDA 输入和下拉使能的 I²C 从设备单字节读写、串并转换 |
| 计算与控制 | `arbiter`、`timer`、`pwm`、`edge`、`mac`、`divider`、`saturate`、`encode`、`shift` | 两路轮询、定时、8 拍 PWM、边沿、两级乘加、迭代除法、饱和加减、优先编码、桶形移位 |

### 调整激励

| 向导字段 | 命令行 | 行为 |
|---|---|---|
| 接口和端口 | `--profile ID --map 角色=实际端口` | `--map` 可重复。举例 `--profile ready_valid --map s_data=payload_i` |
| 握手时序 | `--rv-mode elastic` 或 `--rv-mode registered` | Ready/Valid 默认检查双向保持、输出来源和一入一出的排空，顺序与功能由被动 RM 核对。显式确认一拍直传才额外启用 `ap_push` |
| 复位极性 | `--reset auto\|low\|high` | 依名称推断，可强制指定。对 RM 和断言统一成低有效 `rst_n` |
| 数据与时序 | `--pattern mixed\|continuous\|random\|boundary\|exception` | 混合、连续、按种子随机、边界值、长停顿或协议异常。各模板实现适用的行为 |
| 事务与随机性 | `--count 256 --seed 107` | 代表事务或循环数，某些模板还会填充、排空、完成尾包或执行边界序列。混合模式下组合输入总宽度不超过 18 位和总操作数不超过 16 位的除法自动穷举 |
| 间隔与超时 | `--gap 1 --stall 4 --timeout 512` | 空闲或串行等待拍数、下游最大反压拍数、等待进度上限。时钟周期固定为 10 ns |
| 访存 | `--access both\|read\|write --base 0x0` | APB、AHB-Lite、Wishbone、AXI 的读写方向和 32 位起始地址。AXI4 起址为 4 KiB 对齐的页基址，其他按数据宽度对齐，Wishbone 按字寻址 |
| 包与突发 | `--burst 8 --burst_kind 1 --outstanding 4` | AXI4 的 0、1、2 分别代表 FIXED、INCR、WRAP。WRAP 支持 2、4、8、16 拍。ID 空间必须足够。流接口只用包长 |
| 深度、期限、从地址 | `--depth 4 --deadline 4 --address 80` | 分别用于 FIFO 或 RAM、请求应答和 7 位 I²C 地址 |

连续或只读等定向仿真可能不经过全部场景。未勾选严格覆盖时，`passed` 表示编译、仿真、比对和已执行断言通过。`full` 和 `missing` 显示覆盖完成情况。22 例验收始终开启 `--strict`，任何未命中的适用断言触发、功能点或可测 DUT 计数器都判失败。

### APB 适用覆盖

识别时对简单单模块中的直接常量连续赋值做保守检查。`PREADY` 恒为 1 时等待类目标不适用。`PSLVERR` 恒为 0 时错误读写目标不适用。常量引脚的两种翻转方向都单列，包括初始赋值已计数的边沿。证明保存在 `protocol.json` 的 `constants`，并为每个常量生成需实际触发的额外断言。未证明的情况仍计入验收，单次没有观测到等待或错误不能作为依据。

`report.json` 的 `raw_coverage`、`raw_missing` 和 `raw_full` 保存原始口径，`coverage`、`missing` 和 `full` 表示适用范围。`not_applicable` 逐点列出依据和实际命中状态。若要全部计入，勾选「将恒定输出相关点也计入严格验收」或传入 `--strict --require-raw`，零等待 APB 示例应报告未覆盖。

## RM 接口

检查器使用单个 `module svut_rm`，通过规范角色名声明所需的输入端口，维护 `integer checks=0;`。内置宏 `CHECK` 使用四态不等比较，首次不符即报告实例、时间、表达式、期望与实测值并终止仿真，成功时自动累计比对数。下面是检查 Ready/Valid 寄存级的例子，实际示例还包含数据记分板。

```systemverilog
module svut_rm(input clk, rst_n, s_ready, m_valid, m_ready);
    integer checks=0;
    always @(posedge clk) if (rst_n) begin
        `CHECK(s_ready, !m_valid || m_ready)
    end
endmodule
```

RM 使用同一上升沿采样。Driver 在采样沿后更新输入。没有原生时钟的组合逻辑也有验证时钟。端口匹配基于方向、名称、常用前后缀和别名，检查控制信号与相关总线宽度。多个同分端口、未绑定输入和无法解析的端口位宽需要处理后再生成。模板描述的是特定时序契约，端口名本身不能证明数据语义、延迟、FIFO 深度或寄存器地址映射，需由工程师核对。

## 生成内容与排错

| 输出文件 | 用途 |
|---|---|
| `protocol.json` | 模板、参数、绑定、源文件摘要和预期覆盖名称 |
| `tb.sv`、`driver.sv`、`stimulus.svh` | 顶层连线、时钟、复位、看门狗和协议驱动序列 |
| `monitor.sv`、`user_rm.sv` | 采样接口、累计周期与协议事件、实例化提供的被动 RM 原件 |
| `assertions.sv`、`coverage.svh` | 绑定到 Monitor 的并发断言、触发覆盖和独立功能点 |
| `report.json`、`inspect.json`、`session/` | 实测命中、遗漏、核验结果、编译与运行日志、原始 `coverage.dat` 和快照 |

失败时可从 `failure.json` 的 `first_error` 查看首个仿真错误，详细信息见 `session/compile.log` 和 `session/runtime.log`。若编译前即被拒绝，检查文件路径、端口、参数和工具版本。仿真失败时可能没有 `report.json`。成功后可从 `session/manifest.json` 核对仿真仅使用原始 RTL 与上表七份生成或复制的 HDL 文件。`project/` 用于关联 RTL 来源及原生覆盖核验。

当前向导适合单个独立 RTL 文件、简单定宽端口、单时钟和独立被动 SV 检查器。尚不处理多文件依赖、任意复合协议、接口数组、任意拍延迟和完整协议 VIP 的全部可选信号。对缺少等待、错误或反压的设计，个别覆盖目标可能不可达。请按设计规格核对 `missing`，避免将未触发当作通过。覆盖率描述的是指定采样点和本轮仿真，未作形式签核。
