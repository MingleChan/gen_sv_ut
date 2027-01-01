# 从一份 RTL 和一个被动检查器开始

下文仿真、严格复查和覆盖统计使用 OPEN 版。若现场只有 UVS 和 UVD，请按[离线交付](OFFLINE_EDITIONS.md)操作，核对协议计数后在 UVD 中复核代码覆盖。

在 SVUT Studio 选择 **从 DUT 新建工程**，打开 RTL 文件或 `.f` 清单，点击 **已有 RM / Checker？**。也可通过 **工程 → 协议激励快速配置** 打开向导，或运行 `svut-studio --protocol`。激励、驱动、端口观察、并发断言、功能覆盖和测试台都由 `svut` 生成。工程师提供 RTL、构建该设计所需的依赖，以及描述预期行为的独立被动 RM 或 Checker。

## 先跑一个例子

1. 在向导中选择 [axis_pack.v](../examples/own_dut/rtl/axis_pack.v) 和 [axis_pack.sv](../examples/own_dut/rm/axis_pack.sv)，填写一个尚不存在的输出目录。
2. 保持「自动识别协议」。确认显示「AXI4-Stream · 字宽转换」和 11/11 个端口，复位低有效。下拉框只列出方向相符的信号。遇到同分、缺失或误识别时，选定接口模板再改绑具体端口。
3. 保持混合回归，默认 `count=256`、`burst=8`、`stall=4`。源端会完成已开始的帧，本例实际发送 258 拍。收端交替拉低和拉高 READY。勾选「要求全部适用覆盖点命中」，点 **生成并仿真**。
4. 结果应有 1,204 次 RM 比对、4/4 条已触发且通过的断言、5/5 个功能点。点「打开结果目录」核查文件。点「仅生成环境」会跳过仿真。首次生成会建立协议工程，同工程后续操作自动写入 `runs/` 下的新目录。

只需要生成时无需仿真器。仿真使用完整安装的 Verilator 5.054 和同版 `verilator_coverage`、Make、C++20 工具链。Studio 与 `svut` 放在同一目录，默认严格验收还需要 Icarus Verilog（已测 12.0）的 `iverilog` 和 `vvp`。所有工具都须在 PATH 中。仅对可信的本地 RTL 和检查器执行仿真。

## 多文件与控制总线加数据流

在普通导入窗口选择 [apb.f](../examples/own_dut/projects/apb.f) 和 [apb_checker.sv](../examples/own_dut/projects/apb_checker.sv)。也可选择 [axi.f](../examples/own_dut/projects/axi.f) 和 [axi_checker.sv](../examples/own_dut/projects/axi_checker.sv)。这两组使用嵌套清单、头文件、宏、参数和独立的流水级。向导自动匹配控制总线与 Ready/Valid。共享一个时钟和复位，默认从地址 0 编程。

1. 首次识别会读取工程依赖。若存在多个顶层，在「顶层模块」指定名称后重新识别。参数覆盖填写 `W=8`，多项用逗号分开。修改端口宽度时也要调整 RM，工具会拦截截断式连接。
2. 核对端口、位宽、复位极性和「RM 必检条件」。悬停可看完整条件。附加输出按原名交给 RM，默认在每个有效时钟沿检查。接口或常量驱动变化时需重新审阅。
3. 保持混合策略。驱动先遍历总线地址，再写配置并读回。配置事务报错会停止，避免带无效配置发送数据。组合场景还会让一笔数据在反压中复位，重新配置后发送新的序列。RM 独立维护寄存器和数据队列，检查丢失、重复、错误响应及跨复位残留。
4. 运行版文件位于 `source/`。`protocol.json` 中的 `inputs` 记录源文件、清单和头文件的摘要。`source/replay.f` 保存展开后的相对路径，供快照重放。工作区路径和快照路径单独保存。输入移动后可用「重定位」选择当前清单和检查器，再按原配置复测。

`.f` 解析复用通用工程的 `-f`、`-F`、`+incdir+`、`+define+` 规则。以下命令从仓库根目录执行，参数和顶层在本例可省略。

```bash
svut protocol detect examples/own_dut/projects/apb.f --top apb_stream -P W=8
svut protocol run examples/own_dut/projects/apb.f examples/own_dut/projects/apb_checker.sv out/apb-flow \
  --top apb_stream -P W=8 --execute --strict --verilator "$(command -v verilator)" \
  --coverage-tool "$(command -v verilator_coverage)"
```

## 组合接口和事务编排

1. 打开 [control_dual.f](../examples/own_dut/ip/control_dual.f) 和 [control_dual.sv](../examples/own_dut/ip/control_dual.sv)，选择 **组合与编排**。检查 APB4、第一路 Ready/Valid 和后缀为 `_b` 的第二路 Ready/Valid。自动识别按一组完整信号匹配。可手动添加实例，在主表中改绑实际端口。RM 端口使用前缀、规范角色名、后缀拼成的名称，共用 `clk` 和 `rst_n`。
2. 表内接口按 0 起算。按执行顺序添加事务，用「上移」「下移」调整。可设置数据、周期、APB 地址和字节选通，支持十进制和 `0x`，数值最多 64 位。每个事务的接口、位宽及动作会在生成前检查。默认执行表内事务后再运行回归。勾选「仅运行表中事务」可以观察短序列遗漏了什么。
3. 应用后核对端口，运行后从 `protocol.json` 的 `interfaces`、`steps` 和 `session/runtime.log` 的 `SVUT_STEP` 逐条复核。默认组合先完成 APB 或 AXI-Lite 控制访问，再按不同配置并行驱动其余接口。独立数据通道分别产生向量和反压。对于精确的寄存器语义、数据变换、跨通道顺序，须在 RM 中编写期望。
4. 若只需定向重跑，选中缺口后点击「预览补测」。有对应事务建议时可重新打开编排表，调整数据或反压长度。例如缺少 `bin_config_96` 时，建议写入、读回配置 `0x96` 并发送探测数据。工具同时保留混合回归。`report.json` 中 `proposals` 记录建议，`studio.json` 中 `comparison_delta` 和 `checked_delta` 分别记录同范围 RM 比对数与各字段已检数的净变化。命中情况由子运行实际计数决定。

以下命令从同一对输入生成双路计划。第二路先反压七拍，第一路随后发送一笔。`--plan-only` 适用于短序列诊断。

```bash
svut protocol generate examples/own_dut/ip/dual_rv.v examples/own_dut/ip/dual_rv.sv out/two-rv \
  --interfaces '[{"type":"ready_valid"},{"type":"ready_valid","suffix":"_b"}]' \
  --steps '[{"op":"stall","index":1,"value":"0x39","cycles":7},{"op":"send","index":0,"value":"0x96"}]'
```

| 动作 | 目标和参数 |
|---|---|
| `send`、`stall`、`cancel`、`flush` | 数据流发送一笔、反压后交付、在途复位、同步冲刷。`flush` 要求绑定对应输入 |
| `program` | APB 或 AXI4-Lite 的基地址写后读回。组合模板对实际读回的配置低字节与输出交付做交叉覆盖 |
| `read`、`write` | APB 对齐访问，`address` 为字节地址，`lanes` 为 PSTRB 位图，省略时写入所有字节 |
| `fill`、`drain` | 同步 FIFO 填充、排空 |
| `reset`、`wait`、`exercise`、`parallel` | 公共复位、等待指定拍数、运行选中接口、运行所有接口 |

接口表支持 1 至 16 个共用时钟与复位的实例，可重复选用 `svut protocol list` 中 `composable=true` 的 25 种模板。计划最多 64 步。时钟与复位、事务数、基地址、FIFO 深度等参数在一次回归内共享。自动识别不确定时，请特别检查每路信号是否属于同一通道。多时钟样例 [async_fifo](../examples/own_dut/ip/async_fifo.v) 使用专用模板，写读周期分别为 10 ns、16 ns。

## 从首错到覆盖补测

- **查看结果**　进入「运行记录与覆盖补测」。先区分运行失败、RM 比对失败、断言失败和覆盖未满。结果仅对应选中记录。Verilator 冒烟标为 LIMITED，不提供正式签核。仅生成验证环境或计算选测范围均为未执行。
- **定位问题**　选择「首错与缺口」查看原始属性名或首个 RM 不符字段、时间和可用的期望与实测值。生成的 `CHECK` 宏和 SVA 失败时打印最多 32 个检查前的下降沿样本，可在「首错前采样」中按列对照。点击单元格查看前后采样值，双击信号跳到运行版顶层端口。`prior_cycles` 和 `prior_transfers` 分别是采样前已完成的有效周期和协议事件数，组合场景计数据面输入握手。「运行时源码」可切换顶层、子模块、RM 和生成文件的只读版本。未采集的采样点不会补画。
- **修改与复测**　点「保存为回归」给当前记录加星。用编辑器修复 RTL 后点「同种子复测」，按保存的端口、时序、种子和策略重新识别、编译、运行。接口或常量驱动改变时返回核对。工作区记录同时保存入口路径、实际目标和内容摘要。RTL、嵌套依赖或 RM 的软链接改指后，使用当前工作区文件复测。通过「更多操作」点「重放快照」按保存的 RTL 和 RM 再生成并运行，可验证旧故障。两种操作都保留父运行。用「工程 → 协议工程与历史回归」、向导的「打开历史工程」或 `svut-studio --protocol 工程目录` 重新打开。只对可信的本地工程执行仿真。
- **复现漏测并补足**　用 `rv_slice.v` 和 `rv_slice.sv`，选连续传输、事务数 3，开启严格覆盖。运行后能看到阻塞、保持等缺口。可选择一个优先目标或保留全部缺口。点「预览补测」，确认缺口和恢复的混合策略、反压、间隔与样本数量，再点「生成并仿真」。相同配置已经跑过混合策略时会建议增加样本、改变种子。预览不执行，父记录保持原判。仅当同版 RTL、检查器和相同检查范围的子运行有真实检查且全部适用点命中，才将目标记录为已补齐。不会跨版本累加数字。采样仍不足时应继续检查实际可达性和参数。
- **核对证据**　每次运行的 `studio.json` 记录文件摘要和父记录，补测另含 `targets`、`added_hits`、`remaining`、`closed`、`same_scope`。加星后 `regression.json` 引用原记录。禁止手改原件，复测通过新目录保留版本。命令行单例仍要求指定新目录。
- **缩减与交接**　对识别出字段或断言的失败，可按「缩减复现」以相同输入和种子重跑较短序列。先把事务数减至一半且至多 8 笔，再核对错误类别和字段或属性。只有同一首错签名的缩减结果可加星。导出诊断会生成独立 JSON，包含协议、种子、类别和字段或属性名、输入及记录摘要。分享前检查这些名称是否敏感。接收方用「核验诊断包」离线检查格式和传输完整性。包中没有路径、源码、采样值和日志，不用于复现、认证发送者或签核。
- **等待与停止**　可在进度条上方看到阶段和已用时间。鼠标停在运行身份行可查看路径及 CLI 阶段累计时间。阶段根据文件出现时间每 100 ms 采样，短阶段可能合并。每次重新编译和运行，编译器缓存由工作站配置管理。停止或工具运行失败不会生成通过结论。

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

`svut protocol list` 输出模板 ID、角色名和相对于 DUT 的方向。当前 34 个模板含协议变体和设计类模板。同一协议可能对应多个模板。

| 接口 | 模板 ID | 典型行为或约束 |
|---|---|---|
| 控制总线与数据流 | `apb_rv`、`axi_lite_rv` | APB3、APB4 或 AXI4-Lite 与一进一出 Ready/Valid 共享时钟和复位，含写后读回、反压和在途复位 |
| 双时钟 FIFO | `async_fifo` | 写时钟、读时钟分域采样，检查空满、先后顺序、阻塞稳定和并发读写 |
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

连续或只读等定向仿真可能不经过全部场景。未勾选严格覆盖时，`passed` 只描述定向诊断，仍要求每个必检输出有真实检查。未触发的输出在 `unverified_outputs` 中单列。CLI 可以加 `--four-state` 单独复核四态。`full` 和 `missing` 显示覆盖完成情况。22 例验收始终开启 `--strict`，任何未命中的适用断言触发、功能点或可测 DUT 计数器都判失败。

### APB 适用覆盖

识别时对简单单模块中的直接常量连续赋值做保守检查。`PREADY` 恒为 1 时等待类目标不适用。`PSLVERR` 恒为 0 时错误读写目标不适用。常量引脚的两种翻转方向都单列，包括初始赋值已计数的边沿。证明保存在 `protocol.json` 的 `constants`，并为每个常量生成需实际触发的额外断言。未证明的情况仍计入验收，单次没有观测到等待或错误不能作为依据。

`report.json` 的 `raw_coverage`、`raw_missing` 和 `raw_full` 保存原始口径，`coverage`、`missing` 和 `full` 表示适用范围。`not_applicable` 逐点列出依据和实际命中状态。若要全部计入，勾选「将恒定输出相关点也计入严格验收」或传入 `--strict --require-raw`，零等待 APB 示例应报告未覆盖。

## RM 接口

检查器使用单个 `module svut_rm`，通过规范角色名声明所需的输入端口，维护 `integer checks=0;`。位宽必须与展开后的接口一致。模型由工程师根据规格提供，工具不推断黄金结果。

每次调用 `CHECK`，实测或期望中含 X/Z、二者不等都会终止。首个参数使用完整输出角色名或简单的完整端口拼接。降序全宽切片如 `m_data[7:0]` 与完整的 8 位输出等价。附加输出可在「RM 必检条件」填写有效信号及位段，例 `--check m_flags=m_valid:3:0` 只核对有效时的低四位。协议规定的输出不能这样缩小范围。普通局部变量和复杂表达式只作为额外检查。Monitor 独立计算各个输出在哪些时钟沿必须检查。同一拍的重复比较只计一次字段命中。漏比会打印 `SVUT_SKIP`，即使 RM 的总比较数很大也会失败。只有对应输出有效时才要求检查的字段，按表中条件采样。例如二合一打包按输出握手检查，不能用输入传输总数充当输出应检数。

严格仿真先在 Verilator 执行并发 SVA、RM 和原生覆盖，再用同一份生成环境在 Icarus 执行四态 RM 和逐字段核对。四态复核通过 `SVUT_RM_ONLY` 关闭并发 SVA，不提供四态 SVA 结论。两次结果的总数和字段计数须相符。`report.json` 记录 `four_state`、`sva_execution`、`fields` 和 `missing_ids`。工具在生成前拦截直接自比、冗余括号、简单连续赋值别名和部分恒等掩码。参考算法仍须独立审查，报告以 `reference_independence=NOT_VERIFIED` 标识。Ready/Valid 按字、双向 AXI4-Stream 按完整包记录 `flows`，逐路检查接受数等于交付与取消之和。结束前先检查排空，随后才做收尾复位。

CI 严格验收应同时要求命令成功、`strict_pass=true`、`qualification=STRICT_LIMITED` 和证据核验成功。`passed` 保留诊断模式下的执行语义。Ready/Valid、AXI4-Stream 和组合接口在诊断模式也执行四态 RM 复核。其他模板可用 `--four-state` 显式要求复核。`formal_signoff` 始终为假。

下面是 [Ready/Valid 寄存级](../examples/own_dut/rtl/rv_slice.v) 对应的完整 [RM](../examples/own_dut/rm/rv_slice.sv)。

```systemverilog
module svut_rm(
    input clk, rst_n,
    input s_valid, m_ready,
    input [7:0] s_data,
    input s_ready,
    input m_valid,
    input [7:0] m_data
);
    integer checks=0;
    logic [7:0] pending[$];
    always @(posedge clk) begin
        if(!rst_n) pending.delete();
        else begin
            `CHECK(s_ready,pending.size()==0 || m_ready)
            `CHECK(m_valid,pending.size()!=0)
            if(m_valid) `CHECK(m_data,pending[0])
            if(m_valid && m_ready) void'(pending.pop_front());
            if(s_valid && s_ready) pending.push_back(s_data);
        end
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

失败时可从 `failure.json` 的 `first_error` 查看首个仿真错误，详细信息见 `session/compile.log`、`session/runtime.log`、`session/four-compile.log` 和 `session/four-runtime.log`。若编译前即被拒绝，检查文件路径、端口、参数和工具版本。仿真失败时可能没有 `report.json`。成功后可从 `session/manifest.json` 核对仿真仅使用原始 RTL 与上表七份生成或复制的 HDL 文件。`project/` 用于关联 RTL 来源及原生覆盖核验。

当前向导支持单文件和文件清单、简单打包端口和独立被动 SV 检查器。任意跨时钟组合、接口数组、完整协议 VIP 的所有可选信号仍需另行适配。对缺少等待、错误或反压的设计，个别覆盖目标可能不可达。请按设计规格核对 `missing`，避免将未触发当作通过。覆盖率描述的是指定采样点和本轮仿真，未作形式签核。
