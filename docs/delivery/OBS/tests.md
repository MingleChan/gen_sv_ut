# OBS 测试与证据

环境为 Debian 13 x86_64、Python 3.12.14、pyslang 12.3.0、Icarus Verilog 和 vvp 12.0 stable。使用现有原生 CLI 加 `-t templates` 读取工作区模板，无需全量构建。

```bash
cd /workspace/gen_sv_ut
source /tmp/svenv
set -o pipefail
python3 -B native/tests/observer_regression.py /tmp/build/svut --audit | tee /tmp/observer-obs-run.log
grep -c 'PASS RESULT' /tmp/observer-obs-run.log
grep -c '^\[SVUT_ISSUE_V1\]' /tmp/observer-obs-run.log
```

本次退出 0，30 条 RESULT，11 项返回通过、19 项按预期拒绝。另有一次错误宽度绑定在产生 RESULT 前按预期 fatal。16 条 ISSUE 经 CLI 逐条核对字段，均识别为 FAIL。去掉 `--audit` 可单独运行生成、静态检查与抽取仿真。脚本依赖断言，使用普通 Python 模式。

**证据分层**　[回归入口](../../../native/tests/observer_regression.py) 在独立临时目录生成完整工程并用 benchmarks/lint.py 调用 pyslang，只用于静态编译。[抽取器](../../../native/tests/observer_extract.py) 从生成 SV 保留实际端口宏、比较与日志函数、周期赋值、复位片段、尾拍、排空和环境返回逻辑。[测试顶层](../../../native/tests/observer_tb.sv) 用 Icarus 编译并运行真实 demo_alu RTL，在上升沿前稳定区采样，用可控选择器改变观察线。将虚接口替换为模块连线，到期表简化为 128 位时间表，同拍多项用 shared 模拟。替代邮箱、RM、SCB、日志器和时钟等待。未执行完整类环境。每个普通负例要求退出 1、结果 ok=0、明确 OBSERVER_REJECT，且核对事件、计数和周期，工具异常不能抵作成功。

## O01　绑定和兼容

| 项目 | 期望 | 实测 |
|---|---|---|
| 原生与 Python 生成 | 三个模板产物相同 | 逐字节一致 |
| increment 无 valid、demo 未绑定及绑定、改名 done_o、两种更新工程 | 可静态编译 | 6 次 pyslang 通过 |
| missing_pin、result_o | 不存在的字段静态失败，多位信号运行拒绝 | pyslang 定位 missing_pin，vvp 提示 requires a single bit，退出 1 |
| 旧协议形态升级 | 原生、Python 都保留已有 protocol0，再改模板时保留宏 | 临时移除 OBS 协议增量模拟旧形态，两轮 --update 均保留手写赋值和后加绑定 |
| 未绑定 legacy | 忽略到期 X 与额外脉冲 | 0 次观察，交付 1 笔，时间戳 42，通过 |
| 未绑定及已绑定 filtered | 过滤器拒绝投递且物理值正确 | 两例交付均为 0，观察分别 0、44 次，通过 |
| 绑定 normal | C40 接收、C42 正确响应 | 44 次观察，交付 1 笔且周期 42，通过 |
| done_o extra | 事件字段使用真实引脚名 | C43 EXTRA，FIELD=done_o，拒绝 |

## O02　逐拍窗口

| 用例 | 期望 | vvp 实测 |
|---|---|---|
| extra | C43 窗口外多发 | EXTRA，0→1，CH=-，仅原 C42 交付 1 笔 |
| missing | C42 拉低 | MISSING，1→0，CH=ADD，旧过滤默认交付 1 笔，最终拒绝 |
| filtered_missing | 拒绝数据采样仍要检查 | C42 MISSING，交付 0 笔，拒绝 |
| late | C42 缺、C43 多 | 计错 2 次，只打印 C42 MISSING |
| burst | C40、C41 连续接收 | 交付 2 笔，末笔 C43，无错误 |
| shared | 同拍两项共用物理 valid | 交付 2 笔，只记 1 次 MISSING，CH=- |
| unsafe | 通道含空格 | C42 MISSING，CH=-，日志可解析 |
| comb | 零延迟窗口与同拍注入有效 | C0 交付 1 笔，无错误 |

## O03　四态及复位

| 用例 | 期望 | vvp 实测 |
|---|---|---|
| x_due、z_due | 到期未知均失败 | 两例 C42 VALID_X，EXP=1，ACT 分别为 x、z |
| x_idle、z_idle | 空拍未知均失败 | 两例 C0 VALID_X，EXP=0，ACT 分别为 x、z |
| disabled | 禁用拍高电平不计 | 解除后计 1 拍，0 错 |
| cancel | C40 登记后立即复位 | 复位后运行 44 拍，总观察 85 次，无交付、无误报 |
| after_reset | 复位后首拍无来源高电平 | C0 EXTRA，总观察 42 次，拒绝 |
| reset_tail | 尾拍等待被复位清除 | 已交付 C42，复位后 1 拍结束，pending=0 |
| sticky | 首错、复位、再错 | 累计 2 错，只报第一个 C0 EXTRA，最终拒绝 |

每次复位均在保持期间分别注入 X 和 1，并断言 tick=0、无在途窗口。

## O04　收尾与传播

| 用例 | 期望 | vvp 实测 |
|---|---|---|
| 未绑定 drain | 不增加排空等待 | 54 个工作拍、0 次观察，通过 |
| 已绑定 drain | 加入最后一次观察 | 55 个工作拍和 55 次观察，通过 |
| drain_extra、drain_last | C43 或最后安全拍 C54 多发 | 分别报告对应周期的 EXTRA，交付数均为 1，环境结果 0 |
| bypass | 绕过 SCB 仍受观察器约束 | C43 EXTRA，环境结果 0 |
| stop_early | 旁路下刚到期便停止 | pending=1，虽无物理差异仍拒绝 |
| timeout | drain 预算 1 拍 | 46 个工作拍，保留超时失败 |
| scb_fail | 仅 SCB 返回假 | 观察错误 0，环境结果 0 |

两条原始事件示例来自抽取仿真。

```text
[SVUT_ISSUE_V1] KIND=MISSING CH=ADD TXN=- CYCLE=42 FIELD=valid_o EXP=1 ACT=0
[SVUT_ISSUE_V1] KIND=EXTRA CH=- TXN=- CYCLE=54 FIELD=valid_o EXP=0 ACT=1
```

完整回归标准输出 SHA-256 为 `ecb16936097f1e410c536fdd3fc0be0b34ca977bdfb278249302493371524414`。抽取适配阶段曾遇到 vvp 在字符串循环内提前返回时崩溃，改用循环完成后统一返回并复测。当前 PATH 未发现 uvs、uvsim，商业仿真、完整线程调度和 UVD 波形留待 V01。
