# ON05-02 · 失败重放的边界与恢复

**通过**　受测提交 `f0642ce0076333cc9507e6a57cdca01d0c1a6b90`。Debian 13 x86_64 · GCC 14.2 · Qt 6.8.2 offscreen / Xcb · Icarus 12。本次云端构建机限 2 核、8 GiB 内存。该结论只覆盖下列可重放的实验室用例。

`on05_f4_ui` 和 `on05_table_ui` 实际选中失败记录并进入首错，展开时间窗。可核对的内置 VCD 窗口为 6 至 70 拍。没有波形时保留采样证据，大于 16 MiB 时提示外部查看。重开 B 工程重新选择原记录，在没有 VCD、大 VCD 两种情况下分别实跑原样复现与当前实现修复。没有借用最近一次失败。

- [小波形](xcb/on05-f4-evidence/A-wave.png)、[缺波形](xcb/on05-f4-evidence/B-none-wave.png)、[大波形提示](xcb/on05-f4-evidence/B-large-wave.png)、[大 VCD 原始字节的 gzip 存档](xcb/on05-f4-evidence/B-large/wave.vcd.gz)、[四次重开后的重放](xcb/on05-f4-evidence/replays/actions.jsonl)。
- [宏差异](xcb/on05-f4-evidence/blocked-macro.png)、[实际 16→17 位报告](xcb/on05-f4-evidence/interface/impact.json)、[混用两代状态的拦截](xcb/on05-f4-evidence/interface/mixed-impact.json)。即使当前临时状态与新版 RTL 一致，也必须匹配原冻结声明。宏和接口两项沿用已选的 A 工程首错。宏变化拦截原样执行，接口变化阻止原样复现，两者均禁用热复测。接口变更实际进入 I04 变更审阅。
- [实测超时](xcb/on05-f4-evidence/watchdog/history.json) 与 [取消](xcb/on05-f4-evidence/cancel/history.json) 分别保留子状态。原失败日志、波形和历史的摘要未变。F2 另有真实停滞 DUT 的超时及六种关系错误，见 [表格轨迹](../ON05-01/xcb/on05-table-evidence/actions.jsonl)。

两种 Qt 路径各 21 个 F4 运行身份、3803 个 E03 事件和 16 份实际 VCD，其中 3200 个事件可与 1200 个 VCD 采样拍核对，600 个事件来自无波形的 B 工程，另 3 个事件来自取消前。每个完整运行含 50 笔有效比较和 25 拍后文。使用 Icarus 与 Make 适配器，仅 LIMITED。早期 [运行事件遗漏](before/missing-start/ctest.log) 和 [独立读取器红绿对比](review/ledger/README.md) 保留。其他独立结果见 [F4 复核](review/gp02-on05-recheck.md)、[混代及原件复核](../ON05-01/review/f577-review.md)。未执行商业波形工具或真实故障现场签核。

## 复验

按 [设计与操作](../../../ON05/README.md) 和 [整批复跑方法](../../../ON05/README.md) 操作。使用启用 GUI、关闭 class 基准的 Release 构建。先后运行 `run_wave4.py "$B" "$OUT"` 及独立 X11 复跑。本批按注册名称选中的 69 项全部通过，额外四条 X11 操作与小屏接收均退出 0。[选项清单](../../ON05/ON05-01/regression/requested.txt)、[CTest 输出](../../ON05/ON05-01/regression/ctest.log)、[JUnit](../../ON05/ON05-01/regression/results.xml)、[注册与执行对账](../../ON05/ON05-01/regression/counts.json)、[X11 退出码](../../ON05/ON05-01/xcb/exit.json)。未选中和未注册的测试没有计入。[公开前脱敏清单](../../ON05/ON05-01/redactions.json) 逐件保留原始和公开摘要，仅在本批 CTest 日志和 JUnit 中替换容器主机名及运行库安装前缀。

关闭 GUI 后另有 [93 项注册记录](../../ON05/ON05-01/regression/cli/counts.json)。其中 91 项通过。当前主机无法创建私有挂载空间，两个权限测试跳过，严格对账退出 1。相同二进制的 [隔离 Linux 客体补测](../../ON03/ON03-02/isolated-policy/README.md) 单列。宿主上的跳过未计通过。按 [功能覆盖模式](../../ON05/ON05-01/regression/cli/svut-test-inventory.txt)，本轮 E06、S13 仅做静态检查，F06 仅做四态仿真。其 class 仿真子项不计入本轮。此前 [重复运行失败](../../ON05/ON05-01/before/cli/ctest.log) 的 Icarus 冒烟用例已改用每次独立归档目录，[复跑对照](../../ON05/ON05-01/review/repeat-smoke/first.confirm) 核对首轮文件未被覆盖。

在 [本机安装目录](../../ON05/ON05-01/regression/local-install/install.log) 另用 Xvfb 启动已安装的应用并通过启动检查。用随附 CLI 执行 [F1 十种组合](../../ON05/ON05-01/regression/local-install/samples.json)，正常版五项共 73 个字段检查均完成，故障版五项均退出 1，共 39 个字段差异。沿用本机运行库，这不覆盖 EV06 要求的干净目标机。见 [六项独立审阅](../../ON05/ON05-01/review/acceptance/findings.md)、[本轮再次核对](../../ON05/ON05-01/review/acceptance/candidate5-review.json)、[原件和报告审阅](../../GP02/GP02-01/review/independent/findings.md) 和 [早期画面复核](../../ON05/ON05-01/review/visual/findings.md)。早期报告的建议与限制按报告中的提交判读。

在仓库根目录执行 `python3 -OB tools/v3_qa/check_wave4.py --published docs/delivery/v3/evidence` 可重读实测记录。输出目录、单调时钟原值、窗口和输入摘要从下列各用例引用的原件核对。整批归档还可用 `python3 -OB tools/v3_qa/check_wave4_release.py` 复核负例、公开摘要与安装记录。当前目录可用 `sha256sum -c SHA256SUMS` 校验。
