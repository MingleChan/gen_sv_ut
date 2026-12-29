# UX03 旧 desktop 路径实际迁移证据（不代替正式全量门禁）

## 版本与范围

- `df3b84ca6530eba8b5da40066239454d6f0b9f1f` 原 800×800 QPA layout 严格红，静态产品库 SHA256 `ef4ef86d96f5de9865d09496aedd507f3c54589fc2ef482d7444db6b4045d059`。仅增加诊断和延时**保留原即时断言**，实际 mouse nav 后 page=4/stage=3，但 drawer/正文状态不符，启动模式按钮 global=(1270,279) 屏幕外、widgetAt null；5ms后正文显示、drawer关闭、global=(470,279) 且实际 Widget 命中，随后 20/100/250ms 稳定。exit1；`deferred-layout-red.log` 与两张实际截屏。证明需由产品同步 release 修正，非弱化旧即时断言。
- 其余探针对应产品 `a974e77380e2ad5a4d07e50d5a8a70fda9010239`，独立读取固定 GUI 静态库 SHA256 `cd9fb7611fe6e76f0d9abf08a7dec4a9d43d9efe1cd32056665e78618450d5ce`；真实 Qt offscreen 800px 屏幕、公开 increment DUT、真实 CLI/工程，非商用现场签核。

## 原测试及问题

旧 desktop319 测试在 Ports 直接调用隐藏 `batch` QPushButton 的 click（visible=false enabled=true）。仪器观察第一轮弹窗确已发生，接受后仍停留 Ports/16；等待250ms仍不应用，exit1，`hidden-batch-red.log`。第二轮同件该阶段通过（返回 Stimulus/'h2a），但随后另一个原有 stale 回归失败，exit1，`hidden-batch-stage-other-outcome.log`。不可把隐藏实现调用等同当前真实用户入口，也不能据单轮断言推断产品所有用户路径不工作。

## 修订后实际路径

测试提交 `9fdda1a15243402b444dccdd077601c2d6745730`：

1. 旧测试之前为中屏布局把窗口扩大到 1180，在默认800宽实际 QPA 屏幕上，新真实输入按钮 x851 无法 hit（`actual-viewport-red.log`）。新增实际用户事务改用窗口在实际屏幕内的紧凑 viewport，保留已有中屏布局测试。
2. 通过真实 Ports 导航、实际搜索、真实 viewport 点 din、可见 portStimulus；实际表单输入0x29后点击应用、模型'h29、一次 Ctrl+Z恢复原数据与栈。第二次探针确定点表格前须从实际表单所在的外层滚动位置重新揭示真实行（`actual-scroll-red.log`）。不是直接改模型或强行选择。
3. 通过可见用例区 owner-zone 菜单的 inputDriveAction 实际打开批量设置弹窗，在可见输入字段输入0x2a、实际提交按钮。真实 preview `din == 'h2a;`，单事务模型值'h2a，Undo index增加一次。原负例（bad;、审阅阻断定位、取消输入、一次撤销，后续写回及篡改负例）不降。
4. 第三轮新路径真实通过，但把后续独立旧审阅布局也保留在 compact viewport，后来旧恢复审阅断言失败，保留 `actual-new-route-green-later-legacy-fixture-red.log`。最终在这一实际输入/负例/撤销事务后恢复原有审阅测试自己的窗口配置，不变更其断言。
5. 最终同版本实际完整 desktop 测试 **exit0**（`actual-complete-green.log`），新增实际单路径、真实 owner-zone batch 和所有原后续回归通过。根还需在最新统一集成提交执行同项门禁。

所有日志是实际运行；PNG 是原始未修改抓取。临时测试工程仅使用公开例子。
