# 从一条进位故障开始

从仓库根目录执行。以下示例假定原生 CLI 已加入 PATH。临时目录用于保留核对结果，避免覆盖同名向量。

## 1　核对端口与激励

```sh
d=$(mktemp -d)
svut -f examples/demo_alu.sv -o "$d/alu"
svut bind "$d/alu" > "$d/ports.json"
svut vectors import examples/vectors/alu.csv --width 8 --signed a,b \
  --map clock=tick,a=lhs,b=rhs,opcode=op,valid=en,reset=rst -o "$d/import.memh"
svut scenario examples/vectors/alu.stim --width 8 -o "$d/reference.memh"
cmp "$d/import.memh" "$d/reference.memh"
svut vectors arithmetic --op shift --width 8 --shift-width 3 --preview
```

在 ports.json 检查时钟有效沿、复位极性与信号方向。多个时钟时手工指定主时钟。两份 8 位向量应有 6 行，第 3 拍为空拍，拍号从 0 开始。移位示例中 3 位字段不能编码 8 或 9，预览会标明跳过。请按目标数据宽度重新编译向量。默认示例 ALU 为 16 位，移位与除法激励需另行匹配 DUT 操作码和期望规则。

## 2　让进位漏检成为失败

在生成工程的 tb/env/dut_scb.sv 文件内，找到 required_fields 用户区。参考模型使用 ADD 通道时加入以下声明。

```systemverilog
require_field("ADD", "result_o");
require_field("ADD", "carry_o");
```

参考模型独立计算加法结果和进位，并启用 check_result_o 和 check_carry_o。临时关闭后一个检查位时，即使结果正确仍应看到 SKIP。若应检 3 笔而只配对 2 笔，应看到 REQUIRED=3、CHECKED=2、MISSED=1。参考模型完全未发出的期望暂不计入该分母，见 F06。

若输出 valid_o 为单比特高有效信号，先确认协议输入接受与输出延迟，再在 tb/env/dut_protocol.sv 的 protocol0 用户区加入以下定义。

```systemverilog
`define DEMO_ALU_SVUT_OUT_VALID valid_o
```

例如输入在第 40 拍接受，协议定义延迟两拍，第 42 拍缺少输出应报 MISSING。第 43 拍无对应事务却出现 valid 应报 EXTRA。握手反压示例另见 [Ready/Valid 和 FIFO](../../examples/ready_valid/README.md)。

## 3　查看证据和重跑

用 `svut audit LOG --json` 读取单次完整日志。仅 COMPLETE 返回 0，旧日志、截断、零次触达或旁路均不据此放行。CI 可用 `--junit`。多任务分组和基准对比见 [回归索引](TRIAGE/design.md)。

Studio 历史页选择一个未通过任务。先核对原始日志和种子，再选择“原样复现”或“当前重跑”。前者要求本机输入与原记录一致，后者允许工程变化。两者都在运行页手动启动。父运行记录保留，重跑失败不能覆盖原始证据。旧记录缺少来源证明时只能按当前工程重跑。

## 4　查看改版影响

新版工程生成到独立目录，再执行 `svut impact OLD NEW`。两个参数分别指向旧、新工程根目录。按 changes 中的 name、old、new 和 reasons 核对端口与参数。references 中的 side 指出引用属于哪个目录，file、line、column 可直接定位到相应源文件。unconfigured 中缺少 expected_value 或 check_enable 的新增输出，需补齐参考模型期望或检查使能。

工具只读，改名显示为旧端口删除和新端口增加。请人工确认映射，避免将两个恰巧同宽的信号错误合并。索引是静态引用提示，无法证明条件分支在运行时命中。实际检查次数仍以仿真日志为准。

## 5　先核对采样时序，再试跑草稿

在 Studio 指令页选中一条指令，展开时序示意。以三拍输入、输出延迟 `2 4` 为例，T0 为包首，T2 为输入尾拍和计划输出 #0，T4 为计划输出 #1。数字 #0、#1 对应延迟列表的下标。使用左右键选拍，Home 回到首拍，End 到最后事件。自定义首拍条件时，输入是否接受须独立判定。

默认 mon_cb 在边沿前 #1step 采样。若寄存输出在 T1 的 NBA 阶段更新，则 T2 采到该值。图中 NBA 行用于说明寄存器更新和采样的关系，不能据此断言真实 RTL 在该拍更新。组合延迟 0 的输出与输入在同一拍采样。

在页面上应用编辑后，无须先回写正式 SV。打开「运行与结果」，有待回写草稿时点击「草稿试跑」。准备完成后先查看草稿和正式版本、接受条件及上次运行的种子。如有激励，点击「核对激励」逐列查看副本、正式工程和本次会话上次运行的配置。这些值是激励规则，实际接受的数据以仿真采样为准。缺少历史记录时不推断旧值。

选择用例和种子后手动启动。副本有独立构建、日志、波形和运行状态。先停止运行再关闭，关闭后副本随即清理。请在关闭前查看需要的结果。外部 RTL 仍从原路径读取，试跑不会冻结外部文件。使用可信的工程与仿真工具。正式运行页原有的磁盘版本运行入口保持可用。

## 6　在 Studio 中编辑并回放 25 拍激励

选择「验证 → 场景编辑器」，打开 `examples/scenarios/demo_alu.stim`，设位宽 16、种子 1。左侧是场景语句，右侧是每拍一个十六进制字的展开结果。源文件中的注释和空行不产生拍，repeat 和 idle 可将一行展开为多拍。

选中 `opcode=0 a=ones b=1`，在底部把 b 改成 2，点「应用到当前行」，观察第三拍从 `2ffff0001` 变为 `2ffff0002`。按撤销恢复。再试着粘贴多行，把其中一个 opcode 改成 2，点击「校验并定位」，修正或撤销后才能导出。场景文件只存语句，重放时应保持位宽和种子一致。

将原始场景导出到新文件，以下以仓库根目录下的 `editor.memh` 为例。该示例使用固定的 ALU 打包顺序，不能直接套用任意 DUT 引脚。

```sh
cmp editor.memh examples/scenarios/demo_alu.memh
work=$(mktemp -d)
iverilog -g2012 -s scenario_tb -Pscenario_tb.W=16 -o "$work/alu.vvp" examples/demo_alu.sv examples/scenarios/scenario_tb.sv
vvp "$work/alu.vvp" +MEM=editor.memh +N=25
```

应看到 25 拍中复位 3 拍、有效 14 拍、气泡 8 拍。复位取消 1 笔在途事务，最终比对 13 笔。

## 7　确认参考模型漏发时仍能报错

以下用 [F06 示例](../../native/tests/obligation_regression.py) 的 8 位 data_i、result_o 和 ADD 指令说明。它的三个输出延迟依次为 `2 0 2`，索引从 0 开始。索引 0 和 2 虽同拍到达，仍对应不同检查。请在新生成或已升级工程中编辑。

在 `tb/env/dut_scb.sv` 的 `required_fields` 用户区登记以下规则。请勿同时对 ADD 的 result_o 调用 require_field。

```systemverilog
require_output("ADD", 0, "result_o", 'hf, "odd");
require_output("ADD", 1, "result_o", 'hf0);
require_output("ADD", 2, "result_o", 'hf0);
```

在 `tb/env/dut_monitor.sv` 的 `output_conditions` 用户区内定义首拍条件。

```systemverilog
if (predicate == "odd") return head.data_i[0];
```

按顺序输入 0x15、0x16。索引 0 只需检查第一笔的低四位，另两个索引都需要检查两笔的高四位。RM 仍需为要比对的字段提供黄金值并开启 check_result_o。若 RM 完全停止投递，按三个索引分别漏检 1、2、2 次。

用 `svut audit sim.log --json` 查看 obligations。unreached 是条件不成立次数，waived 是携带明确豁免理由的次数，reason 是可读理由。两者均不算 checked。仅有豁免或必检规则完全未触达时，审计不会给出 COMPLETE。可直接用 [静默示例日志](evidence/obligation-silent.log) 复核，预期返回非零。
