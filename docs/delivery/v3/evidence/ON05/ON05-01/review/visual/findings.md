# 第四阶段视觉复核记录

2026-12-30。依据 `/workspace/svut-chief/docs/delivery/v3/UX_COMPARISON.md` 当时的未提交草稿，逐张查看候选 2 的 Xvfb/xcb 实际窗口图及 UX00 的 036e99d 原包截图。这里只复核已保存画面与动作记录，不运行 GUI 或测试，不代表 candidate3 或新一轮全部通过，也不代表物理桌面、设计师试点或商用签核。

| 对照 | 可见事实及报告建议 |
|---|---|
| [旧 F4 首错](../../../../UX00/UX00-02/old/J3-F4/first-fail.png) / [新 F4 波形](candidate2-xcb/on05-f4-evidence/A-wave.png) | 旧图显示选中失败子任务与原日志，事务 38、dout、EXP 38、ACT 39。新图显示事务 38、拍 38、dout、期望 0x0026、实测 0x0027，以及对应事件和有界 VCD 波形；输入序号为 37，不应写成事务 37。界面显示历史原判 FAIL、资格 LIMITED。新图只能证明该帧的所选事件，轨迹 [actions.jsonl](candidate2-xcb/on05-f4-evidence/actions.jsonl) 另记从已选失败摘要到首错 `navigation=1`，不含预先选择失败。两版是各次夹具运行，数值对应不意味着同一运行身份。 |
| [旧复测](../../../../UX00/UX00-02/old/J4-F4/hot.png) / [新 F2 子记录](candidate2-xcb/on05-table-evidence/latest-child.png) | 旧图明确“没有已核验的历史 FAIL”，按钮禁用。新图显示 SMOKE_PASS、应检 4、已检 4、差异和漏检均 0，当前复测、父失败 ID、源码摘要变化和“回看父失败”按钮；资格 LIMITED、非正式且覆盖率未验证。截图本身没有展开父失败详情，不应说同一帧显示父子两个完整判定。草稿已注明两侧样本不同，宜保留。 |
| [旧接收端文件菜单](../../../../UX00/UX00-02/old/J5-receiver/file-menu.png) / [新接收端](compact-xcb2/out/expanded.png) | 旧菜单画面只含打开、新建及禁用的审阅，未见核验入口。新图显示历史原判 FAIL、执行 SUCCESS、审计 FAIL、资格 LIMITED，文件完整性 VERIFIED，复现资格为输入已核对但仍需要兼容工具和执行条件。已展开 JSON 内容仅部分可见，路径输入框也仅可见部分长路径。VERIFIED 不能写成复现成功或正式通过。此帧不单独证明整个导出和接收流程。 |
| [旧审计菜单](../../../../UX00/UX00-02/old/J6-audit/verify-menu.png) / [新独立审计](candidate2-xcb/gp02-evidence/quick.png) | 新图显示只读审计、SMOKE_PASS、执行 SUCCESS、审计 COMPLETE、资格 LIMITED，`formal_pass=false`、`smoke_pass=true`，应检/已检 4/4；导出报告按钮可见，但单张图不能证明导出已成功。旧图只展示验证菜单，未见审计入口，旧版全路径中断结论依 UX00 轨迹而非这张图单独推断。 |
| [F2 首错](candidate2-xcb/on05-table-evidence/first-wave.png) | 标题和选中行均清楚显示事务 2、拍 3、result、期望 4095、实测 −4096；下一条事务 3 则为期望 −4096、实测 4095，不要将两条互换。画面显示 Icarus、LIMITED、非正式，底部正在核对时复测按钮禁用。 |

## 草稿与交付前检查

- 草稿的对照文字总体与这几帧相符。建议将“核对父失败及子记录”写成“子记录显示父失败关联，可回看父失败”，避免暗示父判在该帧已展开。将“可以单独打开并导出报告”归因于独立动作及导出证据，勿只用 quick.png 证明实际导出。
- 截至本次检查，草稿中的四张第四阶段图片、ON05 动作轨迹及 ON05/GP01/GP02 四份 acceptance 共 9 个相对链接不存在。待相关证据实际归档后，复核链接、截图字节和被测提交，再发布；当前不将预期路径当成已有证据。
- 新旧运行环境、工程与记录身份不同，不从并排截图推导耗时提升或整体覆盖率。截图中的 LIMITED、缺工具条件、未验证覆盖和原判应在说明中保留。
