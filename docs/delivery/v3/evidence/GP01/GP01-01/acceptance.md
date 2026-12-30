# GP01-01 · 从原始失败导出和接收三档证据包

**通过**　受测提交 `f0642ce0076333cc9507e6a57cdca01d0c1a6b90`。Debian 13 x86_64 · GCC 14.2 · Qt 6.8.2 offscreen / Xcb · Icarus 12。本次云端构建机限 2 核、8 GiB 内存。该结论只覆盖下列可重放的实验室用例。

`gp01_verify_ui` 用 F4 的实际 50 拍失败在结果中选中运行，再通过移交窗口预览。诊断、复现、完整三档分别生成 ZIP。完整包使用测试 RTL，逐项选择、重新预览、显式同意本地导出。授权对应的环境改变后原同意无效。

接收方在干净目录解压，空工作台打开 **文件 › 核验证据包**。依次在真实目录选择器选中三档，再在有工程时通过 **结果 › 结果工具 › 核验证据包** 重新核验完整包。核对历史原判 FAIL、完整性 VERIFIED、复现资格和依赖。诊断包仅供定位，复现包需外部条件，两者复现标志均为 BLOCKED。完整包的 INPUTS_VERIFIED_TOOL_REQUIRED 只说明输入已核对。接收方没有执行包内命令、仿真、传输或自动回写。

- [原失败](xcb/gp01-evidence/producer/simulation.log)、[诊断包](xcb/gp01-evidence/diagnostic.zip)、[复现包](xcb/gp01-evidence/reproduction.zip)、[完整包](xcb/gp01-evidence/full.zip)、[核验窗口](xcb/gp01-evidence/full-verification.png)、[原始核验 JSON](xcb/gp01-evidence/full-gui.json)、[CLI 对照](xcb/gp01-evidence/full-cli.json)。
- [离屏轨迹](offscreen/gp01-evidence/actions.jsonl)、[X11 轨迹](xcb/gp01-evidence/actions.jsonl) 每次有 17 个 GUI/CLI 逐例对照，包含同一包在另一入口的复查。每次核对全部解压清单、字节、权限和修改时间。以下秒数来自实验室操作，发送端从进入历史前开始计时，到每档生成包时记录累计时长，包含此前各档的解压和留证，也包含完整档旧授权失效后的再次审批。接收端从点击选择目录计至显示可判读字段。人工阅读和口述时间需现场另验。

| Qt | 档位 | 发送累计 | 解压 | 接收 |
|---|---|---:|---:|---:|
| offscreen | diagnostic | 1.0313 | 0.0613 | 0.1455 |
| offscreen | reproduction | 1.7873 | 0.0447 | 0.1236 |
| offscreen | full | 3.8609 | 0.0434 | 0.1647 |
| xcb | diagnostic | 1.0322 | 0.0871 | 0.2051 |
| xcb | reproduction | 1.9201 | 0.0643 | 0.1559 |
| xcb | full | 4.1078 | 0.0527 | 0.1965 |

额外复查了 [800×560 小屏关闭按钮超界](before/compact/out/compact/actions.jsonl)。修复后 [小屏 X11 实际窗口](xcb/gp01-evidence/compact-xcb/expanded.png) 在空态、完成核验、展开 JSON 时均核实关闭按钮命中，展开后实际点击关闭。通过键盘选择并复制长路径和完整原文。见 [轨迹](xcb/gp01-evidence/compact-xcb/actions.jsonl)、[独立归档复核](review/gp01-gp02-receipts.md)、[三次小屏逐项复核](review/compact/review.md)。没有用真实商业 RTL、客户授权或付费工具进行外发与复现。

## 复验

按 [设计与操作](../../../GP01/README.md) 和 [整批复跑方法](../../../ON05/README.md) 操作。使用启用 GUI、关闭 class 基准的 Release 构建。先后运行 `run_wave4.py "$B" "$OUT"` 及独立 X11 复跑。本批按注册名称选中的 69 项全部通过，额外四条 X11 操作与小屏接收均退出 0。[选项清单](../../ON05/ON05-01/regression/requested.txt)、[CTest 输出](../../ON05/ON05-01/regression/ctest.log)、[JUnit](../../ON05/ON05-01/regression/results.xml)、[注册与执行对账](../../ON05/ON05-01/regression/counts.json)、[X11 退出码](../../ON05/ON05-01/xcb/exit.json)。未选中和未注册的测试没有计入。[公开前脱敏清单](../../ON05/ON05-01/redactions.json) 逐件保留原始和公开摘要，仅在本批 CTest 日志和 JUnit 中替换容器主机名及运行库安装前缀。

关闭 GUI 后另有 [93 项注册记录](../../ON05/ON05-01/regression/cli/counts.json)。其中 91 项通过。当前主机无法创建私有挂载空间，两个权限测试跳过，严格对账退出 1。相同二进制的 [隔离 Linux 客体补测](../../ON03/ON03-02/isolated-policy/README.md) 单列。宿主上的跳过未计通过。按 [功能覆盖模式](../../ON05/ON05-01/regression/cli/svut-test-inventory.txt)，本轮 E06、S13 仅做静态检查，F06 仅做四态仿真。其 class 仿真子项不计入本轮。此前 [重复运行失败](../../ON05/ON05-01/before/cli/ctest.log) 的 Icarus 冒烟用例已改用每次独立归档目录，[复跑对照](../../ON05/ON05-01/review/repeat-smoke/first.confirm) 核对首轮文件未被覆盖。

在 [本机安装目录](../../ON05/ON05-01/regression/local-install/install.log) 另用 Xvfb 启动已安装的应用并通过启动检查。用随附 CLI 执行 [F1 十种组合](../../ON05/ON05-01/regression/local-install/samples.json)，正常版五项共 73 个字段检查均完成，故障版五项均退出 1，共 39 个字段差异。沿用本机运行库，这不覆盖 EV06 要求的干净目标机。见 [六项独立审阅](../../ON05/ON05-01/review/acceptance/findings.md)、[本轮再次核对](../../ON05/ON05-01/review/acceptance/candidate5-review.json)、[原件和报告审阅](../../GP02/GP02-01/review/independent/findings.md) 和 [早期画面复核](../../ON05/ON05-01/review/visual/findings.md)。早期报告的建议与限制按报告中的提交判读。

在仓库根目录执行 `python3 -OB tools/v3_qa/check_wave4.py --published docs/delivery/v3/evidence` 可重读实测记录。输出目录、单调时钟原值、窗口和输入摘要从下列各用例引用的原件核对。整批归档还可用 `python3 -OB tools/v3_qa/check_wave4_release.py` 复核负例、公开摘要与安装记录。当前目录可用 `sha256sum -c SHA256SUMS` 校验。
