# 组合 Make 任务首个 E03 事件复核

基线为 2d5c375，独立分支 studio-v3/observed-ledger，依次提交 ce98e95、e3c6993、38c7bf8。只读接口复用已有审计流，不复制 reader、不调用 finish、不重复解析，常数时间检查流状态及受限长度的两个身份。仅在已开启审计、组合阶段、唯一任务且无 protocolDefect 时观察首条已被接收的事件。请求在 begin 时冻结 run_id 和含前导零的 task_id。仿真已启动和仿真通过分开判断。先前的阶段错误归因、正式通过、冒烟、超时和未知任务规则保持不变。

## 对照

使用 /workspace/qa/wave4/extended-1/on05-f4-evidence 中 21 份原始日志和 history.json，提取请求身份，将每一行喂给 RunLedger。取消样本重放时仅跳过原先额外的 Runtime override 标记，直接验证单个事件足以确认启动，原文件未改。watchdog 无 E03，沿用原有超时标记。此处未模拟新的 VVP 运行。

| 指标 | 修复前 | 修复后 |
|---|---:|---:|
| 含 E03 的 20 条流在首事件标记启动 | 0 | 20 |
| 13 条完整修复日志在终态仍缺 started | 13 | 0 |
| 审计、执行、状态或 LIMITED 资格与原历史不符 | 0 | 0 |
| 归档重放检查退出码 | 1 | 0 |
| Qt run_summary 退出码 | 1 | 0 |

无开始、重复开始、序号不连续、错 run、错测试或 seed、宽度不符、截断、超长、流已关闭、裸 PASS 和原始行与显示行不符时，测试不认定 E03 启动。开始后收到重复事件时保留已启动事实，最终判定仍为 INVALID。重放遵循原始日志中的行顺序，没有手工更改审计结果。

## 复跑本次隔离二进制

```bash
cd /workspace/svut-audit
source /workspace/toolchain/env.sh
export A=/workspace/build/audit O=/workspace/build/audit/on05-review
export L=$O/ledger F4=/workspace/qa/wave4/extended-1/on05-f4-evidence
export HOME=$A/home XDG_CACHE_HOME=$A/home/cache XDG_CONFIG_HOME=$A/home/config XDG_DATA_HOME=$A/home/data
"$L/old" "$F4"
"$L/fixed" "$F4"
"$L/test/red"
"$L/test/green"
```

归档驱动程序位于 native/tests/archived.cpp（本报告目录下）。两组测试共用相同的 Qt 库、测试目标 .o 和归档驱动 .o，差别仅为 run_summary.cpp 的旧对象或新对象。使用 toolchain/compile_one.py 和 link_one.sh 逐文件编译链接，Qt 采用 offscreen。警告日志中 RunTask 两个可选旧成员的初始化提示来自基线。上级目录 f4-21.log 和 negative-21.log 是用 88ea55a 的查验器对本轮 21 条历史和独立变异副本复跑的输出。旧版 17 条查验器会忽略 replays 下记录，其反例复跑被拒收，单独保留为 old-17-on-21-* 文件。
