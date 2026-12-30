# GP02-01 · 独立日志的审计、旁证与报告

**通过**　受测提交 `f0642ce0076333cc9507e6a57cdca01d0c1a6b90`。Debian 13 x86_64 · GCC 14.2 · Qt 6.8.2 offscreen / Xcb · Icarus 12。本次云端构建机限 2 核、8 GiB 内存。该结论只覆盖下列可重放的实验室用例。

`gp02_audit_ui` 从空工作台 **文件 › 审计外部日志** 和有工程的 **结果 › 结果工具 › 审计外部日志** 进入同一窗口。选择本地日志，分别测试自动旁证、无旁证和手选旁证。查看判定详情和原文，通过真实保存对话框分别写入新的 JSON 和 JUnit XML。各次 16 组输入，32 个导出都与等参 CLI 逐字节相同。覆盖执行状态、审计、资格、formal_pass、smoke_pass 和原因，原工程和历史未改变。

| 样本 | 状态 |
|---|---|
| legacy、missed、sim_all_group、changed、literal | UNCHECKED |
| quick、detached、manual、project | SMOKE_PASS |
| failure、tail | FAIL |
| timeout | TIMEOUT |
| truncated、mismatch、corrupt、forged | ERROR |

- [离屏轨迹](offscreen/gp02-evidence/actions.jsonl)、[X11 轨迹](xcb/gp02-evidence/actions.jsonl)、[无工程菜单](xcb/gp02-evidence/file-menu.png)、[结果菜单](xcb/gp02-evidence/result-menu.png)、[轻跑原件](xcb/gp02-evidence/quick/input.log)、[GUI 报告](xcb/gp02-evidence/quick/studio.json)、[CLI 报告](xcb/gp02-evidence/quick/cli.json) 和 [JUnit](xcb/gp02-evidence/quick/studio.xml)。
- [800×560 补跑](review/xcb800/check.json)、[1024×768 OS 输入复核](review/native/project-raw.png)、[工程文件核对](review/native/project-preservation.json)、[独立复核](../../GP01/GP01-01/review/gp01-gp02-receipts.md)。

历史和损坏类输入为受控 F3，快跑与差异日志来自 ON04 实际 Icarus 原件。没有可信正式上下文，快跑始终 LIMITED。本项检查本地日志读写路径，没有商用授权现场。

## 复验

按 [设计与操作](../../../GP02/README.md) 和 [整批复跑方法](../../../ON05/README.md) 操作。使用启用 GUI、关闭 class 基准的 Release 构建。先后运行 `run_wave4.py "$B" "$OUT"` 及独立 X11 复跑。本批按注册名称选中的 69 项全部通过，额外四条 X11 操作与小屏接收均退出 0。[选项清单](../../ON05/ON05-01/regression/requested.txt)、[CTest 输出](../../ON05/ON05-01/regression/ctest.log)、[JUnit](../../ON05/ON05-01/regression/results.xml)、[注册与执行对账](../../ON05/ON05-01/regression/counts.json)、[X11 退出码](../../ON05/ON05-01/xcb/exit.json)。未选中和未注册的测试没有计入。[公开前脱敏清单](../../ON05/ON05-01/redactions.json) 逐件保留原始和公开摘要，仅在本批 CTest 日志和 JUnit 中替换容器主机名及运行库安装前缀。

关闭 GUI 后另有 [93 项注册记录](../../ON05/ON05-01/regression/cli/counts.json)。其中 91 项通过。当前主机无法创建私有挂载空间，两个权限测试跳过，严格对账退出 1。相同二进制的 [隔离 Linux 客体补测](../../ON03/ON03-02/isolated-policy/README.md) 单列。宿主上的跳过未计通过。按 [功能覆盖模式](../../ON05/ON05-01/regression/cli/svut-test-inventory.txt)，本轮 E06、S13 仅做静态检查，F06 仅做四态仿真。其 class 仿真子项不计入本轮。此前 [重复运行失败](../../ON05/ON05-01/before/cli/ctest.log) 的 Icarus 冒烟用例已改用每次独立归档目录，[复跑对照](../../ON05/ON05-01/review/repeat-smoke/first.confirm) 核对首轮文件未被覆盖。

在 [本机安装目录](../../ON05/ON05-01/regression/local-install/install.log) 另用 Xvfb 启动已安装的应用并通过启动检查。用随附 CLI 执行 [F1 十种组合](../../ON05/ON05-01/regression/local-install/samples.json)，正常版五项共 73 个字段检查均完成，故障版五项均退出 1，共 39 个字段差异。沿用本机运行库，这不覆盖 EV06 要求的干净目标机。见 [六项独立审阅](../../ON05/ON05-01/review/acceptance/findings.md)、[本轮再次核对](../../ON05/ON05-01/review/acceptance/candidate5-review.json)、[原件和报告审阅](../../GP02/GP02-01/review/independent/findings.md) 和 [早期画面复核](../../ON05/ON05-01/review/visual/findings.md)。早期报告的建议与限制按报告中的提交判读。

在仓库根目录执行 `python3 -OB tools/v3_qa/check_wave4.py --published docs/delivery/v3/evidence` 可重读实测记录。输出目录、单调时钟原值、窗口和输入摘要从下列各用例引用的原件核对。整批归档还可用 `python3 -OB tools/v3_qa/check_wave4_release.py` 复核负例、公开摘要与安装记录。当前目录可用 `sha256sum -c SHA256SUMS` 校验。
