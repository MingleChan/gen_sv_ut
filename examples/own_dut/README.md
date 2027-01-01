# 把 20 个独立 Verilog DUT 接入 SVUT

每例都有一份可单独导入的 `.v`、一份同名的 SystemVerilog 测试台、独立期望或记分板、绑定的并发断言和功能覆盖点。先看 [rv_slice.v](rtl/rv_slice.v) 和 [rv_slice.sv](tb/rv_slice.sv)。测试台让下游连续停顿，队列比较每笔数据，`ap_hold` 检查阻塞期间输出稳定，`bin_replace` 记录同拍收发。

## 运行

在仓库根目录执行。需要 Python 3、CMake 3.23 以上、C++20 编译器、Make，以及在 PATH 中可用的 **Verilator 5.054** 和同版 `verilator_coverage`。本分支的原生覆盖流程会核对版本，替换成其他版本会被拒绝。实测环境为 Linux、GCC 14.2、CMake 3.31、Python 3.12。使用带完整 coverage 可执行程序和头文件的安装包。

```bash
cmake -S . -B build -DSVUT_GUI=OFF -DBUILD_TESTING=OFF
cmake --build build --target svut -j 4
python3 examples/own_dut/run.py --svut build/svut --run --jobs 4 --out out/ut20
```

`--out` 需为新目录，每轮保留原始日志。只看单例或几例时可用下列命令。

```bash
python3 examples/own_dut/run.py --svut build/svut --run --only rv_slice req_timeout --out out/two
```

脚本只编排流程。每个 DUT 都通过 `svut project-ir create` 从 `.v` 建新工程。随后用 `svut code-coverage verilator-plan` 指定同名测试台、顶层 `tb` 和 `--checks sva`。计划包含 `--assert`、`--coverage-user` 以及原生代码覆盖选项。`--run` 表示允许编译执行所选本地示例，脚本核对源文件清单和哈希后，按计划摘要调用 `verilator-run`，最后用 `inspect` 核验采集结果。仅对可信输入使用该开关。

## 20 个输入示例

| # | DUT | 参考模型、检查重点 | 测试台 |
|---:|---|---|---|
| 1 | [sat_addsub](rtl/sat_addsub.v) | 有符号 8 位饱和加减，穷举 131,072 组输入，按整数上下限裁剪 | [检查](tb/sat_addsub.sv) |
| 2 | [mac_pipe](rtl/mac_pipe.v) | 两级乘加，比较延迟结果、进位、气泡和连续吞吐 | [检查](tb/mac_pipe.sv) |
| 3 | [div_timer](rtl/div_timer.v) | 二分频倒计时，用剩余时钟数预测暂停、单次和周期重装 | [检查](tb/div_timer.sv) |
| 4 | [req_timeout](rtl/req_timeout.v) | 请求应答，4 拍时限、末拍 ACK 优先、超时重试及 9 条协议跳转 | [检查](tb/req_timeout.sv) |
| 5 | [rv_slice](rtl/rv_slice.v) | Ready/Valid 寄存级，队列核对 150 笔传输、双向保持和同拍替换 | [检查](tb/rv_slice.sv) |
| 6 | [sync_fifo](rtl/sync_fifo.v) | 深度 4 同步 FIFO，空读、满写、满时并发读写和指针回卷 | [检查](tb/sync_fifo.sv) |
| 7 | [rr_arbiter](rtl/rr_arbiter.v) | 两路轮询仲裁，检查单热、竞争公平和背压锁定 | [检查](tb/rr_arbiter.sv) |
| 8 | [apb_reg](rtl/apb_reg.v) | APB3 寄存器，从建立阶段到等待、完成和地址错误 | [检查](tb/apb_reg.sv) |
| 9 | [byte_ram](rtl/byte_ram.v) | 4 × 16 位简单双口 RAM，字节使能、同址读旧值和禁读保持 | [检查](tb/byte_ram.sv) |
| 10 | [axis_pack](rtl/axis_pack.v) | AXI4-Stream 子集，8 到 16 位打包、奇数尾拍、KEEP、LAST 和反压 | [检查](tb/axis_pack.sv) |
| 11 | [priority_enc](rtl/priority_enc.v) | 8 路优先编码，用顺序搜索核对全部 256 个请求掩码 | [检查](tb/priority_enc.sv) |
| 12 | [barrel_shift](rtl/barrel_shift.v) | 桶形移位器，逐位参考模型遍历 8,192 组模式、位数和数据 | [检查](tb/barrel_shift.sv) |
| 13 | [div_u8](rtl/div_u8.v) | 迭代除法，用除法与取模穷举 65,536 对操作数，检查忙时重发与除零 | [检查](tb/div_u8.sv) |
| 14 | [pwm](rtl/pwm.v) | 8 拍 PWM，依据波形模板核对极性翻转、边界锁存和占空比 | [检查](tb/pwm.sv) |
| 15 | [edge_detect](rtl/edge_detect.v) | 双寄存器采样与边沿检测，用采样历史验证上升、下降和窄脉冲 | [检查](tb/edge_detect.sv) |
| 16 | [serial_rx](rtl/serial_rx.v) | 高位先行串并转换，遍历 256 个字节，检查间断、撤销和完成脉冲 | [检查](tb/serial_rx.sv) |
| 17 | [uart_tx](rtl/uart_tx.v) | UART 8N1，逐位比较起始位、数据、停止位和波特率使能暂停 | [检查](tb/uart_tx.sv) |
| 18 | [spi_master](rtl/spi_master.v) | SPI 模式 0 全双工，逐边沿重建 MOSI 并核对 MISO 采样 | [检查](tb/spi_master.sv) |
| 19 | [wb_slave](rtl/wb_slave.v) | Wishbone Classic 子集，字节选择、写一清零、错误应答和中止 | [检查](tb/wb_slave.sv) |
| 20 | [bypass_pipe](rtl/bypass_pipe.v) | 直通缓冲，零拍旁路、阻塞暂存、同拍替换和 flush 取消 | [检查](tb/bypass_pipe.sv) |

## 如何判断通过

- 先从测试台的 `SAME`、`NEXT`、`BIN` 声明建立预期集合，保存到各例 `expected.json`。仿真必须正常退出并完成非零次 RM 比对。[common.svh](tb/common.svh) 使用四态不等比较，首次差异立即报告时刻、信号、期望及实测值。
- 三个无时钟组合模块在 `tb` 作用域绑定检查器，以验证时钟采样 DUT 端口。其余模块直接绑定 DUT。每条 `ap_*` 断言配有 `active_*` 触发覆盖，`NEXT` 要求触发后再观察一拍。断言失败由仿真器报错。触发覆盖和 `bin_*` 功能点必须逐一有命中，缺失、多出、重名或零命中均失败。
- RTL 覆盖按原始 `coverage.dat` 中归属于该 DUT 的可执行块、分支、位翻转、FSM 状态与跳转计数，逐点核对命中阈值。行计数器可能对应多行。测试台和检查器的行与翻转不计入 DUT。没有排除 RTL 点。无 FSM 计数器的模块记为不适用。对 `req_timeout` 同时要求原生状态和跳转数据，并用功能点单独覆盖全部 9 条正常协议路径，含等待自环和立即重试。原生跳转包含复位路径，二者分开计数。
- 每次运行查看 `report.md` 和 `results.json`。单例的 `report.json` 提供逐点命中、首要失败原因和快照摘要。`session/` 保留编译命令、日志、原生数据、清单、回执和快照。可在原运行环境执行 `build/svut code-coverage inspect out/ut20/rv_slice/project out/ut20/rv_slice/session/snapshot.json`。原生证据关联运行时的绝对路径和文件哈希，移动源码后应重新采集。
- 本次以原生计数器为准。Verilator 的可选 LCOV 导出把信号翻转等写入带符号名的 BRDA，SVUT 的严格数字解析会拒绝该副本，显示 `lcov_status=UNAVAILABLE`。不影响原生采集和核验。
- 100% 限于列出的可测计数器、断言触发和功能点。协议示例只覆盖表中的功能子集。边沿检测验证数字采样行为，不评估亚稳态或 CDC 物理风险。所有结论属于仿真结果，未做形式签核。

## 独立四态检查和故障注入

安装 Icarus Verilog 与 `vvp` 后，在仓库根目录运行下列命令。实测版本为 12.0。

```bash
python3 -B examples/own_dut/crosscheck.py --out out/ut20/crosscheck.json
```

脚本在临时目录为每个 RTL 副本注入一个可编译的逻辑错误，例如调换字节序、改变超时边界或翻转接收位。正常版需通过，故障版必须因比对不一致退出，编译失败和超时均不算检出。Icarus 交叉检查用 `RM_ONLY` 仅运行参考模型。主回归在 Verilator 上同时启用 RM 和 SVA。
