# Ctrl+K 在 X11 的焦点交接

本次只修改测试驱动。受测应用为 `f0642ce0076333cc9507e6a57cdca01d0c1a6b90`，补测提交为 `7d74a92f078f5c604b49c2b9b0d6c720fe49b936`。[差异](driver.diff) 仅涉及 ux04_keyboard_driver.hpp。两轮的 CLI、Studio 以及链接库由[原构件摘要](assets.sha256)区分。额外复跑在独立干净工作树进行。用 CMake 生成 Release 命令，只重新编译并链接三个引用该驱动的测试程序，使用同一批应用静态库和资源。[构建步骤](check.sh) 和 [测试程序摘要](tests.sha256) 供审查。此处的脚本记录云端目录和工具位置。

## 为什么复查

先用正式测试程序在两套 800×560 虚拟 X11 显示复查 129 位原值。按 End 时行尾完整。随后在 Ctrl+K 处，旧脚本在 Qt 把可见标志置位后立即断言焦点归属。[无窗口管理器](before-xcb/800x560/studio.log) 和 [Xfwm4](before-managed/800x560/studio.log) 都中断，退出 134。两项不计通过。

[观察副本](probe-driver/ux04_keyboard_driver.hpp) 在原检查点和首次取得真实输入焦点时分别记录可见区域与当前窗口。800×560 和 1280×760 的 Xfwm4 日志记录第一次观察时仍为 overviewPrimary，窗口未曝光。再过 10–27 ms，焦点自然到达 commandPaletteInput。观察版记录时间差从原检查点起算。见[小屏](probe-managed/800x560/studio.log)、[中屏](probe-managed/1280x760/studio.log)、[输入框画面](probe-managed/800x560/focus-probe-0.png)以及[无窗口管理器](probe-xcb/800x560/studio.log)。

## 正式重验

改为等待窗口实际显示、当前活动窗口为命令面板且焦点位于其输入框，再检查输入框与列表可见。没有在测试中直接设置焦点。2.5 秒的超时从按键前开始。通过后以实际按键输入或 Esc 返回原焦点，并继续检查停止、原档保留和同 seed 复跑。

| Xvfb 显示 | 800×560 | 1280×760 |
|---|---|---|
| 独立 X11 | [两主题](xcb/800x560/studio.log) | [两主题](xcb/1280x760/studio.log) |
| Xfwm4 | [两主题](managed/800x560/studio.log) | [两主题](managed/1280x760/studio.log) |

[三项定向 CTest](ctest/ctest.log) 复查回归策略、批量粘贴与完整键盘矩阵。[对账](ctest/counts.json) 单列未选择的 193 项，补测目录只构建了选中项的可执行文件。三项都在主回归内，不另加到 69 项中。两轮分别验证 17 组虚拟屏幕、36 个主题与屏幕组合、216 帧实际窗口截图。见[主批原图](../../regression/keyboard/)、[补测原图和实测日志](ctest/ux04-keyboard-evidence/)及[补测逐帧摘要](all-frames.sha256)。Xvfb 不代表物理显示器或人工操作试点。
