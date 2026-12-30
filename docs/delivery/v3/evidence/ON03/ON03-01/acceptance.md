# ON03-01 · PASS

被测提交 `d4183decf360511eac2c45d9d6bc1ae7ece3a7a0`

环境 Debian 13 x86_64 · GCC 14.2 · Qt 6.8.2 offscreen · Icarus 12

测试 regress_policy_mixed_ui · regress_policy_ledger · regress_policy · on03_gui_policy_contract

退出码 0

```sh
ctest --test-dir "$BUILD" -j2 -V --no-tests=error -R '^(on03_gui_policy_contract|backend_quick_ui|regress_policy.*|regress_bound_smoke)$' --output-junit "$PWD/on03.xml" > on03.log
python3 tools/v3_qa/check_on03_gui_policy.py --junit on03.xml --verbose-log on03.log --evidence "$BUILD/on03-gui-policy-evidence"
python3 tools/v3_qa/check_on03_mixed_ui.py --junit on03.xml --verbose-log on03.log --evidence "$BUILD/on03-mixed-ui-evidence"
```

## 验收要求

严格模式有冒烟则非零，显式模式仅含两类成功可为零，分桶始终一致。下次默认严格，快跑和冒烟均不升级签核。GUI 与同参数 CLI 相符

## 操作与证据

运行方式菜单及 Ctrl+K 均进入同一表单。选择回归任务，在严格和本次允许冒烟之间切换，读取发起前摘要、冻结策略和运行后历史，再按相同参数运行 CLI。ctest.txt 中 6 项通过、1 项跳过，两个独立证据检查退出 0。

按计划 F3 的两层证据分别核对。events.jsonl 与 F3 图片是正式和冒烟混合的受控判定及界面测试，没有生成真实正式资格。physical-* 取自实际 Icarus，原始日志经受控适配器进入真实 Make、回归子进程和导出。实际进程没有正式 PASS。actual-adapter-launches.log 与 ../ON03-02/events.jsonl 对照，含 24 次适配器调用和 3 组 CLI 对照。GUI 报告 Make 的退出码，CLI 报告回归进程退出码，失败均为非零。工具输出的临时路径已替换。

## 实测

受控 PASS 与 SMOKE_PASS 各 1，仅显式允许时聚合成功。实跑冒烟严格 GUI Make/CLI 退出 2/1，显式 0/0，下次 GUI 退出 2。桶、任务及导出一致，无冒烟提权。

## 范围

F3 受控判定夹具。未获商用签核，VA02 待现场。映射授权额外负例因 Linux 命名空间限制跳过。
