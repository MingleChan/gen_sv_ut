# 单时钟流控与工程升级

正式生成器使用 Python 3.12+ 标准库。部署时一并复制 `gen_sv_ut.py`、`core/`、`gui/`、`templates/`。生成后使用 UVS 编译仿真，UVD 查看波形。Windows 本地测试工具仅用于开发。

## 首次运行

在仓库根目录创建带参考模型的例子。四个例子都要求目标目录尚不存在。

```sh
python examples/build.py elastic ut_elastic
python examples/build.py fifo ut_fifo
python examples/build.py pipe ut_pipe
python examples/build.py bus ut_bus
cd ut_elastic/sim
make all MODE=fast DEFINES=UT_ENABLE_SVA TXN_NUM=10000 EXTRA_ARGS="+STALL_PCT=40 +TIMEOUT=10000000"
```

elastic 每次握手接收一个数并输出加一结果。fifo 验证高有效 stall，pipe 验证两拍固定延迟，bus 演示同一源文件中的简单 interface.modport。生成工程的文件列表包含绝对路径，请在实际运行 UVS 的主机上生成，或相应调整 rtl/rtl.f。

要配置自己的 DUT，可参考以下命令。普通生成不会猜测黄金算法，请在 `dut_rm.sv` 填写期望值和 `check_<port>`。GUI 中选择对应端口、反压百分比和运行模式，点“预览差异”再“生成代码”。已绑定的输入 valid 和下游流控引脚归驱动器管理，手工约束不会改变实际驱动值。

```sh
python gen_sv_ut.py -f examples/elastic.sv -m elastic -o ut_custom --in-valid in_valid --in-ready in_ready --out-valid out_valid --out-ready out_ready --gui
```

| 选项 | 从 DUT 看 | 采样或驱动约定 |
|---|---|---|
| --in-valid | 输入 | 载荷有效时驱动 1，空闲时 0 |
| --in-ready / --in-stall | 输出 | 分别等到 1 或 0，二选一。阻塞期间有效位和载荷保持，激励不出队 |
| --out-valid | 输出 | 开启按握手采集。只在 valid 为 1 且下游允许时取一次队首 |
| --out-ready / --out-stall | 输入 | 独立线程驱动，二选一，空闲与排空期间继续变化 |
| --freeze | 输出 | 全流水线冻结。只有该位为 0 时，输入、输出、固定延迟及 RM 一起前进 |

阻塞有三种常见情况。

1. **只有输入忙信号**。用 `--in-stall busy`。旧指令仍能返回结果，输出延迟从实际接收拍开始计。
2. **全流水线停顿**。使用 `--freeze stall_o`。如果配置下游 ready/stall 而没有 out-valid，则下游阻塞也视为全局冻结。仅适用于能够同步冻结的 DUT。
3. **输出拍数不确定**。使用 `--out-valid`，可同时指定上下游流控。每个输入包首按指令表 out_lat 的元素数量登记预期输出，数值不再限定完成时间。比如 `'{2,5}` 对应两次独立的有效传输。RM 计算完即可排队，允许输入停顿期间输出继续传输。默认单指令用 beat_valid 作为包首，多拍拼包应另配首拍条件。

弹性模式假设一个物理输出流，按输入包首顺序返回，同一包的多个输出也按表中顺序返回。不同 kind 可以使用不同 RM，实际响应按队首归属。若有交错返回、按 ID 乱序或多条独立物理流，应配置独立的采样和路由逻辑，不能仅依据 valid 判断归属。没有输出 valid 或可观测的冻结条件时，无法从数据值唯一推断未知延迟。

`is_in_handshake` 仍用于采样过滤。会阻止驱动器释放下一笔的条件应放在流控引脚配置中。对于只有包首有协议有效位的多拍数据，可不绑定 in-valid，改用指令表条件识别首拍。驱动器每次发送一个数据拍。固定模式的 out_lat 在有效推进的拍上计数，延迟 0 支持当拍输出。异步复位中止当前请求，清空未完成的期望和窗口，复位释放后继续后续请求。中止的请求不会自动重放。

## 执行和判定

- `+STALL_PCT=0..100` 仅对已绑定的下游引脚有效。默认 0，100 用于永久阻塞的超时测试。通过 SEED 固定随机种子。
- `+DRAIN_CYCLES=1024` 是默认排空上限，需要连续 8 拍空闲，再留 4 拍检查尾部。长延迟项目应同时调整 `+TIMEOUT=<纳秒>`。超出观察区间的迟到输出无法检测。
- debug 开波形和详细日志，normal 为命令行默认，fast 降低日志量并尝试复用编译，coverage 开启 UVS 覆盖率。GUI 默认 debug。WAVE、COV 和 VERBOSITY 可显式覆盖，功能覆盖组和计分检查在所有模式都保留。SVA 绑定沿用默认关闭，编译时设置 `DEFINES=UT_ENABLE_SVA`。
- fast 在 WAVE、COV 均关闭且没有 DPI 时才尝试复用。对普通文件列表、直接源码及字面量 include 计算摘要。复杂预处理、外部生成文件、环境或工具安装变化时，请执行 `make clean` 后重新编译。普通模式始终重新编译。
- `make regress` 只把零退出码、无错误、日志含唯一正式结束标记的用例计为 PASS。FAIL、UNCHECKED、TIMEOUT 和 ERROR 均使回归返回非零。用 `make report` 从当次回归日志创建 `log/report.html`，按用例和种子对比功能覆盖率、首个错误和原始日志。不同用例的覆盖率百分比不可相加。
- `make clean` 只清理约定的日志、波形、可执行文件、缓存戳和覆盖率数据库。不要把个人文件放入这些产物路径。

## 更新和迁移

```sh
python gen_sv_ut.py -f examples/elastic.sv -m elastic -o ut_custom --update --dry-run
python gen_sv_ut.py -f examples/elastic.sv -m elastic -o ut_custom --update
python -m core.migrate old_ut ut_custom
python -m core.migrate old_ut ut_custom --apply
```

保留 .ut-state.json。更新时重新传入编译宏、头文件路径以及非标准时钟/复位参数。省略流控引脚会沿用上次映射，指定任意引脚会替换整组映射，--clear-flow 清空映射。--update 会打印端口变化，保留 USER_CODE_BEGIN/END 包围的黄金模型和控制代码。生成内容未变时保留本地修改。自动生成区域和本地内容同时变化且无法合并时停止写入。--force 会覆盖同名文件，可先附加 --dry-run 查看差异。备份位于工程根目录 .ut-backup-* 下，恢复时按相对路径拷回所需文件及对应的状态文件。

旧工程先在单独目录生成新版，再用迁移命令预览和导入协议及 RM 的常用函数体。源目录保持原样。自定义类、约束、测试用例、文件列表、旧版 GUI 配置和其他手写代码需单独核对，迁移后重新检查 DUT 接口和编译结果。旧 GUI 配置缺少流控元数据时需要重新生成工程。

## 解析边界

支持普通对象宏与简单位置参数宏、嵌套参数、ANSI/非 ANSI、数组、符号位、包中声明的 enum 和 packed struct，以及同一预处理文本里无参数且无外部端口的 interface.modport。简单接口成员使用 `接口实例名__成员名`，限 input/output 和基础类型。复杂宏、带参数的接口、动态数组和乱序协议需手工适配。自定义类型的覆盖点按业务添加。
