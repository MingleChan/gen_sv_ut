# GP01-02 · 拒绝损坏和不完整材料，取消保留原判

**通过**　受测提交 `f0642ce0076333cc9507e6a57cdca01d0c1a6b90`。Debian 13 x86_64 · GCC 14.2 · Qt 6.8.2 offscreen / Xcb · Icarus 12。本次云端构建机限 2 核、8 GiB 内存。该结论只覆盖下列可重放的实验室用例。

`gp01_verify_ui` 先接收正确完整包，再在良好回执上选择另一目录并按 Esc。原目录、判定和只读 JSON 全部保持，源工程和历史清单前后相同。分别对受控副本做下列改动并在同一窗口核验。

| 输入 | 预期和实测 |
|---|---|
| 日志改一字节、缺必要清单、额外文件 | INVALID，复现 BLOCKED |
| 缺清单所列模型附件 | INCOMPLETE，复现 BLOCKED |
| 九种复现元数据缺项、格式错误或互相矛盾 | 即使目录清单摘要可对上，仍为 INVALID 且 BLOCKED |

每份材料都对应等参 CLI、只读视图和目录清单。测试包中的额外文件未执行。本地测试的观察点包括源目录元数据、受控工具调用标记和撤销前后状态。没有使用实际外部传输服务。

- [离屏负例](offscreen-negatives.jsonl)、[X11 负例](xcb-negatives.jsonl)、[取消后原判](../GP01-01/xcb/gp01-evidence/cancel-kept-previous-result.png)、[损坏文件回执](../GP01-01/xcb/gp01-evidence/changed-byte-gui.json)、[缺项回执](../GP01-01/xcb/gp01-evidence/missing-attachment-gui.json)、[缺清单回执](../GP01-01/xcb/gp01-evidence/missing-manifest-gui.json)。
- 修复前的 [元数据负例](review/red.log) 与 [修复后 CLI](review/green-cli.log)。独立复核从 ZIP 和实际变更清单还原样本，见 [复核报告](../GP01-01/review/gp01-gp02-receipts.md) 和 [逐例记录](../GP01-01/review/08c-gp01-all.json)。

## 复验

按 [设计与操作](../../../GP01/README.md) 和 [整批复跑方法](../../../ON05/README.md) 操作。使用启用 GUI、关闭 class 基准的 Release 构建。先后运行 `run_wave4.py "$B" "$OUT"` 及独立 X11 复跑。本批按注册名称选中的 69 项全部通过，额外四条 X11 操作与小屏接收均退出 0。[选项清单](../../ON05/ON05-01/regression/requested.txt)、[CTest 输出](../../ON05/ON05-01/regression/ctest.log)、[JUnit](../../ON05/ON05-01/regression/results.xml)、[注册与执行对账](../../ON05/ON05-01/regression/counts.json)、[X11 退出码](../../ON05/ON05-01/xcb/exit.json)。未选中和未注册的测试没有计入。[公开前脱敏清单](../../ON05/ON05-01/redactions.json) 逐件保留原始和公开摘要，仅在本批 CTest 日志和 JUnit 中替换容器主机名及运行库安装前缀。

关闭 GUI 后另有 [93 项注册记录](../../ON05/ON05-01/regression/cli/counts.json)。其中 91 项通过。当前主机无法创建私有挂载空间，两个权限测试跳过，严格对账退出 1。相同二进制的 [隔离 Linux 客体补测](../../ON03/ON03-02/isolated-policy/README.md) 单列。宿主上的跳过未计通过。按 [功能覆盖模式](../../ON05/ON05-01/regression/cli/svut-test-inventory.txt)，本轮 E06、S13 仅做静态检查，F06 仅做四态仿真。其 class 仿真子项不计入本轮。此前 [重复运行失败](../../ON05/ON05-01/before/cli/ctest.log) 的 Icarus 冒烟用例已改用每次独立归档目录，[复跑对照](../../ON05/ON05-01/review/repeat-smoke/first.confirm) 核对首轮文件未被覆盖。

在 [本机安装目录](../../ON05/ON05-01/regression/local-install/install.log) 另用 Xvfb 启动已安装的应用并通过启动检查。用随附 CLI 执行 [F1 十种组合](../../ON05/ON05-01/regression/local-install/samples.json)，正常版五项共 73 个字段检查均完成，故障版五项均退出 1，共 39 个字段差异。沿用本机运行库，这不覆盖 EV06 要求的干净目标机。见 [六项独立审阅](../../ON05/ON05-01/review/acceptance/findings.md)、[本轮再次核对](../../ON05/ON05-01/review/acceptance/candidate5-review.json)、[原件和报告审阅](../../GP02/GP02-01/review/independent/findings.md) 和 [早期画面复核](../../ON05/ON05-01/review/visual/findings.md)。早期报告的建议与限制按报告中的提交判读。

在仓库根目录执行 `python3 -OB tools/v3_qa/check_wave4.py --published docs/delivery/v3/evidence` 可重读实测记录。输出目录、单调时钟原值、窗口和输入摘要从下列各用例引用的原件核对。整批归档还可用 `python3 -OB tools/v3_qa/check_wave4_release.py` 复核负例、公开摘要与安装记录。当前目录可用 `sha256sum -c SHA256SUMS` 校验。
