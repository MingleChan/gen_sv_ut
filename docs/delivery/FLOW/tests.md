# FLOW 测试记录

本记录复用已完成的两轮独立回归。环境为 Debian 13 x86_64、Python 3.12.14、Icarus Verilog 12.0 stable、vvp 12.0 stable、pyslang 12.3.0。工作目录为 `/workspace/gen_sv_ut`。以下是原测试命令，分节命令复用同一临时目录和已编译的协议夹具。

```bash
cd /workspace/gen_sv_ut
source /tmp/svenv
d=$(mktemp -d)
python3 -B native/tests/flow_regression.py --lint > "$d/flow.log"
sha256sum "$d/flow.log"
iverilog -g2012 -s flow_protocol_tb -o "$d/proto" examples/ready_valid/*.sv native/tests/flow_protocol_tb.sv
```

[回归脚本](../../../native/tests/flow_regression.py) 每轮执行 82 次 vvp。39 个正常用例返回 0，43 个负例按预期返回 1，回归入口返回 0。负例必须匹配唯一首因、拍号和对应的 FLOW_REJECT 或 FIFO_REJECT，工具异常不计命中。两轮标准输出经 cmp 核对一致，已有日志 `/tmp/flow-lab-add.log` 的 SHA-256 为 `44474f7f15ed60f0ed264ad02cf2228de7f657b64925f811c62ada4e2a81ca99`。pyslang 静态编译三个顶层得到 0 错误、0 警告，单独记录，不计入实仿次数。

## P03 弹性握手驱动

```bash
for c in stall0 stall1 stall8 abort; do vvp "$d/proto" +CASE=$c; done
vvp "$d/proto" +CASE=mid_change
```

最后一项预期退出 1。表中三元组依次为接受、首次可用、完成的协议拍。所有用例均由 [flow_protocol_tb.sv](../../../native/tests/flow_protocol_tb.sv) 驱动，合计 6 个正常、3 个负例。

| 用例 | 期望 | 实测 |
|---|---|---|
| stall0、stall1、stall8 | 停顿期间无接受，释放后各接受一次 | 分别为 0/1/1、1/2/2、8/9/9，均接受和检查 1 笔 |
| ready_x、ready_z | 未知或高阻 ready 各保持两拍，不应误消费 | 两例均为 2/3/3，各接受 1 笔 |
| change | 释放反压的接受沿改变载荷应失败 | C1 REQ_UNSTABLE，1/2/2 |
| mid_change | 反压期间短暂改变载荷，即使随后恢复也失败 | C1 REQ_UNSTABLE，3/4/4 |
| withdraw | 阻塞中撤回 valid 应失败 | C1 REQ_UNSTABLE，2/3/3 |
| abort | 请求等待时异步复位，放弃旧字，恢复后只接受新字 | 拉低复位后 1 ns 检查 valid 和载荷均清零，旧调用未接受。第 2 代新字为 1/2/2 |

## P04 动态输出匹配

```bash
iverilog -g2012 -s rv_demo -o "$d/rv" examples/ready_valid/*.sv
vvp "$d/rv" +SEED=42
for c in comb held; do vvp "$d/proto" +CASE=$c; done
for c in drop replay late; do
  rc=0
  vvp "$d/proto" +CASE=$c > "$d/$c.log" || rc=$?
  test "$rc" = 1
  grep FLOW_ISSUE "$d/$c.log"
done
```

定向对端的 MAX_LATENCY 为 4。下表每个负例只打印一条首因。13 个定向用例中有 3 个正常、10 个负例。

| 用例 | 期望 | 实测 |
|---|---|---|
| comb、bounded | 同拍响应和恰好到上限均允许 | 0/0/0、0/4/4，均检查 1 笔 |
| held | 首次可用后等待 ready，不能重复匹配或误超时 | 接受 C0，可用 C1，完成 C9，检查 1 笔 |
| rsp_change | 反压中改变响应应失败 | C2 RSP_UNSTABLE |
| drop | 跳过队首 0 先返回 1，不能错配 | C2 GAP，SEQ=0，检查 0 笔、在途 2 笔 |
| replay | 重发已完成的 0 不得重复计数 | C2 REPLAY，仅检查 1 笔 |
| late、timeout | 超限拍首次出现与超限仍未出现应可区分 | C5 分别为 LATE、TIMEOUT，前者完成 1 笔，后者保留 1 笔 |
| missing、extra | 提前收尾仍有在途或无源响应均失败 | C1 MISSING、C0 EXTRA |
| data、unknown、tag_x | 数据差异、双方同为 X、序号未知均失败 | C1 分别为 DATA、UNKNOWN_DATA、UNKNOWN_TAG，未知标签未弹出队首 |

另用真实 FIFO 回送标签和数据。深度 1、3、16，FULL_BYPASS 为 0、1，各运行种子 1、42、102，共 18 组。每组期望接受和比对 64 笔，取消、剩余和失败均为 0。实测合计 1,152 笔，全部接受、可用、完成拍和独立 Python 队列推演一致。

| 深度及旁路 | 按种子顺序的末笔完成拍 | 按种子顺序的最长可用后等待拍数 |
|---|---|---|
| 1，关闭 | 200、184、192 | 7、5、4 |
| 1，开启 | 142、129、116 | 8、4、5 |
| 3 和 16，两种模式各自实测 | 142、129、116 | 8、4、5 |

默认深度 3、旁路开启、种子 42 的原始记录节选如下。

```text
[FLOW_COMPLETE] EPOCH=1 SEQ=0 ACCEPT=0 AVAILABLE=1 COMPLETE=2
[FLOW_COMPLETE] EPOCH=1 SEQ=63 ACCEPT=122 AVAILABLE=128 COMPLETE=129
[FLOW_SUMMARY] ACCEPTED=64 CHECKED=64 CANCELLED=0 PENDING=0 FAILED=0
```

## P05 复位与清空

```bash
for c in reset kill flush; do vvp "$d/proto" +CASE=$c; done
for c in stale only_cancel; do
  rc=0
  vvp "$d/proto" +CASE=$c > "$d/$c.log" || rc=$?
  test "$rc" = 1
  grep FLOW_ISSUE "$d/$c.log"
done
```

合计 5 个正常、6 个负例。计数列为接受/已检/取消/在途。回归逐项检查每次取消的原因、拍号、代次、序号和取消前后数量。

| 用例 | 期望及实测 | 计数 |
|---|---|---|
| reset | C2 取消两笔，第二代序号 0 在 C3 完成 | 3/1/2/0 |
| stale | 同数据同序号的旧代响应 C3 报 STALE，新字仍在途，C4 才完成 | 3/1/2/0 |
| flush | C2 清空沿前两笔，保留同沿新收的序号 2，C3 完成 | 3/1/2/0 |
| kill | C3 仅删除序号 1，剩余 0 和 2 分别在 C4、C5 完成 | 3/2/1/0 |
| kill_miss | 错代与不存在的序号各移除 0 笔，原请求 C3 完成 | 1/1/0/0 |
| kill_held | 已可用未完成的队首被取消，只检查后续序号 1 | 2/1/1/0 |
| kill_x | C1 UNKNOWN_KILL，移除 0 笔 | 1/1/0/0 |
| reset_only、only_cancel | 全部由复位或 flush 取消，分别在 C2、C3 报 UNCHECKED | 各 2/0/2/0 |
| sticky | C1 DATA 不因后续复位和正常响应被抹去 | 2/2/0/0 |
| cancel_replay | C3 返回已取消的序号 0，报 REPLAY，后续 1 仍可完成 | 2/1/1/0 |

```text
[FLOW_CANCEL] REASON=RESET CYCLE=2 EPOCH=1 SEQ=- BEFORE=2 REMOVED=2 AFTER=0
[FLOW_CANCEL] REASON=KILL CYCLE=3 EPOCH=1 SEQ=1 BEFORE=3 REMOVED=1 AFTER=2
```

## S10 FIFO 边界模板

```bash
iverilog -g2012 -s fifo_demo -Pfifo_demo.DEPTH=3 -Pfifo_demo.FULL_BYPASS=0 -o "$d/fifo" examples/ready_valid/*.sv
vvp "$d/fifo"
```

完整矩阵由本页首条回归命令执行。正常用例要求写读相等、排空、经过所有占用值，在每拍核对空满、握手、队首数据及水位。实测每项均有 3 次空读请求。每行写入数也等于读出数。

| 深度 | 满时旁路 | 低/高门限 | 写入 | 同拍读写 | 阻塞写 | 占用位图 |
|---:|---:|---|---:|---:|---:|---|
| 1 | 0 | 0/1 | 4 | 0 | 4 | 3 |
| 1 | 1 | 0/1 | 4 | 3 | 1 | 3 |
| 3 | 0 | 1/2 | 11 | 1 | 8 | f |
| 3 | 1 | 1/2 | 11 | 8 | 1 | f |
| 16 | 0 | 1/15 | 50 | 1 | 34 | 1ffff |
| 16 | 1 | 1/15 | 50 | 34 | 1 | 1ffff |
| 16 | 1 | 3/12 | 50 | 34 | 1 | 1ffff |

仅在临时副本修改唯一匹配的 RTL 语句。每个默认深度和策略组合分别提前置满、漏掉第 DEPTH+1 次写、把高水位比较改成严格大于、颠倒满时策略。下表为各预期类型的实测首错拍，斜线左右对应旁路 0 和 1。24 个变体均返回 1，无成功汇总，原 FIFO 文件前后字节相同。

| 深度 | 早满 FULL | 回绕漏写 DATA | 水位 HIGH | 策略 READY |
|---:|---|---|---|---|
| 1 | 0/0 | 4/3 | 1/1 | 3/3 |
| 3 | 3/3 | 8/7 | 3/3 | 6/6 |
| 16 | 16/16 | 47/33 | 16/16 | 19/19 |

以上实仿覆盖独立组件、脚本化违约对端和示例 RTL。没有运行生成器集成、主项目全量构建、CTest 或商业工具验收。
