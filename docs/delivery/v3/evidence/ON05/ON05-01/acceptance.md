# ON05-01 · 首错到同一用例热复测

**通过**　受测提交 `f0642ce0076333cc9507e6a57cdca01d0c1a6b90`。Debian 13 x86_64 · GCC 14.2 · Qt 6.8.2 offscreen / Xcb · Icarus 12。本次云端构建机限 2 核、8 GiB 内存。该结论只覆盖下列可重放的实验室用例。

使用 `on05_table_ui` 和 `on05_f4_ui`。在可见控件导入双层 .f，明确指定四笔输入、2 拍延迟和独立期望 3、4095、−4096、−1。未手改生成的测试台。先保留回绕故障，点一次 **查看首错与波形**。事务 2、拍 3、result 出现期望 4095、实测 −4096，第 3 笔差异也可查看。切换输入、字段、波形，再在独立 Qt 编辑器恢复 DUT 饱和逻辑并按 Ctrl+S。在 Studio 显示保存提示后显式点击 **按当前 RTL 复测**。保留父失败、固定 seed 1、四笔表格、实现摘要及差异。修复后 4/4，SMOKE_PASS 且无正式资格。

- [F2 首错窗口](xcb/on05-table-evidence/first-wave.png)、[独立期望](xcb/on05-table-evidence/parent/inputs.json)、[故障原始日志](xcb/on05-table-evidence/parent/simulation.log)、[保存前后操作](xcb/on05-table-evidence/actions.jsonl)、[修复后日志](xcb/on05-table-evidence/warm/simulation.log)、[父子差异](xcb/on05-table-evidence/latest-child.png)。两条路径各 14 个实跑记录，含原样复现、实际超时、预热与连续 10 次复测。
- [F4 实测](../ON05-02/xcb/on05-f4-evidence/actions.jsonl) 和 [原始 50 拍](../ON05-02/xcb/on05-f4-evidence/A/raw.log)。两工程同名用例、不同 STEP。一次导航到第 38 笔 dout，A 的期望 38、实测 39，B 的期望 40、实测 41。首错页可切换同一事务的 din 和 dout，原样重放与当前复测分开，子运行保留前导零 seed 和父身份。

## 同一份独立期望

本轮另对照在 Studio 生成执行的 [十个 F1 原件](regression/shots/raw/) 和 [独立安装 CLI 的十个原件](regression/local-install/)。每次使用独立目录。逐项核对实际日志与结果。CSR 和外部 SRAM 各次生成的辅助实例、运行及任务 ID 不同，分别按本次日志绑定后再比较。每对样本的判定、审计和事件内容一致。F3 有 [九条摘要和原日志](regression/on03-gui-policy-evidence/) 可对照。另有 [工具异常和过期输入检查记录](regression/previous-contracts.log)。

同一构建下另跑 on04_f2_ui_contract，经导入、配置和保存后核对 [正常版](regression/on04-f2-evidence/normal-table-result.png)、[故障版](regression/on04-f2-evidence/wraparound-table-result.png) 和 [操作记录](regression/on04-f2-evidence/actions.jsonl)。正常版 [日志](regression/on04-f2-evidence/normal/simulation.log) 有 4 次有效比较，无差异或漏检。故障版两处差异。这里的两次导入为独立工程。同一工程内的父子复测由上面的 on05_table_ui 单独完成。离屏及 X11 的父失败和修复记录，与两次独立导入的 inputs.json 均逐字节相同，覆盖输入、黄金值、有效条件、掩码、接口绑定和两拍延迟。

本轮的 [构建摘要](regression/sha256.json) 和 [安装摘要](regression/local-install/installed.sha256) 可分别核对。CLI 字节相同。安装时 CMake 去掉了 Studio 的构建目录 RUNPATH，窗口程序的文件摘要随之改变。[ELF 实测](regression/local-install/studio-elf.json) 和 [对照脚本](regression/local-install/compare-install.py) 核实了 Build ID、代码段、所需库以及除 .dynamic 和 .dynstr 以外的所有字节一致。

另按 [快速指南](../../../../../V3_QUICKSTART.md) 核实无附加头文件的普通样本。直接从指南读取制表符分隔的四行数据，在带空格和中文的独立路径生成正常工程及故障工程。两个工程都用安装版打开并通过窗口启动自检。另用安装版 CLI 执行表格检查。[记录](regression/guide/guide.log) 关联安装摘要和当时的指南摘要。[正常日志](regression/guide/normal-evidence/simulation.log) 记录 4/4，[回绕日志](regression/guide/wrap-evidence/simulation.log) 记录两笔差异。两张表与 GUI 试验的独立期望文件逐字节相同。这是安装和文档检查，未加到 GUI 产品测试数中。[试验脚本](regression/guide/guide-trial.py) 在空目录运行，依次传入已安装的 svut 路径、仓库路径和转发至 svut --gui 的启动脚本，需已有显示服务。

## 热复测实测

每组预热一次后连续十次，单调时钟，单位为秒。F2 以编辑器 Ctrl+S 保存真实修复并预热，计时十次每次改变修复版中的注释并由测试工具直接写入文件。F4 也用真实保存触发，计时不包含用户输入文字。每次从稳定保存到显示新版本提示须在 1 秒内，从点击复测到新结果刷新须在 10 秒内。各次没有扣除排队或刷新。[离屏全部纳秒值](offscreen/verified.json) 和 [X11 全部纳秒值](xcb/verified.json)。

| Qt | 样本 | 感知中位 | 感知最慢 | 刷新中位 | 刷新最慢 |
|---|---|---:|---:|---:|---:|
| offscreen | F2 | 0.1404 | 0.1629 | 0.1733 | 0.2074 |
| offscreen | F4 | 0.2438 | 0.2561 | 0.5848 | 0.6407 |
| xcb | F2 | 0.1314 | 0.1520 | 0.1746 | 0.1959 |
| xcb | F4 | 0.2530 | 0.2745 | 0.6701 | 0.7804 |

## 失败、恢复与独立复核

在 [归档草稿复核](review/acceptance/candidate4-closeout.md) 中，独立组发现两处可能把其他批次或错误日志混入通过报告的漏洞。修复后逐行比对实际运行器输出与四条 GUI 操作轨迹，包括 F4 重放及小屏接收。对十组示例，直接从原日志核对检查义务、计数、故障位及旁证摘要。将真实故障日志及配套旁证换入正常报告、换入另一批 GP02 原件或更改已检数都会被拒绝。见 [反例自测](review/release-checks/test_wave4_release.log)。原始候选材料没有出现这两种错误。

另在 1920×1080 Xvfb 屏幕上单独重跑 run_history_ui 全项，使用 [原测试二进制与输入](regression/history-xcb/inputs.sha256)。[实际轨迹](regression/history-xcb/test.log) 和 [1320×740 画面](regression/history-xcb/shots/history-selected-2-740.png) 可核对第 2001 行、seed 02101 和第三处差异。该回放使用受控旧档和进程夹具，只检查历史操作与重跑保护，不作 DUT 功能通过依据。

为复查长日志，在 X11 追加按键检查时遇到两次过早的命令面板焦点断言。修复只涉及测试驱动。补测包括原有的三项受影响 CTest 以及四轮 X11 真实窗口操作，均使用本次受测的应用。[原始失败、观察和复跑](review/palette/README.md) 记录了时间顺序和未计入主批的重复测试。

[早期 X11 计时](before/2d5c375/xcb/on05_f4_ui.log) 有一次 1.01953015 秒的保存感知超限，未从资料删去。改用精确定时器并保留两次独立内容扫描。另一轮 [键盘矩阵失败](before/2d5c375/keyboard/summary.json) 暴露历史长行末尾不可见，修复外层滚动后 [17 组配置](regression/keyboard/summary.json) 的 36 个主题与屏幕组合重验。另有 [参数扫描退出检查](review/parameter-sweep/README.md)。

候选 33266c8 的 [69 项回归](before/33266c8/offscreen/ctest.log) 和 [四条 X11 路径](before/33266c8/xcb/exit.json) 当时均退出 0。[独立截图复核](review/tail/README.md) 仍发现 800×560 浅色四档缩放只露出 1–2 个物理像素，另五张首行只显示约 14/17 个逻辑像素。旧断言仅检查相交。加入末三字符、光标完整可见和命中检查后，800×560 与 1280×760 [重现失败](before/33266c8/tail-red2/test.log)。最早一次试验因开发版命令环境不完整中断，不计入测试。[开发修复](before/33266c8/tail-green1/test.log) 观察布局 240 ms，正式测试延长至 500 ms，并在截图后再次断言。仅在日志有焦点时跟随布局变化，手动滚动暂停跟随，方向键重新定位。[旧画面](before/33266c8/screens/logical-800x560-scale1/logical-800x560-scale1-light-129bit-tail-visible.png) · [新画面](regression/keyboard/logical-800x560-scale1/logical-800x560-scale1-light-129bit-tail-visible.png) · [两次实际几何记录](regression/keyboard/logical-800x560-scale1/studio.log)。

[ef53982 的离屏回归](before/ef53982/offscreen/ctest.log) 为 68/69。run_history_ui 已选中第 2001 条任务，seed 02101，但读取证据和恢复分隔条时，页面重排把该行挤出可见区域。开发组以 473e512 为基点增加 [观察断言](review/history/red-test.diff)，[修复前](review/history/red/1-0-780/test.log) 连续三次复现，加入定位修复后[同样的三次](review/history/green/1-0-780/test.log)和[扩展单击及手动滚动的三次](review/history/extended/1-0-780/test.log)均通过。这里的 subject 为当时工作树基点，包含未提交的开发改动。独立组完成了 [后台加载延迟与滚轮复核](review/row-anchor/README.md)。产品和测试修复提交为 9717a3c。正式候选结果见 [JUnit](regression/results.xml)，另附 [初次定位](regression/shots/history-selected-1-780.png)、[调小窗口](regression/shots/history-selected-2-740.png) 和 [恢复尺寸](regression/shots/history-selected-3-780.png)。

[独立复核](review/f577-review.md) 对实际旧档、长链边界和坏父记录完成复读。再对照 [机器结果](review/f577-public.json) 和 [复核脚本](review/f577-review-scripts.zip)。父记录损坏撤回判定和链接，仍允许核对自身完好的 JSON。两者都坏时清空原文，逐件恢复后重新显示。复测链的新启动限 16 层，兼容读取限 64 层。QPA 和 Xvfb 均为实验室虚拟显示，不外推物理拖屏、商业后端或设计师时间。

## 复验

按 [设计与操作](../../../ON05/README.md) 和 [整批复跑方法](../../../ON05/README.md) 操作。使用启用 GUI、关闭 class 基准的 Release 构建。先后运行 `run_wave4.py "$B" "$OUT"` 及独立 X11 复跑。本批按注册名称选中的 69 项全部通过，额外四条 X11 操作与小屏接收均退出 0。[选项清单](../../ON05/ON05-01/regression/requested.txt)、[CTest 输出](../../ON05/ON05-01/regression/ctest.log)、[JUnit](../../ON05/ON05-01/regression/results.xml)、[注册与执行对账](../../ON05/ON05-01/regression/counts.json)、[X11 退出码](../../ON05/ON05-01/xcb/exit.json)。未选中和未注册的测试没有计入。[公开前脱敏清单](../../ON05/ON05-01/redactions.json) 逐件保留原始和公开摘要，仅在本批 CTest 日志和 JUnit 中替换容器主机名及运行库安装前缀。

关闭 GUI 后另有 [93 项注册记录](../../ON05/ON05-01/regression/cli/counts.json)。其中 91 项通过。当前主机无法创建私有挂载空间，两个权限测试跳过，严格对账退出 1。相同二进制的 [隔离 Linux 客体补测](../../ON03/ON03-02/isolated-policy/README.md) 单列。宿主上的跳过未计通过。按 [功能覆盖模式](../../ON05/ON05-01/regression/cli/svut-test-inventory.txt)，本轮 E06、S13 仅做静态检查，F06 仅做四态仿真。其 class 仿真子项不计入本轮。此前 [重复运行失败](../../ON05/ON05-01/before/cli/ctest.log) 的 Icarus 冒烟用例已改用每次独立归档目录，[复跑对照](../../ON05/ON05-01/review/repeat-smoke/first.confirm) 核对首轮文件未被覆盖。

在 [本机安装目录](../../ON05/ON05-01/regression/local-install/install.log) 另用 Xvfb 启动已安装的应用并通过启动检查。用随附 CLI 执行 [F1 十种组合](../../ON05/ON05-01/regression/local-install/samples.json)，正常版五项共 73 个字段检查均完成，故障版五项均退出 1，共 39 个字段差异。沿用本机运行库，这不覆盖 EV06 要求的干净目标机。见 [六项独立审阅](../../ON05/ON05-01/review/acceptance/findings.md)、[本轮再次核对](../../ON05/ON05-01/review/acceptance/candidate5-review.json)、[原件和报告审阅](../../GP02/GP02-01/review/independent/findings.md) 和 [早期画面复核](../../ON05/ON05-01/review/visual/findings.md)。早期报告的建议与限制按报告中的提交判读。

在仓库根目录执行 `python3 -OB tools/v3_qa/check_wave4.py --published docs/delivery/v3/evidence` 可重读实测记录。输出目录、单调时钟原值、窗口和输入摘要从下列各用例引用的原件核对。整批归档还可用 `python3 -OB tools/v3_qa/check_wave4_release.py` 复核负例、公开摘要与安装记录。当前目录可用 `sha256sum -c SHA256SUMS` 校验。
