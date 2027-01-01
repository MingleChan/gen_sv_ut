# 把 22 个独立 Verilog DUT 接入 SVUT

除文末的[扩展工程](#多文件与多协议验收)和[多接口场景](#多接口与定向补测)外，每例只需一份独立的 `.v` 和同名的被动 `svut_rm`。例如 [rv_slice.v](rtl/rv_slice.v) 只接入 [队列 RM](rm/rv_slice.sv)。工具识别 Ready/Valid 寄存级、自动制造反压，生成 `ap_hold` 检查阻塞时输出稳定，`bin_replace` 记录同拍收发。

在 Studio 中打开 **工程 → 协议激励快速配置**，选择表中同一行的两个文件，保留自动识别、混合回归和严格覆盖，点 **生成并仿真**。详见[协议配置与接入约定](../../docs/PROTOCOL_QUICKSTART.md)。

## 运行

在仓库根目录执行。需要 Python 3、CMake 3.23 以上、C++20 编译器、Make，以及在 PATH 中可用的 **Verilator 5.054**、同版 `verilator_coverage`、Icarus 的 `iverilog` 和 `vvp`。本分支的原生覆盖流程会核对版本，替换成其他版本会被拒绝。实测环境为 Linux、GCC 14.2、CMake 3.31、Python 3.12。使用带完整 coverage 可执行程序和头文件的安装包。

```bash
cmake -S . -B build -DSVUT_GUI=OFF -DBUILD_TESTING=OFF
cmake --build build --target svut -j 4
python3 examples/own_dut/run.py --svut build/svut --run --jobs 4 --out out/ut22
```

`--out` 需为新目录，每轮保留原始日志。只看单例或几例时可用下列命令。

```bash
python3 examples/own_dut/run.py --svut build/svut --run --only rv_slice req_timeout --out out/two
```

脚本对每组文件调用同一条 `svut protocol run` 命令，不指定协议、端口映射或单例激励参数。每次从新目录开始，核对仿真源文件、哈希、编译参数和原始计数。原先的手写测试台不参与编译。`--run` 允许编译并执行所选示例，仅对可信文件使用。

## 22 个输入示例

| # | DUT | 参考模型、检查重点 | 被动 RM |
|---:|---|---|---|
| 1 | [sat_addsub](rtl/sat_addsub.v) | 有符号 8 位饱和加减，穷举 131,072 组输入，按整数上下限裁剪 | [检查](rm/sat_addsub.sv) |
| 2 | [mac_pipe](rtl/mac_pipe.v) | 两级乘加，比较延迟结果、进位、气泡和连续吞吐 | [检查](rm/mac_pipe.sv) |
| 3 | [div_timer](rtl/div_timer.v) | 二分频倒计时，用剩余时钟数预测暂停、单次和周期重装 | [检查](rm/div_timer.sv) |
| 4 | [req_timeout](rtl/req_timeout.v) | 请求应答，4 拍时限、末拍 ACK 优先、超时重试及 9 条协议跳转 | [检查](rm/req_timeout.sv) |
| 5 | [rv_slice](rtl/rv_slice.v) | Ready/Valid 寄存级，队列核对数据顺序、双向保持和同拍替换 | [检查](rm/rv_slice.sv) |
| 6 | [sync_fifo](rtl/sync_fifo.v) | 深度 4 同步 FIFO，空读、满写、满时并发读写和指针回卷 | [检查](rm/sync_fifo.sv) |
| 7 | [rr_arbiter](rtl/rr_arbiter.v) | 两路轮询仲裁，检查单热、竞争公平和背压锁定 | [检查](rm/rr_arbiter.sv) |
| 8 | [apb_reg](rtl/apb_reg.v) | APB3 寄存器，从建立阶段到等待、完成和地址错误 | [检查](rm/apb_reg.sv) |
| 9 | [byte_ram](rtl/byte_ram.v) | 4 × 16 位简单双口 RAM，字节使能、同址读旧值和禁读保持 | [检查](rm/byte_ram.sv) |
| 10 | [axis_pack](rtl/axis_pack.v) | AXI4-Stream 子集，8 到 16 位打包、奇数尾拍、KEEP、LAST 和反压 | [检查](rm/axis_pack.sv) |
| 11 | [priority_enc](rtl/priority_enc.v) | 8 路优先编码，用顺序搜索核对全部 256 个请求掩码 | [检查](rm/priority_enc.sv) |
| 12 | [barrel_shift](rtl/barrel_shift.v) | 桶形移位器，逐位参考模型遍历 8,192 组模式、位数和数据 | [检查](rm/barrel_shift.sv) |
| 13 | [div_u8](rtl/div_u8.v) | 迭代除法，用除法与取模穷举 65,536 对操作数，检查忙时重发与除零 | [检查](rm/div_u8.sv) |
| 14 | [pwm](rtl/pwm.v) | 8 拍 PWM，依据波形模板核对极性翻转、边界锁存和占空比 | [检查](rm/pwm.sv) |
| 15 | [edge_detect](rtl/edge_detect.v) | 双寄存器采样与边沿检测，用采样历史验证上升、下降和窄脉冲 | [检查](rm/edge_detect.sv) |
| 16 | [serial_rx](rtl/serial_rx.v) | 高位先行串并转换，遍历 256 个字节，检查间断、撤销和完成脉冲 | [检查](rm/serial_rx.sv) |
| 17 | [uart_tx](rtl/uart_tx.v) | UART 8N1，逐位比较起始位、数据、停止位和波特率使能暂停 | [检查](rm/uart_tx.sv) |
| 18 | [spi_master](rtl/spi_master.v) | SPI 模式 0 全双工，逐边沿重建 MOSI 并核对 MISO 采样 | [检查](rm/spi_master.sv) |
| 19 | [wb_slave](rtl/wb_slave.v) | Wishbone Classic 子集，字节选择、写一清零、错误应答和中止 | [检查](rm/wb_slave.sv) |
| 20 | [bypass_pipe](rtl/bypass_pipe.v) | 直通缓冲，零拍旁路、阻塞暂存、同拍替换和 flush 取消 | [检查](rm/bypass_pipe.sv) |
| 21 | [rv2](rtl/rv2.v) | 同名 Ready/Valid 端口，两级弹性流水，记分板核对顺序、容量与排空 | [检查](rm/rv2.sv) |
| 22 | [apb_zero](rtl/apb_zero.v) | 四地址 APB3，零等待、无错误响应，镜像核对读写和常量约束 | [检查](rm/apb_zero.sv) |

## 如何判断通过

- 每次严格运行仅编译原始 `.v` 与目标目录下的七份生成或复制文件。编译时启用 `--assert`、`--coverage-user` 和 RTL 原生覆盖。必须观察到协议事件，且每个必检输出都要有应检和实际检查记录。严格模式还使用 Icarus 校验四态 RM 及逐字段计数。
- 生成前端根据选中的接口规则列出 `protocol.json` 中的 `expected`。每条 `ap_*` 并发断言都有同名 `active_*` 触发覆盖，跨拍属性还需观察到要求的后续时钟。检查器、断言、功能覆盖统一观察 Monitor 上的规范角色。组合模块使用验证时钟。
- 回归脚本根据原始 Verilator 数据独立复核逐项计数，并校验历史用例的断言、功能点数量下限。命名点缺失、重名、适用点零命中、断言失败、没有真实比对或未通过证据核验均失败。默认混合策略实测 22/22 通过，适用断言触发覆盖 62/62，功能点 112/112，行计数器 62/62，分支 144/144，翻转 1,588/1,588，FSM 10/10。
- RTL 覆盖按原始 `coverage.dat` 中归属于该 DUT 的可执行块、分支、位翻转、FSM 状态与跳转计数，逐点核对命中阈值。行计数器可能对应多行。测试台和检查器的行与翻转不计入 DUT。仅 `apb_zero` 的两个常量输出相关点按[直接驱动证据](../../docs/PROTOCOL_QUICKSTART.md#apb-适用覆盖)单列。该例的原始翻转为 111/114、功能点 2/5、断言触发 4/5，适用值分别为 110/110、2/2 和 4/4。无 FSM 计数器的模块记为不适用。对 `req_timeout` 同时要求原生状态和跳转数据，并用功能点单独覆盖全部 9 条正常协议路径，含等待自环和立即重试。原生跳转包含复位路径，二者分开计数。
- 每次运行查看 `report.md` 和 `results.json`。单例的 `report.json` 提供命中和快照摘要。编译或仿真中止时查看 `<DUT>.failure.json` 和会话日志。`session/` 保留编译命令、日志、原生数据、清单、回执和快照。可在原运行环境执行 `build/svut code-coverage inspect out/ut22/rv_slice/project out/ut22/rv_slice/session/snapshot.json`。原生证据关联运行时的绝对路径和文件哈希，移动源码后应重新采集。
- 本次以原生计数器为准。Verilator 的可选 LCOV 导出把信号翻转等写入带符号名的 BRDA，SVUT 的严格数字解析会拒绝该副本，显示 `lcov_status=UNAVAILABLE`。不影响原生采集和核验。
- 100% 限于列出的可测计数器、断言触发和功能点。协议示例只覆盖表中的功能子集。边沿检测验证数字采样行为，不评估亚稳态或 CDC 物理风险。所有结论属于仿真结果，未做形式签核。

## 独立四态检查和故障注入

安装 Icarus Verilog 与 `vvp` 后，在仓库根目录运行下列命令。实测版本为 12.0。

```bash
python3 -B examples/own_dut/crosscheck.py --svut build/svut --out out/ut22/crosscheck.json
```

脚本在临时目录为每个 RTL 副本注入一个可编译的逻辑错误，例如调换字节序、改变超时边界或翻转接收位。正常版需通过，故障版必须因比对不一致退出，编译失败和超时均不算检出。Icarus 交叉检查用 `SVUT_RM_ONLY` 仅运行参考模型。主回归在 Verilator 上同时启用 RM 和 SVA。


## 复现完整 GUI 验收

安装 Qt 6 Widgets、Concurrent、Test 及项目构建依赖。下面的测试程序链接生产版 Studio，打开普通导入窗口，点击协议配置，传入 RTL 和被动 RM，保留自动识别、默认激励与严格覆盖。每例再运行一份只修改功能逻辑的 RTL。原版和故障版的七份验证文件必须逐字节相同。

```bash
cmake -S . -B build-ui -DSVUT_GUI=ON -DBUILD_TESTING=ON
cmake --build build-ui --target protocol_workflow_ui_test -j 4
python3 -B examples/own_dut/gui_acceptance.py --ui build-ui/protocol_workflow_ui_test --out out/gui22 --jobs 4
```

`normal/` 和 `faults/` 保存每组 GUI 截图、生成物和仿真记录，`results.json` 与 `faults.json` 汇总实测。编译失败、超时或没有首错采样均不算检出。`journeys/` 从连续传输产生缺口并补测，再验证保留失败、关闭重开、修复复测和原始故障重放。可加 `--journeys-only` 单独跑这两条路径，或用 `--only rv2 apb_zero` 仅跑指定模块的正常和故障对照。默认使用 Qt 离屏平台。

## 本轮验收记录

从 Studio 普通导入窗口和原生 CLI 各运行 22 个正常模块，两个入口各完成 1,072,064 次 RM 比对、190,028 次断言触发。44 份快照均经 `svut code-coverage inspect` 重新核对。每例的正常版和故障版使用相同的验证 HDL 文件。故障只注入临时 RTL 副本，不修改检查器和验证环境。

| 检查 | 命中 / 适用 | 命中 / 原始 |
|---|---:|---:|
| 断言触发覆盖 | 62 / 62 | 62 / 63 |
| 功能点 | 112 / 112 | 112 / 115 |
| 行计数器 | 62 / 62 | 62 / 62 |
| 分支 | 144 / 144 | 144 / 144 |
| 翻转 | 1,588 / 1,588 | 1,589 / 1,592 |
| FSM | 10 / 10 | 10 / 10 |

- GUI 正常版 22/22 严格通过。故障版检出 22/22，其中 `priority_enc` 与 `bypass_pipe` 首先触发生成的 SVA，另外 20 例首先报 RM 差异。独立 Icarus RM 对照检出 22/22。
- `rv_slice` 连续传输 3 笔，严格验收保留 5 个缺口。补测后命中 `branch L13 else`、`s_ready` 下降沿、`active_source_hold`、`active_hold` 和 `bin_stall`。父运行保持未通过。
- `rv2` 出错时保存回归，重开并用修复后的文件同种子复测通过。按原快照重放可再次看到 `m_data expected=00 got=ff`。若显式要求一拍直传，原两级模块会被 `ap_push` 拦截。
- `apb_zero` 开启 `--strict --require-raw` 后按预期报告覆盖不足。普通 `apb_reg` 只读时仍报告写响应未覆盖。

使用 Qt 6.8.2 离屏控件、Verilator 5.054 和 Icarus 12.0。本轮没有测量真人上手时间，也未进行商业后端签核。

## 多文件与多协议验收

| 输入清单 | 配套检查器 | 主要检查 |
|---|---|---|
| [apb.f](projects/apb.f) | [apb_checker.sv](projects/apb_checker.sv) | APB3 等待、访问错误、写后读回、配置后传输、反压与复位 |
| [axi.f](projects/axi.f) | [axi_checker.sv](projects/axi_checker.sv) | AXI4-Lite 地址与数据独立握手、字节选通、响应、配置后传输与复位 |

两组都引用 [masked_stage.v](projects/rtl/masked_stage.v)，由顶层和独立 RM 分别实现配置逻辑与预期行为。额外的改名 16 位和带校验位的 DUT 由脚本在新目录中从 `rv_slice` 派生。所有验证环境由 Studio 调用同目录的 CLI 生成。脚本不提供 TB 或激励。

```bash
cmake -S . -B build -DSVUT_GUI=ON -DBUILD_TESTING=ON
cmake --build build --target protocol_workflow_ui_test -j 4
python3 -B examples/own_dut/gui_acceptance.py --ui build/protocol_workflow_ui_test --out out/gui22
python3 -B examples/own_dut/project_acceptance.py --ui build/protocol_workflow_ui_test --out out/projects
```

扩展回归的 `results.json` 分开保留正常结果与预期首错。用 `--only apb axi partial` 单独验证组合接口和分步补测。`--only versions relocate` 检查重放、重开、移位、只改 RM、缩减、保存回归、离线诊断和篡改拒绝。`--only hot` 在无其他回归负载时先预热，再连续修改十次运算和独立 RM 预期。每轮核对生成物内的实际输入、四态复核和严格覆盖。计时包含文件保存、GUI 感知及复测，分别要求感知 ≤ 1 秒且总计 ≤ 10 秒。工作站、编译选项和编译器缓存会影响实测耗时。

测试中的 APB 分步补测先只读一笔，再只读 256 笔，最后使用混合读写。中间记录保留未通过状态。可在 `studio.json` 核对新增命中和剩余缺口，补测只对同一输入、绑定与检查范围生效。`index_ms.json` 是 30 次读取小型首错窗口及运行记录并校验摘要的实测时间，不包含大波形数据库索引。

### 26 个工程的历史基线（226d55b）

原 22 组与新增的 4 组正常输入合计 26/26 严格通过，RM 比对 1,097,654 次，断言触发 197,444 次。原 22 组 GUI 和 CLI 逐例核对生成 HDL、字段计数、原始及适用覆盖。另用 Icarus 复核原 22 个故障。上述重复运行不重复计入分母。

| 覆盖类别 | 命中 / 适用 | 命中 / 原始 |
|---|---:|---:|
| 断言触发 | 83 / 83 | 83 / 84 |
| 功能点 | 142 / 142 | 142 / 145 |
| 行计数器 | 73 / 73 | 73 / 73 |
| 分支 | 192 / 192 | 192 / 192 |
| 翻转 | 2,316 / 2,316 | 2,317 / 2,320 |
| FSM | 10 / 10 | 10 / 10 |

- 已知故障 22/22、新增负向场景 15/15 均命中预期首错。新增场景含 5 组输出漏检、3 组 X/Z、7 组功能、复位、协议或配置错误。只比首笔、漏掉末笔和只比控制的实际数据检查数分别为 1/258、257/258 和 0/258。
- APB 补测剩余缺口依次为 80、55、0。取消重放后按当前输入复测成功。移动输入并仅修改 RM 能检出差异，缩减后首错签名保持一致。
- 本次在 Linux 四核配额、Qt 6.8.2 离屏平台、GCC 14.2、Verilator 5.054、Icarus 12.0 下，仿真编译使用 4 路并行、-O0 及 ccache 4.11.2。连续 10 次保存至复测结果依次为 3.831、3.764、3.892、3.815、3.714、3.661、3.460、3.453、3.562、3.674 秒。该数据只描述本机的单级流水示例。

## 多接口与定向补测

保留上轮的 26 个正常工程和 37 个负例。下表 7 个正常设计把总数扩充到 33，另有 6 组 RM 或图形化编排变体单列。验收脚本仅准备输入、操作实际 Qt 控件或 CLI、核验结果和保存证据。激励、TB、Driver、Monitor、SVA 与覆盖模型均由工具生成。

| RTL 或入口清单 | 被动模型 | 检查目标 |
|---|---|---|
| [dual_rv.v](ip/dual_rv.v) | [双队列](ip/dual_rv.sv) | 两路独立 Ready/Valid，后缀分组、独立数据与反压、串线 |
| [dual_axis.v](ip/dual_axis.v) | [分帧比较](ip/dual_axis.sv) | 两路 AXI4-Stream，前缀分组、KEEP、LAST 及错包 |
| [rv_flush.v](ip/rv_flush.v) | [在途冲刷](ip/rv_flush.sv) | 同步 flush，检查取消与下一次传输 |
| [csr_stream.v](ip/csr_stream.v) | [寄存器模型](ip/csr_stream.sv) | APB4 和流接口、只读 ID、W1C、IRQ、错误与等待 |
| [byte_csr.v](ip/byte_csr.v) | [逐位模型](ip/byte_csr.sv) | 16 位 APB4，每字节独立写入、保留、读回并核对处理后数据 |
| [control_dual.f](ip/control_dual.f) | [三接口模型](ip/control_dual.sv) | 多文件 APB4 控制一路，另一路独立旁通 |
| [async_fifo.v](ip/async_fifo.v) | [跨域队列](ip/async_fifo.sv) | 两个独立时钟下的空满、次序、回卷与数据差异 |

用同一目录下的 `svut` 和 `protocol_workflow_ui_test` 执行。完整验收先跑功能矩阵，再串行测两组热复测。`--verify` 从原工作区复查已完成的运行、历史父子记录和产物摘要。

```bash
cmake -S . -B build -DSVUT_GUI=ON -DBUILD_TESTING=ON
cmake --build build --target svut protocol_workflow_ui_test -j 4
python3 -B examples/own_dut/acceptance.py --ui build/protocol_workflow_ui_test --out out/all
python3 -B examples/own_dut/acceptance.py --verify --out out/all
```

只看新场景时用 `python3 -B examples/own_dut/ip_acceptance.py --ui build/protocol_workflow_ui_test --out out/ip`。用 `--only compose csr_plan config_fill` 验证接口增删、事务编排、指定交叉点补测。用 `--only switchrtl switchrm switchleaf` 检查切换软链接后按当前输入复测、重放原快照、再次复测当前输入。`--only hot_axi` 在同一窗口内逐次修改清单中的子模块及配套 RM，预热后每轮从保存到结果均须在 10 秒内。

新增 23 个负向场景，含 RTL 错误、无效模型、漏比、X 值和工作区换版。预期结果分别核对首错、拒绝生成、四态日志或所用快照。已有和新增负例合计 60 个。每个场景只计一次，重复重放和性能测试不计入正常设计或负例总数。完整统计写入 `verification.json`，保留原始覆盖和所有排除依据。

### 33 个工程的本机验收

Qt 6.8.2 离屏控件、Linux x86_64 四核配额、GCC 14.2、Verilator 5.054 和 Icarus 12.0。仿真编译使用 `-O0` 和 ccache，严格验收使用 Verilator 原生计数及 Icarus 四态 RM 复核。33 个设计共执行 1,139,755 次 RM 比对，断言触发 218,308 次。仅 `apb_zero` 有 8 个带常量依据的排除点，其中 1 个原始命中。

| 类别 | 命中 / 适用 | 命中 / 原始 |
|---|---:|---:|
| 断言触发点 | 134 / 134 | 134 / 135 |
| 功能点 | 221 / 221 | 221 / 224 |
| 行计数器 | 111 / 111 | 111 / 111 |
| 分支 | 266 / 266 | 266 / 266 |
| 翻转 | 3,490 / 3,490 | 3,491 / 3,494 |
| FSM | 10 / 10 | 10 / 10 |

调整前多文件热复测第 8 次耗时 10.197 秒。将 Monitor 私有的 32 拍采样历史按拍打包后，33 个设计各项实测计数及 36 组故障窗口的逐拍内容保持一致。重新预热后单独测量两组，每组连续十次。单文件耗时中位数 3.040 秒，最大 3.226 秒。多文件 AXI4-Lite 控制与 Ready/Valid 数据流耗时中位数 4.898 秒，最大 5.432 秒。数据适用于这两个小型工程和本机配置。
