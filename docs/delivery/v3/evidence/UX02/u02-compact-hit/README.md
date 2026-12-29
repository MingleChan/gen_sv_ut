# U02 原 800×560 深色 tab 红点复现与修正（单矩阵行）

**被测产品 commit:** `cb24132708bc2d9aea05fea26fab26db20266bfe`（GUI 静态库 SHA256 `c7564f29ded0fb3526856feb926eade398d922190cd6282266dd6cff433f0d56`）。操作为真实 QWidget/QPA virtual screen，实际 QTest 输入；物理模型使用同一个已构建 class-enabled Verilator fixture，非原生 Windows、EL7/X11 或商用 EDA 签核。

1. 完整旧探针在浅色均通过，深色通过键盘 rail、Ports、History 后进入 Coverage，`QApplication::widgetAt` 对旧目标 global `(-100,201)`返回空，程序 abort。`red-before.png` 明确首 tab 在窗口 x16 至96 可见；原红是真实记录，不删除。
2. `diagnostic.patch` 是仅增加定位日志和 50/100/250/500/1000ms 等待的诊断版本，仍以原严格断言 abort (134)。`red-diagnostic.log` 显示 QMainWindow 和真实 QWindow geometry `(4,4,784,516)`，tabbar 原点 global `(20,187)`，窗口本地 `(16,183)`，最新 `tabRect(0)=(0,0,80,29)`；而持有的旧点击点 global `(-100,201)` 等于旧本地中心 `(-120,14)`。等待约1.9s 无法改变保存的旧 `QPoint`。此事实排除真实顶层窗口偏移；初始 tab 矩形采样与 `exposeHit` 事件循环后的重排时间点不一致。
3. 测试提交 `15fd1c54130dd36580b806e1c5c2938a4738485b`（产品完全不变）在事件处理后重取目标 tabRect，仅使用真实当前矩形、`visibleRegion`、`widgetAt==bar`，额外严查 `tabAt(p)==i` 和 screen 包含。没有人为移动窗口或控件、坐标硬编码、直接触发或跳过旧断言。
4. 使用原 `u02_matrix.py --case logical-800x560-scale1`，独立链接的真实产品运行；QPA 800×560 / DPR=1 / 窗口784×516。`fixed-summary.json` 是 runner 原始 PASS/PASS，exit 0。浅/深两套键盘 rail、Ports、funnel/code/gap/merge/points、首条事件定位、原始种子重跑以及每套实际 physical model child 回归日志均通过，实际 children=2。`fixed-dark-funnel.png`、`fixed-dark-rerun.png`、`fixed-light-rerun.png` 是真实截图，完整 `studio.log` 与 `screen-probe.log` 保留。修正观察器 binary SHA256 `ddde570e4495f0620dafb7c2245e9def8f6ef53e6051042922c10c645a293c4c`。

这里只证明原失败**单行**的定位及复跑；全17组 DPI/混屏矩阵必须在主集成候选继续完整执行，不可用此单行替代。
