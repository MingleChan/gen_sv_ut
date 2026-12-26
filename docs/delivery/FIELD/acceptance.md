# FIELD 验收记录

依据 `docs/delivery/spec.psv` F01 至 F05，开发基线为 05fe9f5。复核使用 `source /tmp/svenv`，在工程根目录重跑以下命令。类仿真 15 例输出与原证据 `/tmp/classchk` 逐字节一致，diff 返回 0。另一回归返回 0，覆盖 6 组双端生成、静态编译、16 例 vvp 隔离实仿、审计解析和双端更新。复现命令、逐例期望和原始日志摘录见 [tests.md](tests.md)。

```bash
python3 -B native/tests/field_class.py /tmp/field-vtest/Vfield_scoreboard | diff -u /tmp/classchk -
python3 -B native/tests/field_regression.py /tmp/build/svut --audit --require-tools
```

## F01　声明必检输出

**通过。** 按通道、端口名幂等登记，支持 output 和 inout。channel 用例中 ADD 重复注册后仅有一条 carry_o 记录，XOR 不受影响。legacy、bypass 保留旧行为，invalid 和 bypass_conflict 拒绝无效配置。原生和 Python 更新均保留 required_fields、constraints、randomize 用户区并拒绝区外冲突。配置入口见 [design.md](design.md)。

**风险。** 通道名的业务含义由用户定义。拼写合法但从未到达的通道只产生零次汇总，不能据此宣称完整验证。

## F02　逐字段计数

**通过。** partial 向真实计分板提交两笔成功配对并保留一笔期望。实测 `REQUIRED=3 CHECKED=2 MISSED=1 UNKNOWN=0 DIFF=0`，尾标 COUNT=1，首错 MISSING 的 TXN=19、CYCLE=-，最终报告拒绝通过。reset 只计复位后的一笔。array 中二维 lanes 和 pad 各计一次，尾标 COUNT=2。所有样例均满足应检等于已检加漏检。

**风险。** 分母覆盖配对与计分板剩余期望队列，不检测 RM 根本没有发出的期望。复位清除在途项。提前熔断可能没有完整汇总，须按证据不全处理。

## F03　部分漏检阻断通过

**通过。** complete 与 skip 使用同一输入 ff、结果 5a、进位 1。前者通过，后者即使进位相等也返回失败并输出 SKIP。mixed 的 result_o 实检 10，carry_o 实检 9、漏检 1，只有一笔事务失败。zero 仍受零使能保护。

**风险。** 本次直接调用类方法验证计分板结论。完整测试顶层、用例调度和真实 DUT 反压路径由集成验收覆盖。

## F04　四态未知值检查

**隔离四态判据通过，完整四态类联仿待验。** Icarus/vvp 运行提取的字段审计逻辑。same_x、same_z 均报 UNKNOWN，DIFF=0。exp_z、act_z、exp_x、act_x 均同时计 UNKNOWN=1 和 DIFF=1。known 和 array 无误报，array_x 对同 Z 和另一元素的差异各计一次。

**风险。** Icarus 无法编译完整类台，数组隔离夹具需要先将动态下标元素读入同宽四态临时量。Verilator 二态执行只用于已知值用例，禁止用于 X/Z 验收。未取得商业四态工具的类级运行证据。

## F05　计分板首错事件

**通过计分板范围的判据。** diff 首笔同时有两个字段差异且下一笔再次出错，仅输出一次 DIFF，内容为 ADD、输入 17、周期 42、carry_o、期望 1、实际 0，旧差异表和输入快照仍在。clone 保留周期，未使用 ACT 序号 999。missing、extra 和 no_cycle 分别验证无实际拍、无输入编号及缺省周期的占位符。

**风险。** 类台显式注入采样 tick。实际采样沿和 monitor 赋值由 OBS 与集成验证。每个计分板实例锁定自身首错，其他观察者可以独立输出事件。本记录不代表 UVS/UVD 全工程验收。
