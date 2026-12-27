# Ready/Valid 和 FIFO 独立示例

从仓库根目录执行。需要支持 SystemVerilog 的 Icarus 和 vvp。本工作区可先执行 `source /tmp/svenv`。两个顶层分别运行，使用 `-s` 选择其一。

```bash
d=$(mktemp -d)
iverilog -g2012 -s rv_demo -o "$d/rv" examples/ready_valid/*.sv
vvp "$d/rv" +SEED=42
iverilog -g2012 -s fifo_demo -Pfifo_demo.DEPTH=3 -Pfifo_demo.FULL_BYPASS=0 -o "$d/fifo" examples/ready_valid/*.sv
vvp "$d/fifo"
```

第一个示例把 64 个字经带代次和序号的 FIFO 回送。检查 `[FLOW_SUMMARY]` 中的 `CHECKED=64`、`PENDING=0` 和 `FAILED=0`。第二个示例将满时同拍读写设为只读，满写要保持到下一拍重试。改为 `FULL_BYPASS=1` 可在满时读出旧队首并接收新字。

- `rv_driver.sv` 提供串行调用的 `send(word, accepted)` 和稳定性监视器。
- `rv_checker.sv` 按接受次序匹配响应。将请求握手时的 `epoch`、`next_seq` 随响应带回。仿真结束前在下降沿调用 `finish_check()`。
- `fifo_boundary.sv` 中的 `fifo_boundary` 可单独连接接口一致的 FIFO。其驱动已包含边界激励和逐拍参考检查。

在仓库根目录运行 `python3 -B native/tests/flow_regression.py` 可复核正常与故障用例。追加 `--lint` 还需要 pyslang。详情见 [接口设计](../../docs/delivery/FLOW/design.md) 和 [测试记录](../../docs/delivery/FLOW/tests.md)。这些组件可单独编译，不会改变生成工程中固定延迟的行为。
