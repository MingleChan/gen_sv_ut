# UX03 开发前真实 Qt 红测（非验收）

- 实测产品提交 `cb24132`（UX02 旧行为/修复候选），不是 UX03；Linux Qt6 offscreen，实际 QWidget 显示面积 1440×920，屏幕 1920×1080，DPR=1，使用 `QApplication::widgetAt`、可见区和屏幕坐标判定真正命中。不是 X11、Windows 或实际设计师试点。
- 使用公开 `examples/increment.sv` 和隔离 QSettings/临时目录；实际 Qt 文件选择器手工路径输入、真实新建/取消按钮；另用独立 CLI 工程作为载入前提（不统计通过 GUI 创建），真实进入运行区并选择目标 `all`、用例 `tc_sanity`，没有启动仿真。CLI SHA256 `2d731bff59851a5fe0e950a0d4e6b34514152fe1c405f80ae769d119f0c754a4`；链接产品 GUI 静态库 SHA256 `c7564f29ded0fb3526856feb926eade398d922190cd6282266dd6cff433f0d56`。观察器 SHA256 `e0b967e9e2199293d5b664f22265ce78755f94551bc9e26282a1a6128de1a367`。
- 退出码 **3**（有意红测：默认出现工程格式、高亮启动多于1），原日志 `run.log` 的 SHA256 `dafbe7904a6cf40c342f4f07f7d850eacb07f865c8f40e67605ab96347fd098c`。

| 观测 | 实际可见且鼠标可命中 | 尚未满足的预算/注意事项 |
|---|---:|---|
| 空工程首页 | 6个文本按钮 | 打开、新建 + Blueprint 生成/预览/首跑/打开四按钮；后三个禁用并显示空输出区域，非三类简洁任务入口。 |
| 已打开的缺配置工程 | 5个文本按钮 | `配置指令`一个主动作、4个 `studioLink` 导航型检查/查看/编辑/选择；不要把只导航且无写入的链接误计为重复主动作。可进一步收敛显示方式。 |
| 从 RTL 新建表单 | 工程格式 `newProjectCanonical` 默认可见；其余8个基本字段全部命中 | 独立 `auxiliaryToggle` 已收起 CSR/外设/AXI；不能声称旧表单所有高级设置展开。默认格式及编译选项需按 UX03/ON01 要求分层，点击取消后准确确认目标目录未创建。 |
| 运行页 | 24个文本按钮，两个蓝色启动 `启动仿真` / `启动回归` 均 enable + hit，且还有 `仅编译` | UI显示“就绪”“磁盘版本已核对”，HUD 同时明确 UVS 工具未找到，不能认为商业后端具备运行资格。批量/单次并列，空表及空日志；应做一个首要执行入口和真实 busy/失败/过期状态 gate。 |

PNG 是整窗 `grab()` 或实际模态新建窗口 `grab()`；各 JSON 记录文字、objectName、可见启用、父部件相对 geometry 和 center 命中，供后续正式 gate 对照。可复用 `budget_probe.cpp` 及 `native/tests/ux02_visible_routes.hpp`；链接当前独立 CMake build 的 `libsvut_desktop.a`、`libsvut_sim.a`、`libsvut_core.a` 和 Qt6 Widgets/Concurrent/Test，旁边提供实际 `svut`；参数依次为 `<svut CLI> <公开 increment.sv> <输出目录>`。Qt offscreen `QT_QPA_PLATFORM=offscreen:screen=1920x1080` 或使用对应实际屏幕配置。后续正式 UX03-01/02 还须完成运行中重入零次、失败/过期、非默认高级值折叠摘要/重开/工程隔离的实际操作与持久化对照，本探针不能替代正式验收。
