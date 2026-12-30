# UX00-03 · 冻结 v2 的 GUI 全量重放与补测

**唯一一次全量 CTest 未全绿。** 被测源码为 `036e99d4c9c92e133cd784620f70bd04abe78dff`。首轮 153 项中 150 项通过，E07 超时，M03 一项失败、一项因前置失败未运行。后两轮只补测指定子集。下表分轮计数，[153 项对照表](attempts.tsv) 按原注册序号列出每轮结果和 JUnit 秒数，横杠表示该轮未选。

| 轮次 | 选中 | 通过 | 超时 | 失败 | 依赖阻断 | CTest 退出码 | 记录 |
|---|---:|---:|---:|---:|---:|---:|---|
| 全量 | 153 | 150 | 1 | 1 | 1 | [8](full/ctest.exit) | [日志](full/ctest.log) · [JUnit](full/results.xml) · [发现](full/discovery.json) |
| 首次补测 | 3 | 1 | 0 | 1 | 1 | [8](recheck/ctest.exit) | [日志](recheck/ctest.log) · [JUnit](recheck/results.xml) · [发现](recheck/discovery.json) |
| 补齐解析器后 | 2 | 2 | 0 | 0 | 0 | [0](recheck-aisyntax/ctest.exit) | [日志](recheck-aisyntax/ctest.log) · [JUnit](recheck-aisyntax/results.xml) · [发现](recheck-aisyntax/discovery.json) |

首轮 JUnit 将超时和普通失败合计为两个 failure，另一个 testcase 标记为 notrun，原因为 Fixture dependency failed。CTest 文本将三项都计入未通过。[原统计](full/counts.json) 把 notrun 归入 SKIPPED，故[原对账程序退出 1](full/counts.exit)。这里依照原始原因单列，未把前置阻断当作已执行失败或通过。

## 定位与边界

- **E07 · #94 parameter_sweep_ui** 首轮打印实际编辑、过滤、预览、取消与续跑结果后出现 QProcess 析构时子进程尚在运行的警告，240.078 秒超时。首次补测同一 offscreen 命令用时 11.6116 秒并通过。日志无法独立证明超时的唯一原因。
- **独立 E07 探针** [副本摘要](e07-direct/versions.sha256) 记录 CLI 和测试程序复制前后分别相同。[offscreen](e07-direct/offscreen/test.log) 退出 0，[Xcb](e07-direct/xcb/test.log) 在 `verifyMenu` 仍持有焦点时无法取得真实单元格编辑器，断言失败并退出 134。两个直接执行结果均未加入上述 CTest 计数，Xcb 风险仍保留。
- **M03 · #132 ai_draft_actual** 首轮指定整个 Python site-packages，计划阶段因隔离包目录超过条目上限退出 2。首次补测把唯一变动的发现参数 `--pyslang-dir` 改为独立目录，随后准备阶段因 [nanobind_backend 未安装](recheck/syntax.log) 退出 2。[首次目录摘要](recheck/pyslang.sha256) 的 22 项在[第二次补测](recheck-aisyntax/pyslang.sha256) 中均保持不变，新增 7 项属 nanobind_backend 1.0.0。此轮实际草稿测试通过。两份包[核对记录](recheck/pyslang.check)和[补齐后核对记录](recheck-aisyntax/pyslang.check)均保留。
- **M03 · #133 ai_draft_panel** 依赖 #132 设置的 `W52M03Actual` 夹具，前两轮均未运行，最后一轮随前置成功实际执行并通过。未放宽隔离目录上限或修改测试源码。

## 与历史统计的关系

本次为 Linux GUI 开启、class 关闭的构建。[原登记清单](full/svut-test-inventory.txt) 和 [CTest -N](full/registered.log) 共登记 153 项，其中 native 61、studio 73、legacy_compat 12、sv_component 7。另有 46 项因 class 条件未登记。project_ir_formal 与 generic_scenario_formal 只做静态检查，obligation_contract 为四态路径。保留清单中的 MANUAL_ONLY 和 ONSITE_ONLY 边界。无商业工具、人员试点或跨平台签核结论。

相邻的[历史报告](../baseline-report.md)使用 `c76e597`，记录独立 CLI 81 项和 GUI 155 项。历史 GUI 比本次 v2 多 `table_check_contract` 和 `table_check_ui`，两项已在其 ON02 版本中登记。这里未重跑独立 CLI 配置，未替换早期报告，也未把两个版本或多轮的成功数累加。

## 公开证据及离线复核

各轮保留采集时的 subject 和空白 git status、条件清单、发现输出、日志、JUnit 与退出码。首轮另有[产品摘要](full/versions.sha256)。[摘要表](sha256.tsv)逐件列出原始和公开字节的 SHA-256。公开副本只替换机器路径前缀、主机名和 Qt 对象地址，并去除行尾空白。源码、构建、工具、临时和副本目录分别使用占位符。未收录环境缓存、依赖包文件或二进制。摘要供核对内容一致性，无法代替外部签名。

在仓库根目录可用 Python 标准库离线重算。检查器仅读取证据，不执行发现命令。它逐项核对登记、分层、执行状态、时间、依赖及退出码，并与对照表比较。`--self-test` 在内存中构造 10 个反例。退出 0 表示证据吻合，首轮 CTest 的退出码仍为 8。

```bash
python3 -OB tools/v3_qa/check_v2_replay.py --self-test
```

保有原件时可附加 `--original DIR`，其中 DIR 同时包含 `baseline-physical/` 和 `baseline-e07/` 两个采集目录。复核 38 份原始摘要及脱敏变换的[本次记录](verification.log)和[退出码](verification.exit)随附。
