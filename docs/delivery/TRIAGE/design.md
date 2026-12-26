# 回归首因聚类与可比历史

## D06 回归失败聚类

入口为 `svut triage INDEX.json`。索引示例

```json
{"schema":"svut.triage.v1","context":{"model":"rm_2","rules":"r1","parameters":"W=16"},"tasks":[{"case":"tc_add","seed":103,"log":"logs/add.log","timing":"late_1"}]}
```

`native/sim/triage.cpp` 在索引所在目录解析相对日志路径，禁止绝对路径、上跳和符号链接。限制 16 MiB 索引、24 层嵌套、1 至 100000 个任务。拒绝重复对象键、重复用例和种子对、非 32 位无符号种子。每个日志用同一个 `audit::read` 流式审计。仅 COMPLETE 不入组。首因签名为类型、通道、字段和采样相对时序。调用方应给出相对时序标签，缺省为 unspecified，不用绝对周期猜测早晚。证据损坏、未验证或无首因的任务单独保留。输出 `svut.triage.summary.v1` 的 groups[].members 含全部原始用例及数值种子，按键排序，不受 Qt 预览 2000 行上限影响。上游索引应先统一数值 seed，文本前导零仍由原始 GUI 历史保存。

## D07 可比历史差异

`--baseline OLD.json` 先比较完整上下文（至少模型、规则、参数），不相同返回 incompatible 和空 changes。相同则按用例与种子对作并集，分类为 new_failure、persistent、changed_failure、resolved、not_run、new_pass、unverified、now_verified 或 previously_unverified。两次都通过的任务不重复列出。只有原失败且当前完整通过才算消失。当前存在不完整任务、缺测、基准不可比均返回 1。输入错误无成功摘要。此工具不运行索引中的命令，不改写历史。
