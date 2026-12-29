# UX02：四区导航和切换隔离

被测产品 `cb24132708bc2d9aea05fea26fab26db20266bfe`，Class ON 实际 Verilator 5.054。已发布中间候选 `7a1e2d6f1e94ae58fcb465fa43645ffff078de7c` 包含这一实际产品源码；U02 完整矩阵补测 `2ad72acb2ac3f2ff70d3a5500885f228476c7021` 的产品、CMake 无改动，test delta 仅 U02 取样时序与未登记 v21 手工探针。原 W42 真实 fixture 218 文件 SHA 验证未变。

## UX02-01

- 唯一常驻四区、10个叶项（9旧物理页，运行/覆盖分开），Ctrl+1…6、J、Enter 和原页名真实可达；不靠隐藏旧按钮或直接后台调用。实际活跃新单元格跨区保存、一次撤销；已有指令实际清空后 Ctrl+3 和实际鼠标均不破坏同一个 live editor，Esc 取消不增加 undo、不写业务、不启动仿真。
- 真实历史事件字段、seed 和波形窗跨区保留；导航本身无写回/执行。
- 14旧验证入口在新实际区内路径复用原动作；UX01 完整四态回归通过。直接文件编辑明确确认；打开期间另一写入真冲突后保存拒绝，外部内容不覆盖，本地修改保留；正常两文件明确保存通过。
- [最终9项定向真实日志](../UX02-01/attempt-cb24132/ctest.log)、[真实7图](../UX02-01/screenshots-final/SHA256SUMS)、[独立UX02审查](../UX02-01/qa-invalid-editor-green.txt)。

## UX02-02

- 从A含草稿打开B，Stay 实际取消返回原覆盖页/具体tab及同一历史上下文；回到激励页原始独立预览和输入仍保留；源和目标文件、launch和撤销未意外改变。
- 实际异步工作队列控制延后原A的事件/监测，B完成读取后再实际执行释放的原QRunnable，旧 poll finished 真正抵达，B历史/选择/状态/文件不被污染；回A重选原始seed/事务。不是人工派送假结果。

## 回归

- [64项Class ON基本旧受影响日志](regression-cb24132-basic/ctest.log)全部通过、无fail/skip（含真实2005任务历史路径）。
- [20项实际Class及10个必要fixture组](regression-cb24132-physical/ctest.log)：19通过、初轮U02窄暗四档坐标旧值失败。经两位独立定位，真实布局后重新获取tabRect中心，不改产品、不删hit/index断言。[最终U02实际17档全部通过](u02-matrix-2ad72ac/ctest.log)，fixture摘要和产品源码不变，故组合受影响84个不同注册名称均通过；不是全205或现场签核。
- Class ON 登记205，1个pure备用由actual替代；其余名称本轮未选，不计PASS。 [原始Class工具和物理证据档](../physical-archive/)。
- [旧未登记手工v21探针](../manual-v21/README.md)分别记结果：合适offscreen画布 S1–S10通过，strict S0 legacy JSON归一化/自动草稿标记的字节比较不通过；精确036e99d旧版真实路径复现同类现象，SV/Make/IR/状态/历史字节保留。额外stage S6b/S7用实际取消后重新录入差异，S3旧rev冲突拦截后真实重新确认，核心业务保护通过而严格元数据红仍保留。S1/UX04、S8/UX03以及旧V1无合法资格却期望PASS的S9另列，不能降E01以绿灯。不计入84 CTest通过。后续UX03/UX04与GP03仍需核对，不宣称消除所有旧问题。Qt实验室offscreen不是原生X11/Windows或人员/商业现场。
