# UX01：统一动作定义与实际权限路径验收

被测本地提交 `fa2d4a3c766506b5b506a94591f740c76cb81f93`，源码树与已发布候选 `20f10b39cd49cef1bfc52d7a9ef39d3a637dbb9a` 的 CMakeLists.txt、cmake、native 完全一致（git diff --stat fa2d4a3 20f10b3 -- CMakeLists.txt cmake native 为零）。两提交主要差别为验收记录。受测版本 Qt 6.8.2 offscreen、本机 Icarus 12。

- UX01-01：四态各14项 × 三种名称 = 168次精确检索；真实菜单与搜索落点一致14/14；实际点击表格、导航后 Ctrl+K 及 Ctrl+J 通过。原六阶段与九旧页未在此包删除，UX02迁移。
- UX01-02：四类实际登记变异均报具体 ID；30次禁用动作直接调用与搜索尝试业务树、mtime、hash、实际进程调用计数不变。实际 CLI 和后台 make 起进程证明计数并非写死；已批准路径不被放宽。直写取消2项及4项授权边界通过。
- [独立审计](qa-final-ux01.txt)、[新增三测试详细日志](../UX01-01/attempt-fa2d4a3/ctest.log)、[48项受影响旧测试的完整实际日志](regression-fa2d4a3/ctest.log)（48/48通过，0失败/跳过）。两组分别执行，未选项目不计通过；[未注册理由](regression-fa2d4a3/relevant-omissions.txt)。原始失败轮次全保留。
- 限制：Qt offscreen 真实鼠标展开菜单、键盘选条目，普通控件由真实 Qt 鼠标激活。纯弹层pointer激活诊断未通过（QPA 无 pointer grab）；原生 X11、Windows、现场试点和未登记 class 测试明确未验。该实验室门槛不是现场可用性或正式签核。UX02 将以真实可见四区控件验证新鼠标路径。任何旧测试未注册/未跑不计通过。
