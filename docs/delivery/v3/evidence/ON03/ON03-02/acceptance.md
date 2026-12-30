# ON03-02 · PASS

被测提交 `d4183decf360511eac2c45d9d6bc1ae7ece3a7a0`

环境 Debian 13 x86_64 · GCC 14.2 · Qt 6.8.2 offscreen · Icarus 12

测试 on03_gui_policy_contract · backend_quick_ui · regress_bound_smoke

退出码 0

```sh
ctest --test-dir "$BUILD" -j2 -V --no-tests=error -R '^(on03_gui_policy_contract|backend_quick_ui|regress_policy.*|regress_bound_smoke)$' --output-junit "$PWD/on03.xml" > on03.log
python3 tools/v3_qa/check_on03_gui_policy.py --junit on03.xml --verbose-log on03.log --evidence "$BUILD/on03-gui-policy-evidence"
python3 tools/v3_qa/check_on03_mixed_ui.py --junit on03.xml --verbose-log on03.log --evidence "$BUILD/on03-mixed-ui-evidence"
```

## 验收要求

失败与未检查均不得放行。环境继承不能静默放宽严格策略。能力不符说明差距。草稿隔离，双击只生成一个任务和一个执行记录

## 操作与证据

先使用受控端到端测试复现策略摘要错误和窄屏快跑残留正式按钮，见 red-*.log。修复后用 SVUT_SMOKE=1 启动，切换单例和批量、快跑与正式，双击提交，确认每次只生成一份历史。设置 137 笔，检查导出、原始 seed、缺工具和草稿隔离。逐个查看历史任务，破坏日志后再恢复，分别验证原判和当前证据。

events.jsonl 是运行轨迹和原始文件指纹，negative-* 是任务日志、策略和导出摘要。另见 ../ON03-01/ctest.txt 和两个独立核验日志。临时路径脱敏，摘要对应脱敏前文件。

## 实测

六任务中冒烟 1、失败 1、超时 1、错误 1、未检查 2，两策略均拒绝。环境污染、切任务、草稿、双击、无工具和历史损坏均未放宽。

## 范围

F3 受控判定夹具。未获商用签核，VA02 待现场。映射授权额外负例因 Linux 命名空间限制跳过。
