# ON04-02　换输入、损坏与再次核对

2026-12-30 在 Linux x86_64、Qt 6.8.2、GCC 14.2、Icarus Verilog / vvp 12.0 上测试 [此提交](subject)。两套隔离的 XDG 数据各运行四次真实编译与仿真。第一套使用 Qt offscreen，第二套使用 Xvfb 1920×1080 的 xcb 插件。两套输出及临时路径独立。

从空工作台导入双层文件清单，通过表格填写四组独立输入和期望，预览、运行、打开结果历史、展开原判。分别改变头文件、模型、场景和参数，核对过期原因并返回工程。实际改动的是隔离副本。分别恢复输入，再损坏仿真日志、跨工程切换、运行故障 DUT、重回原工程运行并测试局部掩码。最后重选最早的原件。新运行各有独立 ID，正常工程保留三次，故障工程保留一次。四次输入变化和损坏均不生成新运行。

| 样本 | 实际观察 | xcb 原始窗口 |
|---|---|---|
| 正常版 | 4 应检，4 已检，0 漏检，0 差异 | [摘要](xcb/on04-f2-evidence/normal-summary.png) |
| 输入漂移 | 每次只改一项，顶栏和摘要一致，保留原判 | [头文件](xcb/on04-f2-evidence/header-stale.png) · [模型](xcb/on04-f2-evidence/model-stale.png) · [场景](xcb/on04-f2-evidence/scenario-stale.png) · [参数](xcb/on04-f2-evidence/parameter-stale.png) |
| 改坏原始日志 | 证据不再可信，无功能通过 | [损坏](xcb/on04-f2-evidence/damaged-evidence.png) |
| 回绕故障 | 4 次检查，2 处差异，首次为第 2 笔第 3 拍 result，期望 4095，实测 −4096 | [失败](xcb/on04-f2-evidence/wraparound-summary.png) · [原判](xcb/on04-f2-evidence/wraparound-gui-original.json) |
| 恢复正常输入 | 4/4，0 差异，以新记录发布 | [新结果](xcb/on04-f2-evidence/restored-summary.png) |
| 掩码 0fff | 4 次有效比较，明确列出 result[12] 未验 | [检查范围](xcb/on04-f2-evidence/partial-mask-summary.png) · [重选原件](xcb/on04-f2-evidence/reopen-original-after-new-records.png) |

复跑 offscreen 参见 [设计说明](../../../ON04/README.md) 和 [同批次测试](../ON04-01/results.xml)。第二套使用空临时目录作为 HOME 与三个 XDG 根，令 B 指向 GUI 构建目录，OUT 指向新的取证目录，在源码根执行下列命令。

```sh
export QT_QPA_PLATFORM=xcb SVUT_ON04_F2_EVIDENCE="$OUT/on04-f2-evidence"
xvfb-run -a -s "-screen 0 1920x1080x24 -dpi 96" "$B/on04_f2_ui_contract_test" \
    "$B/svut" "$(command -v iverilog)" "$(command -v vvp)" "$PWD/native/tests/fixtures/on02"
python3 tools/v3_qa/check_on04_f2_evidence.py "$SVUT_ON04_F2_EVIDENCE"
```

[试验前的失败](before/) · [xcb 返回码](xcb/physical.exit) · [xcb 动作](xcb/on04-f2-evidence/actions.jsonl) · [offscreen 动作](on04-f2-evidence/actions.jsonl) · [复核](xcb/verify-xcb.log) · [独立审查](../ON04-01/review.md) · [文件摘要](SHA256SUMS)

本项覆盖历史适用性，正常及故障 DUT 分别导入。单一失败记录关联源码修复及热复测由 ON05 计时和验收。实际执行均限于 LIMITED，未获得商用签核，也没有将 Xvfb 当作实机交互试点。
