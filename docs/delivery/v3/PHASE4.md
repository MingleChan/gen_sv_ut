# SVUT Studio v3 第四阶段验收

**本阶段 3 个实施包、6 条验收用例通过实验室验收。** 截至第四阶段，累计完成 12/21 个实施包和 25/43 条新增验收用例。受测产品代码为 `f0642ce0076333cc9507e6a57cdca01d0c1a6b90`。后续提交包括测试驱动、登记、归档核验工具和公开材料。[逐项进度](progress.psv) 保留每条记录对应的版本与未验证范围。

[安装和快速上手](../../V3_QUICKSTART.md) · [旧版与新版截图、入口和步骤](UX_COMPARISON.md) · [复测方法](ON05/README.md) · [接收证据包](GP01/README.md) · [审计日志](GP02/README.md)

## 设计师操作结果

[正常的 13 位饱和加法器](evidence/ON05/ON05-01/regression/on04-f2-evidence/normal-table-result.png) 完成 4 次有效检查。回绕故障的[首错窗口](evidence/ON05/ON05-01/xcb/on05-table-evidence/first-wave.png) 一次导航定位到事务 2、拍 3、result。期望 4095，实测 −4096。第 3 笔为反向溢出。修复 RTL 后，[子记录](evidence/ON05/ON05-01/xcb/on05-table-evidence/latest-child.png) 显示四笔全检，并可回看父失败。正常、故障及修复使用同一份独立输入和期望表，无需改生成的测试台。

在两套 Qt 平台上，F2 和 F4 每组预热一次、正式计时 10 次。40 次中感知保存最慢 0.2745 秒，点击复测至结果刷新最慢 0.7804 秒。全部计时及初次超限的历史原件见 ON05-01。Icarus 实测均受 LIMITED 限制。F4 通过测试适配器运行，审计完整且无差异的子运行仍标记 UNCHECKED。

| 验收记录 | 结论 | 关键实测 |
|---|---|---|
| [ON05-01](evidence/ON05/ON05-01/acceptance.md) | 通过 | 两套 Qt 各实跑 F2 14 次和 F4 21 次。一步到首错，修复 F2 后 4/4，父失败可读。四组各 10 次均满足感知 ≤1 秒、刷新 ≤10 秒。 |
| [ON05-02](evidence/ON05/ON05-02/acceptance.md) | 通过 | 每套 Qt 各 3803 事件、16 份 VCD。缺失和超限可读事务，宏和接口错配拦截，取消及超时原件仍在。 |
| [GP01-01](evidence/GP01/GP01-01/acceptance.md) | 通过 | 真实 F4 三档 ZIP，空工程及结果入口一致。每套 Qt 17 次与 CLI 对照，800×560 亦可复制长路径和原件并关闭。 |
| [GP01-02](evidence/GP01/GP01-02/acceptance.md) | 通过 | 单字节改动、缺附件、缺清单、额外命令和九种元数据错误均不放行。取消保留回执，未修改源目录。 |
| [GP02-01](evidence/GP02/GP02-01/acceptance.md) | 通过 | 两套 Qt 每套 16 组、32 份 JSON 和 JUnit 均与 CLI 同字节。快跑非正式，项目和历史未变。 |
| [GP02-02](evidence/GP02/GP02-02/acceptance.md) | 通过 | 首标记删除报告 MARKER_TRUNCATED，错配和损坏为 ERROR。取消不覆盖，命令样日志仅显示。 |

## 回归和独立复核

| 范围 | 计数和限制 |
|---|---|
| [启用 GUI 的定向 CTest](evidence/ON05/ON05-01/regression/counts.json) | 196 项已注册，选中 69 项全部通过。另有 127 项未选、46 项未注册。见 [JUnit](evidence/ON05/ON05-01/regression/results.xml) |
| [X11 操作](evidence/ON05/ON05-01/xcb/exit.json) | 四条核心路径单独复跑。另验 800×560 收包和日志审计，以及第 2001 行定位与手动滚动 |
| [键盘与缩放](evidence/ON05/ON05-01/regression/keyboard/) | 17 种虚拟显示配置、36 个屏幕与主题组合、216 张实际窗口截图。实机混合显示器未验 |
| [Ctrl+K 补测](evidence/ON05/ON05-01/review/palette/README.md) | 两次额外 X11 测试在命令面板显示前过早断言。7d74a92 仅修正测试驱动。同一应用重跑 3 项受影响 CTest，另在有、无窗口管理器两种环境完成 8 个 X11 屏幕与主题组合，未重复计入主批 |
| [关闭 GUI 的 CTest](evidence/ON05/ON05-01/regression/cli/counts.json) | 93 项注册，91 项通过。私有挂载空间不可用，2 项跳过。另有 149 项未注册。相同二进制在 [隔离 Linux 客体](evidence/ON03/ON03-02/isolated-policy/README.md) 单独完成这两项 |
| [本机安装检查](evidence/ON05/ON05-01/regression/local-install/) | 启动自检成功。五个 F1 示例各测正常、故障，正常合计 73/73 个字段检查，故障合计 39 处差异。10 对 GUI 和 CLI 结果已按各自运行身份核对 |
| [独立审阅](evidence/ON05/ON05-01/review/acceptance/) 和 [归档自测](evidence/ON05/ON05-01/review/release-checks/) | 54 项核验工具自测全部通过，包括日志错配、跨批次替换、滚动位置丢失和跳过误计。未计入产品回归数量 |

[上一版](evidence/ON05/ON05-01/before/33266c8/screens/logical-800x560-scale1/logical-800x560-scale1-light-129bit-tail-visible.png) 自动化通过后，[逐帧检查](evidence/ON05/ON05-01/review/tail/README.md) 发现 4 张行尾不可读、5 张下缘裁切。修复延迟布局引起的位置偏移后，测试在按 End 和布局稳定后各核对一次末三字符与光标，并复查 36 张截图的高亮区域。[同尺寸修复后画面](evidence/ON05/ON05-01/regression/keyboard/logical-800x560-scale1/logical-800x560-scale1-light-129bit-tail-visible.png)。

受测平台为 Debian 13 x86_64、Qt 6.8.2、Icarus 12、GCC 14.2，采用 Release 构建，关闭 class 基准。命令行测试中的静态检查和四态路径均按实测范围解释。负例、修复前后对照和受控工具夹具分别标明用途。部分 CTest 文件做了[路径及机器名替换](evidence/ON05/ON05-01/redactions.json)。

[原始 v2 基线复核](evidence/UX00/UX00-03/physical-replay/README.md) 单独保留了 036e99d 的首次超时、失败、未执行以及后续各次复测。它与第四阶段的定向回归使用不同版本和登记清单，两者不能合并计数。

安装 Pillow 后，在仓库根目录运行以下命令可重读六项原件、核对不同平台的操作轨迹、复查每个目录的文件摘要及登记状态。

~~~sh
python3 -OB tools/v3_qa/check_wave4_release.py
python3 -OB tools/v3_qa/test_wave4_release.py -v
python3 -B docs/delivery/v3/check_plan.py --ready
~~~

**阶段边界**　GP03、VA01、VA02 和 EV01–EV06 留待后续阶段，合计 9 包、18 条用例。92 项为既有能力追踪基数。目前不作全量回归、GUI 覆盖率 100%、真实设计师试点、商用签核或干净目标机安装结论。
