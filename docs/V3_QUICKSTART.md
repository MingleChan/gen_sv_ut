# SVUT Studio v3 快速上手

先用一个内置示例看懂结果，再接入自己的模块。本文面向使用 Linux 的 RTL 设计师。当前 Icarus 路径完成的是有限范围的功能检查。**SMOKE_PASS 和 LIMITED 都不能用于正式签核。**

## 从源码安装

已实测 Debian 13 x86_64、GCC 14.2、Qt 6.8.2 和 Icarus 12.0。需要 CMake 3.23 以上、Ninja、C++20 编译器、Qt 6 Widgets 与 Concurrent、Python 3，运行自动化用例还需要 Qt 6 Test。请同时提供匹配的 `iverilog` 和 `vvp`，并让系统能找到中文字体。建议 Qt 6.5 以上。Qt 6.4.2 有表单兼容风险。

在已有 v3 工作树的根目录运行以下命令。如需一份新副本，可先用 `git clone -b implementation/ut-delivery-v3 https://github.com/MingleChan/gen_sv_ut.git` 并进入 `gen_sv_ut`。

~~~bash
cmake -S . -B build-v3-gui -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DSVUT_GUI=ON -DSVUT_CLASS_BENCH=OFF
cmake --build build-v3-gui --parallel 2 --target svut svut_studio
cmake --install build-v3-gui --prefix "$HOME/.local/svut-v3"
SVUT="$HOME/.local/svut-v3/bin/svut"
"$SVUT" --version
"$SVUT" --gui --check-gui
"$SVUT" --gui
~~~

将 `svut` 和 `svut-studio` 保持在同一个 bin 目录。上面的安装使用目标机已有的 Qt 库和平台插件。默认配置会查找 Qt Test。只安装程序时可在配置命令中加 `-DBUILD_TESTING=OFF`。要跑完整构建的自动化用例，保留默认配置，另执行 `cmake --build build-v3-gui --parallel 2` 构建测试目标。

在桌面中打开已有工程可用 `"$SVUT" --gui -o "/path/to/project"`。在 CI 用 `QT_QPA_PLATFORM=offscreen` 检查启动时，不会出现可操作的桌面窗口。版本输出沿用 v2 CLI 的开发版本号，核对构建请同时记录 `git rev-parse HEAD`。

## 离线安装、环境检查与 Qt 6.4.2 兼容说明

- **推荐运行库**：Qt 6.5 及以上（已实测 Debian 13 x86_64 · Qt 6.8.2 · GCC 14.2 · Icarus 12.0）。
- **已知风险环境（Ubuntu 24.04 Qt 6.4.2）**：SVUT Studio v3 已移除导入与高级配置弹窗内的嵌套 `QFormLayout`，并加固了异步 `QFutureWatcher` 退出销毁，连续 20 次打开导入与高级配置弹窗实测零崩溃；生产部署仍推荐升级 Qt ≥ 6.5 或使用随包自带的已验证运行库目录。
- **图形界面一键自检**：打开菜单 **工程 › 环境检查…**（无工程打开时亦可直接进入），即时检查运行时 Qt 版本与风险修复路径、`svut`/`iverilog`/`vvp`/`gtkwave`/`make` 路径、系统字体与输出目录可写性，并可复制结构化诊断 JSON。
- **离线打包与目标机解包启动**（免目标机本地编译，只读源码目录不会被修改）：

~~~bash
# 在构建机生成离线发布目录并打包
cmake --install build-v3-gui --prefix /tmp/svut-v3-stage
tar -czf svut-v3-linux-x86_64.tar.gz -C /tmp/svut-v3-stage .

# 在干净离线目标机解包并直接启动
mkdir -p "$HOME/.local/svut-v3"
tar -xzf svut-v3-linux-x86_64.tar.gz -C "$HOME/.local/svut-v3"
"$HOME/.local/svut-v3/bin/svut" --version
"$HOME/.local/svut-v3/bin/svut" --gui --check-gui
"$HOME/.local/svut-v3/bin/svut" --gui
~~~

只有命令行需求时使用独立目录。

~~~bash
cmake -S . -B build-v3-cli -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DSVUT_GUI=OFF -DSVUT_CLASS_BENCH=OFF
cmake --build build-v3-cli --parallel 2 --target svut
./build-v3-cli/svut blueprint list
~~~

## 先跑通一个示例

1. 空工作台选择 **体验示例**。选择流水 ALU、正常 RTL 和一个尚不存在的新目录。
2. 依次点 **1 生成**、**2 预览核对**、**3 实际首跑**。在结果中核对应检、已检、差异和漏检。打开原始记录可查看每项检查及证据。
3. 换到新目录，选择 **内置故障 RTL**，执行同样的三个动作。应看到真实失败。工具成功复现故障时，RTL 仍未通过检查。
4. 同样的方法适用于 FIFO、CSR 数据通道、轮询仲裁器和外部 SRAM。生成后可点 **打开生成的 UT 工程**。放弃任务后要等工具停止，原始输出会保留。

下表是 [安装后用 CLI 实际复跑的样本](delivery/v3/evidence/ON05/ON05-01/regression/local-install/samples.json)。数量按被检查字段累计，同一拍可能检查多个字段。

| 示例 | 正常版已检 / 应检 | 故障版差异 | 预置错误日志 |
|---|---:|---:|---|
| 流水 ALU | 24 / 24 | 12 | [alu-pipeline](delivery/v3/evidence/ON05/ON05-01/regression/local-install/alu-pipeline-fault/simulation.log) |
| FIFO | 12 / 12 | 12 | [rv-fifo](delivery/v3/evidence/ON05/ON05-01/regression/local-install/rv-fifo-fault/simulation.log) |
| CSR 数据通道 | 3 / 3 | 3 | [csr-datapath](delivery/v3/evidence/ON05/ON05-01/regression/local-install/csr-datapath-fault/simulation.log) |
| 轮询仲裁器 | 29 / 29 | 8 | [round-robin-arbiter](delivery/v3/evidence/ON05/ON05-01/regression/local-install/round-robin-arbiter-fault/simulation.log) |
| 外部 SRAM | 5 / 5 | 4 | [external-sram](delivery/v3/evidence/ON05/ON05-01/regression/local-install/external-sram-fault/simulation.log) |

## 用四笔数据检查自己的 RTL

以下样例是单时钟、固定延迟的 13 位有符号饱和加法器。输入和黄金值事先给定。建议复制 [on02 整个样本目录](../native/tests/fixtures/on02) 后在副本上练习，保留 `top.f`、`rtl/inputs.f` 和 `rtl/sat_add13.sv` 的相对位置。工程输出使用另一个新目录。

1. 选 **导入 RTL**，指定副本的 `top.f`。核对顶层 `sat_add13`、上升沿 `clk`、低有效复位 `rst_n` 和输出目录。需要改时钟或复位时展开 **高级配置**。点 **重新检查**。如缺源文件或顶层不唯一，先在导入页改正再确认。
2. 从 **用例与检查** 进入 **测试用例**，点 **输入与期望**。选择输入有效 `in_valid`、输出有效 `out_valid`，延迟填 2。确认 a、b 和 result 都是有符号 13 位。下面的四列依次是 in_valid、a、b 和期望 result。点 **拍 0** 行的 **输入 in_valid** 格，按 Ctrl+V 粘贴整块数据。保留上方比较掩码 `0x1fff`。

~~~text
1	1	2	3
1	4095	1	4095
1	-4096	-1	-4096
1	-3	2	-1
~~~

3. 点 **预览**，核对四笔有效输入、一个必检字段和“输入拍 + 2 比较”。四个比较拍依次是 2、3、4、5。点 **保存**，再点 **运行检查**。预览不会替代保存。正常版应检 4、已检 4、差异与漏检均为 0。若工具未就绪，按窗口提示设置对应可执行文件并重新检查。
4. 保留正常工程。另复制一份样本，在新副本的 `rtl/sat_add13.sv` 中把 `saturated <= sum > 4095 ? 4095 : sum < -4096 ? -4096 : sum;` 改为 `saturated <= sum;` 并保存。保留复位赋值和测试台原样。重复第 1–3 步，导入故障副本到另一个新工程，粘贴完全相同的四行数据。输入拍从 0 开始，事务从 1 开始。第 2、3 笔都应失败。

| 事务 | 输入 | 比较拍 | 独立期望 | 回绕版本实测 |
|---|---|---:|---:|---:|
| 1 | 1 + 2 | 2 | 3 | 3 |
| 2 | 4095 + 1 | 3 | 4095 | −4096 |
| 3 | −4096 − 1 | 4 | −4096 | 4095 |
| 4 | −3 + 2 | 5 | −1 | −1 |

## 定位和修复

在 **结果 › 回归历史** 选中失败记录。点 **查看首错与波形**，确认事务 2、拍 3、字段 result、期望 4095、实测 −4096。原始十六进制分别是 0fff 和 1000。切到下一笔可核对另一方向的溢出。没有波形时先看事务和采样证据。

保留首错窗口，在外部编辑器中恢复故障副本原来的饱和表达式并保存。看到源码变更提示后，点 **按当前 RTL 复测**。这一步使用同一工程、同一张表和同一 seed。新记录应四笔全检，返回结果摘要后点 **回看父失败** 可还原首错。**原样重放** 要求输入与父失败一致，需要时在修改前执行。接口变化或编译清单改变时，按提示 **转变更审阅**。不要用新一轮的实测值修改独立期望。

对照实际窗口看 [第二笔的首错与波形](delivery/v3/evidence/ON05/ON05-01/xcb/on05-table-evidence/first-wave.png) 和 [修复后关联原失败的子记录](delivery/v3/evidence/ON05/ON05-01/xcb/on05-table-evidence/latest-child.png)。自动化试验使用含传递头文件的同类 DUT，记录中的运行 ID 与本地试验各自独立。

如需走回归，在 **运行** 的回归任务中先核对判定要求。默认严格，允许冒烟只对本次有效。原始检查为零、缺日志、证据损坏、检查漏报或任务被取消时都不能据此签核。正式验收还需要站点授权和商用工具实测。

## 移交和审计

- 发送方选中失败后预览证据清单。诊断包用于定位，复现包还可能需要外部依赖。完整包包含输入材料，只在获准后逐项审阅并授权本地导出。
- 接收方在本地解压，从 **文件 › 核验证据包** 选择解压目录。分开阅读原判、完整性、复现资格和缺失条件。VERIFIED 只确认材料与清单一致。接收界面不会执行包内的命令。
- 在 **文件 › 审计外部日志** 选择日志，同目录有旁证时会自动查找，也可以手工选择。点 **开始审计**，核对资格、首因和原文后，导出 JSON 或 JUnit 到新文件。遇到 MARKER_TRUNCATED 时请取回含完整首尾标记的日志。已有工程时，两项操作也可从 **结果 › 结果工具** 进入。

[四区与旧入口对照](delivery/v3/UX_COMPARISON.md) · [表格限制](delivery/v3/ON02/README.md) · [结果与历史](delivery/v3/ON04/README.md) · [首错复测](delivery/v3/ON05/README.md) · [接收核验](delivery/v3/GP01/README.md) · [外部日志](delivery/v3/GP02/README.md) · [旧版 CLI 参考](V2_QUICKSTART.md)
