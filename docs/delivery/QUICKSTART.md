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
