# 历史重跑测试报告

## R03 原样重跑与当前重跑

在 Linux Qt 6 offscreen 上运行以下命令。测试用实际 CLI 生成 demo_alu 临时工程，使用受控 make 和 uvs 替身验证界面及调度，不申请仿真许可证。

```sh
cmake --build /tmp/build --target run_history_ui_test -j2
ctest --test-dir /tmp/build -V -R '^run_history_ui$'
```

native/tests/run_history_ui.cpp 覆盖以下断言，均通过。见 [主审记录](../evidence/history-retry.log)。

|输入或操作|预期与实测|
|---|---|
|旧任务无来源证明|禁用原样按钮，当前重跑仅填配置|
|给 rtl.f 增加宏后再还原|摘要变化，恢复后重新相符|
|原任务 tc_sanity，007，17 笔|保留三个字段。选中后变更 DEFINES 时禁用原样复现|
|准备后再修改宏|启动前阻断，未触发 make|
|恢复宏后启动，之后以 W=9 当前重跑|两条子记录关联同一父 ID，分别标记相符和宏差异|
|历史 command 含创建标志文件的指令|文件不存在，旧失败仍可定位|

替身以非零码退出，用于证明失败重跑仍能留下子记录。无真实 UVS 成败结论。
