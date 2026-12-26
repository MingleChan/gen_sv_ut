# FAULT 测试记录

在 `05fe9f5` 的共享工作区执行。环境为 Debian 13 x86_64、Python 3.12.14、Icarus Verilog 12.0 stable 和 vvp 12.0 stable。后两者均来自 `/tmp/qt/usr/bin`。以下命令按 Bash 编写。所有 SV 实测均先编译，再运行 vvp。无静态语法检查替代实仿的情况。

```bash
cd /workspace/gen_sv_ut
source /tmp/svenv
command -v iverilog vvp
iverilog -V 2>&1 | head -1
vvp -V 2>&1 | head -1
python3 --version
d=$(mktemp -d)
```

## T01　直接运行独立夹具

```bash
iverilog -g2012 -s fault_tb -Pfault_tb.W=16 -o "$d/direct.vvp" \
  examples/demo_alu.sv examples/fault_lab/fault_tb.sv
vvp "$d/direct.vvp"
vvp "$d/direct.vvp" +CASE=reset
# 下三项预期退出 1
vvp "$d/direct.vvp" +CASE=empty || test "$?" -eq 1
vvp "$d/direct.vvp" +CASE=carry +NO_CHECKS || test "$?" -eq 1
vvp "$d/direct.vvp" +CASE=bad || test "$?" -eq 1
python3 -B native/tests/fault_tests.py -v FaultTests.test_t01_direct_vvp
```

| 输入 | 期望 | vvp 实测关键行 | 退出码 |
|---|---|---|---|
| 默认 | 背靠背和气泡交替，无差异 | `FAULT_SUMMARY burst 16 9 5 0 5 5 10 0` | 0 |
| reset | 复位取消一笔，复位前后各比一笔 | `FAULT_SUMMARY reset 16 7 3 1 2 2 4 0` | 0 |
| empty | 零笔拒绝 | `FAULT_EVENT 4 NO_INPUT`，汇总为 `empty 16 4 0 0 0 0 0 1` | 1 |
| carry + NO_CHECKS | 有响应、零字段也拒绝 | `FAULT_EVENT 4 UNCHECKED`，汇总为 `carry 16 4 1 0 1 1 0 1` | 1 |
| bad | 非法选择不得算抓到故障 | `Unsupported CASE=bad`，无 `FAULT_ORACLE_REJECT` | 1 |

初次运行的动态字符串 case 选择器触发了 vvp 断言中止。保留原夹具，将选择器改成定宽向量后复测，上表五项均符合预期。该次工具崩溃未计入有效仿真。

## T02　隔离副本、故障与对照

```bash
sha256sum examples/demo_alu.sv
python3 -B native/tests/fault_lab.py > "$d/report.json"
python3 -B native/tests/fault_lab.py > "$d/repeat.json"
cmp "$d/report.json" "$d/repeat.json"
sha256sum examples/demo_alu.sv "$d/report.json"
python3 -B native/tests/fault_tests.py -v \
  FaultTests.test_t02_isolation_and_anchors FaultTests.test_t02_matrix_and_snapshots
```

每一行在 W=1、16、33 下分别编译、运行。下表“期望事件”在三个宽度均与实测有序事件列表完全相同。P 表示 PASS，vvp 返回 0。D 表示 DETECTED，vvp 返回 1，且有夹具拒绝标识。计数按“工作拍/发送/取消/到期/实际有效/检查字段”排列，三个宽度实测一致且等于预算。每行的三个字母按 W=1、16、33 排列。

| 用例 | 期望事件（拍号与原因） | 实测计数 | 实测结果 |
|---|---|---|---|
| baseline | 无，连发和间隔均正确 | 9/5/0/5/5/10 | P P P |
| overflow | 无，全 1 加 1 | 4/1/0/1/1/2 | P P P |
| zero_operands | 无，两个零操作数 | 4/1/0/1/1/2 | P P P |
| xor | 无，最高位掩码 | 4/1/0/1/1/2 | P P P |
| reset | 无，取消在途输出 | 7/3/1/2/2/4 | P P P |
| xor_control | 清进位变体运行 XOR，无误报 | 4/1/0/1/1/2 | P P P |
| idle_control | 空拍结果 X，无误报 | 9/5/0/5/5/10 | P P P |
| carry_loss | 2:CARRY | 4/1/0/1/1/2 | D D D |
| burst_loss | 2:CARRY，5:CARRY | 9/5/0/5/5/10 | D D D |
| zero_corrupt | 2:RESULT | 4/1/0/1/1/2 | D D D |
| drop_valid | 2:MISSING_VALID | 4/1/0/1/0/0 | D D D |
| extra_valid | 3:EXTRA_VALID | 4/1/0/1/2/2 | D D D |
| late | 2:MISSING_VALID，3:EXTRA_VALID | 4/1/0/1/1/0 | D D D |
| x_valid | 2:UNKNOWN_VALID | 4/1/0/1/0/0 | D D D |
| x_carry | 2:UNKNOWN_CARRY | 4/1/0/1/1/2 | D D D |
| x_result | 2:UNKNOWN_RESULT | 4/1/0/1/1/2 | D D D |
| z_result | 2:UNKNOWN_RESULT | 4/1/0/1/1/2 | D D D |
| sync_only | 2:ASYNC_RESET | 7/3/1/2/2/4 | D D D |
| no_checks | 4:UNCHECKED | 4/1/0/1/1/0 | D D D |
| masked_loss | 4:UNCHECKED | 4/1/0/1/1/1 | D D D |
| no_input | 4:NO_INPUT | 4/0/0/0/0/0 | D D D |

### 原始证据与隔离检查

- W=1 的抓取快照顺序为 valid、carry、result。进位丢失的期望和实际为 `110 → 100`。晚一拍依次为 `110 → 000`、`000 → 110`。四个未知态用例均期望 `110`，实际分别为 `x10`、`1x0`、`11x`、`11z`。
- W=33 的进位丢失为 `11000000000000000000000000000000000 → 10000000000000000000000000000000000`。三个宽度的进位及四态用例均在独立测试中逐位核对快照，包含 33 位 X 和 33 位 Z。
- 原 RTL 执行前后 SHA-256 均为 `022762c435c29d0c0a9ae01c5797d0d516e53a211837ae2044c64b4320d67d53`。两轮报告 cmp 返回 0，报告 SHA-256 为 `34d0b91a8ffbf418cc0dc4847591188428e0c838d9d968287acffea7a37d68ba`。报告可按上方命令重新导出。
- `test_t02_matrix_and_snapshots` 在含空格的临时路径、非仓库工作目录运行入口。63 项完成后临时根目录为空，母本字节不变。`test_t02_isolation_and_anchors` 对每个替换点分别删去、重复锚点，实测全部拒绝。后者是字符串变换单测，不计入 RTL 仿真数。

## T03　逐例结果与异常路径

```bash
python3 -B native/tests/fault_tests.py -v
python3 - "$d/report.json" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf8") as f:
    r = json.load(f)
print(r["scope"], r["counts"], r["exit_code"])
assert r["ok"] and len(r["cases"]) == 63
assert all(c["observed"] == c["expected"] for c in r["cases"])
PY
```

入口实测退出 0，作用域为 `standalone_demo_alu_oracle`。汇总如下。

```json
{"PASS":21,"DETECTED":42,"MISSED":0,"FAIL":0,"ERROR":0}
```

| 测试路径 | 预期 | 实测及证据类型 |
|---|---|---|
| test_t03_miss_wrong_reason_and_false_alarm | 故意不注入，仍要求进位故障 | 真实基线运行得到 MISSED |
| 同组第二例 | 实际翻结果位，却要求进位错误 | 实仿 FAIL |
| 同组第三例 | 对清进位变体要求正常通过 | 实仿 FAIL |
| 同组第四例 | 要求在第 3 拍报进位错 | 实仿第 2 拍报错，FAIL |
| 同组第五例 | 对正常响应错误地预算零字段 | 实仿检查 2 字段，FAIL。五例合并退出 1 |
| test_t03_bad_transcript | 空记录、仅事件、退出码 0/−9/2 与拒绝冲突、缺事件、缺 fatal、重复汇总、错场景、短快照、额外错误、错误 fatal 标识 | 12 个构造日志逐个抛出 ValueError。仅验证解析器 |
| test_t03_missing_tools_and_compile_error | 空 PATH、临时 RTL 语法破坏、模拟超时均不得计分 | 分别得到 ERROR 和退出码 2。前两项实际启动失败或编译失败，最后一项通过 mock 抛出 TimeoutExpired |

完整回归实测 `Ran 6 tests`、`OK`。回归会再次运行矩阵，结果按每轮 63 项统计，不把重复运行累加为不同覆盖。未运行全量构建、CTest、生成工程、真实 UVS、Windows 或其他版本 Icarus。没有对产品模板的实仿结论。
