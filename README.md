# SVUT Studio v3

用 Verilog 或 SystemVerilog 模块建立单元测试工程，填入激励和独立期望，运行检查后从失败事务定位到输入、字段和波形。桌面应用 `svut-studio` 与命令行 `svut` 共用检查和判定逻辑。

**[安装并开始使用](docs/V3_QUICKSTART.md)** · [旧版入口迁移与截图](docs/delivery/v3/UX_COMPARISON.md) · [第四阶段验收](docs/delivery/v3/PHASE4.md)

**[Windows x64 与 Linux x86_64 离线交付](docs/OFFLINE_EDITIONS.md)**　开发默认用 OPEN。仅有 UVS/UVD 的现场选 UVS 版，支持从协议向导直接编译和仿真。两版都可离线生成验证环境。

## 从哪个任务开始

| 手边的材料 | 在工作台中的操作 |
|---|---|
| 想先看一次通过和一次失败 | 选 **体验示例**，用流水 ALU 的正常和故障版本各跑一次 |
| 已有一份 DUT 和被动 RM | 打开 **工程 › [协议激励快速配置](docs/PROTOCOL_QUICKSTART.md)**，核对接口与端口，自动生成激励、Driver、Monitor、SVA 和功能覆盖点并仿真 |
| 想用现成的 DUT 和检查器练习 | 运行 [22 个自有 DUT 示例](examples/own_dut/README.md) 和[多文件、多协议](examples/own_dut/README.md#多文件与多协议验收)及[实际 IP 场景](examples/own_dut/README.md#多接口与定向补测)，查看握手、反压、协议和运算模块的逐项覆盖 |
| 自己的 RTL | 选 **导入 RTL**，核对端口、时钟和复位。打开 **用例与检查 › 测试用例 › 输入与期望** 配置[定延迟检查](docs/delivery/v3/ON02/README.md) |
| 现有的 UT 工程 | 选 **打开工程**，在 **运行** 核对配置，或在 **结果 › 回归历史** [查看首错和复测](docs/delivery/v3/ON05/README.md) |
| 同事发来的材料 | 无需打开工程。从 **文件** 菜单[核验已解压的证据包](docs/delivery/v3/GP01/README.md)或[审计外部日志](docs/delivery/v3/GP02/README.md) |

## 看懂一次失败

在 [13 位有符号饱和加法器](native/tests/fixtures/on02/) 中，独立期望规定 `4095 + 1` 应饱和到 `4095`。回绕版却得到 `-4096`。从结果摘要点 **查看首错与波形**，第 2 笔事务的输入、比较拍和有符号差异在同一个窗口。恢复饱和逻辑后，点 **按当前 RTL 复测**。[子记录](docs/delivery/v3/evidence/ON05/ON05-01/xcb/on05-table-evidence/latest-child.png)仍可回看原失败。

![真实 Icarus 运行的首错和波形](docs/delivery/v3/evidence/ON05/ON05-01/xcb/on05-table-evidence/first-wave.png)

**当前验证范围**　Icarus 轻量检查为 LIMITED。SMOKE_PASS 不能用于正式签核。请同时核对已检、漏检、未知和差异计数。各项实测版本及尚未执行的范围见[验收登记](docs/delivery/v3/progress.psv)。

本分支使用 v3 的四区导航。[原生开发手册](WIKI.md)与 [v2 参考](docs/V2_QUICKSTART.md)保留早期版本的命名和入口。
