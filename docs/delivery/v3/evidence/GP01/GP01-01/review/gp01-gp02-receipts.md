# GP01 与 GP02 逐例独立核验

GP01 两次桌面实测的 17 条接收操作全部复核一致。GP02 的 16 条日志操作及 32 个导出也全部一致。以下按操作计数。GP01 的 17 条包含同一份完整包从另一个菜单再次核验，因此对应 16 种包状态。

## GP01

复核使用集成离屏批次 `2d5c375dcb32dd6a40ab7553fda1d2673f05bf7f` 及实际 X11 修复批次 `08ccb52765ca45e15bcd45e38e49bfca6a33dbde`。后一批原生 Xcb 测试退出 0。较早的 2d5c375 同名 Xcb 测试在输入源路径时意外终止，其结果排除在 Xcb 成功证据之外。

两批各自从诊断、复现、完整三个 ZIP 解包。逐成员核对实际内容、摘要、字节数、清单和历史原判，再按原件复原全部 17 个接收目录。九份元数据反例使用测试中保留的修改后清单，分别重新验证清单内部摘要和其他成员。逐目录按原始文件清单核对字节，实际运行同一 CLI，校对原始 JSON、GUI 展示的 JSON、四项可见结果、两张对应截图及核验前后文件清单。17 次均与原有 GUI 结果一致，两批共 34 次独立 CLI 读取。比较以完整 JSON 的数据值为准。包的生成、核验和返回均保留原生产工程与历史。

| 桌面动作或输入状态 | 次数/批 | 完整性 | 允许的后续状态 | CLI 退出码 |
| --- | ---: | --- | --- | ---: |
| 诊断、复现两档 | 2 | VERIFIED | BLOCKED，分别为 DIAGNOSTIC_ONLY 和 NEEDS_EXTERNAL | 0 |
| 完整档，从首页和结果页分别接收 | 2 | VERIFIED | INPUTS_VERIFIED_TOOL_REQUIRED | 0 |
| 一字节变动、缺清单、额外文件 | 3 | INVALID | BLOCKED | 1 |
| 缺附件 | 1 | INCOMPLETE | BLOCKED | 1 |
| 缺复现信息、缺资格、缺阻断原因、阻断原因类型错误 | 4 | INVALID | BLOCKED | 1 |
| 诊断档或复现档声明具备重放资格 | 2 | INVALID | BLOCKED | 1 |
| 完整档自包含声明与资格矛盾、自包含但仍有阻断项、工作目录错误 | 3 | INVALID | BLOCKED | 1 |

原始生产记录的 50 个 DUT 输入输出由真实 Icarus VCD 单独解码。两批均只有事务 38 出现差异，期望 38、实测 39，包内仍保留历史 FAIL 和种子 00041。发送端权限环境发生变化后旧批准失效，获新批准才导出完整包。接收侧取消选目录保留此前结果，工具哨兵未观察到自动执行工具或传输命令。此项测试覆盖设置的哨兵命令；操作系统层网络隔离、接收者外部身份和专业仿真平台另验。

## GP02

样本和旁证保留自 `2d5c375` 的 Xcb 集成测试。逐份使用原始输入及七个实际选用的旁证重跑 CLI，完整字节与 GUI 的 16 份 JSON 和 16 份 JUnit 相同。另已对该版独立 Xcb 运行和离屏子集用相同方法取证。每一例的执行、审计、汇总状态、资格、formal_pass 和 smoke_pass 均与 XML 属性相合。16 例全为 LIMITED、formal_pass=false。

| 输入 | 例数 | 执行 / 审计 / 汇总状态 |
| --- | ---: | --- |
| 快跑、去旁证快跑、手选正确旁证、从已有工程审计 | 4 | SUCCESS / COMPLETE / SMOKE_PASS |
| 旧日志、已读取样本在磁盘替换、含命令或路径的文字 | 3 | SUCCESS / COMPLETE / UNCHECKED |
| 真故障、位于 64 KiB 原文预览范围后的差异 | 2 | SUCCESS / FAIL / FAIL |
| 漏检 | 1 | SUCCESS / INCOMPLETE / UNCHECKED |
| 真实代表性的超时文本 | 1 | TIMEOUT / FAIL / TIMEOUT |
| 截断、错配旁证、损坏旁证、伪造旁证 | 4 | SUCCESS / INVALID / ERROR |
| 旧式 sim_all 作业组片段 | 1 | SUCCESS / UNVERIFIED / UNCHECKED |

空工程文件菜单、已有工程结果工具菜单、保留已审计快照、重读、取消覆盖均有可见操作。1024×768 原生桌面另外走通两处入口和真实 F2 故障，导出的 1160 字节 JSON、640 字节 JUnit 与同参 CLI 字节一致。已有工程的 24 个文件逐字节保留。小屏的自动菜单悬停断言曾提前退出，完整 16 例 Xcb 来自 1920×1080，其他显示平台及真实设计师可用性另验。

## 复核命令

`check_gp01.py <evidence> <scratch> <svut> --metadata --all-receipts` 分别读取两组实际产物，均退出 0。每组被测 CLI 子进程按具体样本退出 0 或 1，见表。

`check_gp02.py <evidence> <svut> <scratch> --archived-inputs --raw-gui` 读取完整 Xcb 证据退出 0。CLI 审计子进程按上述样本结果返回，会将 INVALID、UNVERIFIED、FAIL 和 INCOMPLETE 体现为非零退出。

本轮使用的独立复跑 CLI 的 SHA-256 为 `a994e90defe3ac9d5d831a6d97dd025ff75cf591ed4a04da8a9444723ab799b7`。机器输出与源文件摘要另存于复核产物中。
