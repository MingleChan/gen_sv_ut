# UX03 热复测原有 E08 功能迁移实测与窄屏红点（未替代整体门禁）

## 固定产品与环境
- 受测产品提交 `1a3d65814c2ff60901519e804f9af23c60407eef`，无本任务生产源变化，GUI lib SHA-256 `1386481ea01d5c3dcd7d042874e6515111b540aa3c28585c25a7a2ee9d6f6578`，CLI SHA-256 `2d731bff59851a5fe0e950a0d4e6b34514152fe1c405f80ae769d119f0c754a4`。
- 实际 Linux Qt6 offscreen 800×800，真实可见 QWidget hit/mouse；Icarus/VVP 12.0 真实公开 DUT/bench，通过受控 UVS adapter 与实际 native make/cache/历史链路复测。不代表商用 UVS/UVD现场或真实桌面签核。

## 旧 E08 驱动迁移（a56f4c3）
- 原 Run 区的热复测按钮已经成为 Result 唯一入口；本测试明确确认 Run 不显示该入口。鼠标点击实际回归历史导航，打开热复测，分别点两次真实热复测运行（一次正例，一次输入并发变更），确认自动进入 Run，实测结束返回 Result。
- 首次原子等stat header 保存检测 228ms（≤1s）；原始 seed 00041、事务数17；warm真实故障修复复测并返回 Result 224ms（≤10s）。退出0。原完整原始事件字节、不同子运行 log 路径、parentRun、审计状态、未签核、compile/sim 次数、并发保存阻断、旧IR/state未静默修改、接口变化阻断和16→15位影响索引所有原断言保留。
- 原始日志 `functional.log` 和3张实际截图；功能探针 SHA-256 `57e5138e4a14bb8118b1304402e2a23bd8c2c6324412beb67f92a2eeb708d82f`。**此轮未证明深层 History 容器的返回可见性。** 实际截图审查发现，第二次返回后窄屏导航抽屉仍显示，故不得用该 exit0 宣称整个操作路径视觉完成。

## 更严格的真实返回路由（b99292d）
在完全相同产品和真实 DUT 上，额外要求 History 正文可见、compact nav 实际关闭、热复测面板/入口可见并已展开；不重复点击，不调用 selectPage，不手动关闭抽屉。保存红点 screenshot。

第二轮在 header 同样228ms检测、第一次热复测实际子运行完成后，鼠标返回 History，等待3秒仍然正文不可见、导航抽屉可见、currentPage=7。**退出1**。具体原始消息 `actual hot result route not settled: history visible false compact navigation visible true page 7`，`191 showHotResult()`。复现显示并非瞬时截图或错误页ID；真实紧凑导航回程未关闭。已移交产品 GUI owner，后续完整功能以及更强可见性断言应保留并共同复验。
