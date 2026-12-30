# 第四阶段六条验收记录独立复核

**范围**　复核对象为 fd336376c196a15f5702afd78b4ba431f450d682 的 candidate2 与 candidate2-xcb 原件。对照 ef53982 的 PLAN、acceptance.psv、三个包的 README、测试代码及拟发布脚本。两轮均为 Qt 虚拟显示实验室测试。未运行构建、CTest 或发布脚本，未改仓库。以下数字不得转写为 candidate3 的结果。

## 需要保留的口径

- candidate2 注册 196，选中 68 项全部执行通过，128 未运行。Xcb 另有四项退出 0。candidate3 清单增加 regress_bound_smoke 才有 69 项。GP01 的 800×560 追加接收在 candidate2 中无原件，须以新一轮确认。gp01_compact.hpp 中三个状态均检查关闭按钮物理命中，展开后实际关闭一次。
- GP01 发送计时器在进入历史前启动，三档共用。后续档含此前解压、留证及完整档重授权等耗时。接收计至可读字段，未测人员口述。拟发布脚本已改为发送累计。
- ON05 修复与首次预热通过 Qt 编辑器 Ctrl+S，后续十次在修复版追加不同注释后直接写文件，测稳定写入后的感知和点复测后的刷新。端到端未扣队列或刷新。F4 的“原始 50 拍”宜写为“50 笔有效比较及 25 拍后文”。已看到脚本区分有无波形的事件计数。
- 生成脚本已追加受测提交和清单比对。脚本自身仍需以开启断言的 Python 运行，建议入口拒绝优化模式，避免裸 assert 被跳过。另需对新一轮发布后的文件核对摘要、脱敏清单和链接。本复核未签署新一轮发布。

## 六条 AC 核查结果

均按每套 Qt 路径分别统计。详值见 candidate2.json。

| AC | 原件重算与边界 |
|---|---|
| ON05-01 | F2 的 14 个独立运行身份含父记录、重放、超时、预热和十次复测。13 位饱和值为 3、4095、−4096、−1。一次导航到事务 2 拍 3 的 result，4095 → −4096，事务 3 拍 4 为 −4096 → 4095。修复后 4/4，SMOKE_PASS，seed 1。F4 一次导航到事务 38 拍 38 的 dout，事件序号 114，A 为 38 → 39，B 为 40 → 41。 |
| ON05-02 | F4 共 21 个身份，6 FAIL、13 UNCHECKED 且审计 COMPLETE、1 TIMEOUT、1 STOPPED。均 LIMITED，无正式或冒烟通过。16 份 VCD 复读 1200 拍支持 3200 个事件，另有无波形的 600 个与取消前 3 个事件。超时无事件。微波形覆盖拍 6 至 70，缺失与超限降级为事件采样，未测试商用跳时。B 两种情形各重开重放和修复，父 ID、用例、前导零 seed 保持。宏和接口沿用 A 已定位首错。宏在原样复现准备后变更，启动被拦，热复测禁用。接口改变时原样按钮已禁用或点击后禁用，热复测禁用，实际进入 I04，16→17 位与混代拦截分列。不得称四种状态各执行两次点击。 |
| GP01-01 | 独立解读发送方 VCD 的 50 个有效上升沿，仅第 38 笔异常。3 份 ZIP 内容与目录逐文件摘要对应。GUI 与 CLI 共 17 对 JSON 语义相等，含结果入口复核同一完整包和 13 个负例。三档历史 FAIL，完整性 VERIFIED，前两档 BLOCKED，完整档 INPUTS_VERIFIED_TOOL_REQUIRED。 |
| GP01-02 | 对比 ZIP 与各负例目录清单，日志恰改一字节，删模型附件为 INCOMPLETE，缺清单、加可执行文件、改单字节和九种元数据错误均 INVALID。九份变异清单的内嵌摘要可复算。13 项均 BLOCKED。取消保留原回执。未执行与无写入依据是受控标记、前后目录快照及测试断言，未作系统级全进程跟踪。 |
| GP02-01 | 每套 16 样本、32 份 JSON 和 JUnit 输出逐字节一致。5 UNCHECKED、4 SMOKE_PASS、2 FAIL、1 TIMEOUT、4 ERROR。全部 LIMITED 且 formal_pass=false。成功和差异原件连同旁证与 ON04 的 normal、wraparound 一致。工程 24 个文件汇总摘要和一条历史记录摘要前后一致。 |
| GP02-02 | 去除第一行后与截断样本同字节。四个 ERROR 首因依次为 MARKER_TRUNCATED、PROVENANCE_DIGEST_MISMATCH、PROVENANCE_INVALID、PROVENANCE_FORGED。取消后旧目标字节保留，未创建新目标。命令样文本执行检查依据测试标记。 |

### 热复测秒数

每组剔除预热一次后保留全部十次，原始纳秒和中位数、最大值均与 verified.json 对上。

| 组 | 感知中位 | 感知最大 | 刷新中位 | 刷新最大 |
|---|---:|---:|---:|---:|
| offscreen F2 | 0.1413 | 0.2432 | 0.1666 | 0.2289 |
| offscreen F4 | 0.2494 | 0.2733 | 0.5955 | 0.6958 |
| xcb F2 | 0.1406 | 0.1804 | 0.1625 | 0.2727 |
| xcb F4 | 0.2732 | 0.3549 | 0.8468 | 1.3013 |

## 另列检查和复跑

candidate2 键盘矩阵有 17 组配置，18 个逻辑屏幕条目 × 2 主题，216 张截图。2d5c375 的 Xcb 第六个保存样本为 1.01953015 秒，确有一次超限。另行核验 ef53982 的 cli-green，注册 93，91 通过，2 跳过，严格对账退出 1。相同提交的 GP02 独立小屏输出 16 组和 32 份导出一致。这些附项见 annex.json。

~~~sh
cd /workspace/build/release-ac
python3 -OB review.py /workspace/qa/wave4/candidate2 > verified.json
cmp candidate2.json verified.json
python3 -OB annex.py > annex-replayed.json
cmp annex.json annex-replayed.json
~~~
