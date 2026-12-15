# 固定延迟与工程升级

正式生成器使用 Python 3.12+ 标准库。部署时一并复制 `gen_sv_ut.py`、`core/`、`gui/`、`templates/`。生成后使用 UVS 编译仿真，UVD 查看波形。Windows 本地测试工具仅用于开发。

## 首次运行

在仓库根目录创建带参考模型的示例。目标目录应尚不存在。

```sh
python examples/build.py increment ut_increment
python examples/build.py pipe ut_pipe
python examples/build.py bus ut_bus
cd ut_pipe/sim
make all MODE=fast DEFINES=UT_ENABLE_SVA TXN_NUM=10000
```

increment 是组合加一，pipe 是两拍流水线，bus 演示简单 interface.modport。文件列表包含绝对路径，请在 UVS 主机生成或调整 rtl/rtl.f。

普通生成可使用 `python gen_sv_ut.py -f examples/pipe.sv -m pipe -o ut_custom --gui`。在 GUI 配置指令和输入采样条件，预览后生成。普通生成不会推断黄金算法，请填写 RM 并开启需要的 `check_<port>` 字段。

## 固定延迟

每笔激励驱动一个时钟周期，可用 `idle_cycles` 在激励间插入空闲拍。输入采样条件只用于标记有效拍。Monitor 将包首所在拍记作 0，依据 `out_lat` 登记每个输出的到期拍。例如 `'{2,5}` 表示在第 2 和第 5 拍各采集一次。输出采样条件不满足时跳过该次采样，后续采样时间不变。未匹配的期望会导致检查失败。异步复位清空未完成的事务和输出窗口。

## 执行和判定

- `+DRAIN_CYCLES=1024` 是默认排空上限，需要连续 8 拍空闲，再留 4 拍检查尾部。长延迟项目应同时调整 `+TIMEOUT=<纳秒>`。超出观察区间的迟到输出无法检测。
- debug 开波形和详细日志，normal 为命令行默认，fast 降低日志量并尝试复用编译，coverage 开启 UVS 覆盖率。GUI 默认 debug。WAVE、COV 和 VERBOSITY 可显式覆盖，功能覆盖组和计分检查在所有模式都保留。SVA 绑定沿用默认关闭，编译时设置 `DEFINES=UT_ENABLE_SVA`。
- fast 在 WAVE、COV 均关闭且没有 DPI 时才尝试复用。对普通文件列表、直接源码及字面量 include 计算摘要。复杂预处理、外部生成文件、环境或工具安装变化时，请执行 `make clean` 后重新编译。普通模式始终重新编译。
- `make regress` 只把零退出码、无错误、日志含唯一正式结束标记的用例计为 PASS。FAIL、UNCHECKED、TIMEOUT 和 ERROR 均使回归返回非零。用 `make report` 从当次回归日志创建 `log/report.html`，按用例和种子对比功能覆盖率、首个错误和原始日志。不同用例的覆盖率百分比不可相加。
- `make clean` 只清理约定的日志、波形、可执行文件、缓存戳和覆盖率数据库。不要把个人文件放入这些产物路径。

## 更新和迁移

```sh
python gen_sv_ut.py -f examples/pipe.sv -m pipe -o ut_custom --update --dry-run
python gen_sv_ut.py -f examples/pipe.sv -m pipe -o ut_custom --update
python -m core.migrate old_ut ut_custom
python -m core.migrate old_ut ut_custom --apply
```

保留 .ut-state.json。更新时重新传入编译宏、头文件路径以及非标准时钟/复位参数。--update 会打印端口变化，保留 USER_CODE_BEGIN/END 包围的黄金模型和控制代码。生成内容未变时保留本地修改。自动生成区域和本地内容同时变化且无法合并时停止写入。--force 会覆盖同名文件，可先附加 --dry-run 查看差异。备份位于工程根目录 .ut-backup-* 下，恢复时按相对路径拷回所需文件及对应的状态文件。

旧工程先在单独目录生成新版，再用迁移命令预览和导入协议及 RM 的常用函数体。源目录保持原样。自定义类、约束、测试用例、文件列表、旧版 GUI 配置和其他手写代码需单独核对，迁移后重新检查 DUT 接口和编译结果。

## 解析边界

支持普通对象宏与简单位置参数宏、嵌套参数、ANSI/非 ANSI、数组、符号位、包中声明的 enum 和 packed struct，以及同一预处理文本里无参数且无外部端口的 interface.modport。简单接口成员使用 `接口实例名__成员名`，限 input/output 和基础类型。复杂宏、带参数的接口、动态数组和乱序协议需手工适配。自定义类型的覆盖点按业务添加。
