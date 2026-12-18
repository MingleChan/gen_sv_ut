# 原生迁移和交接

开始前查看 [进度](MIGRATION_STATUS.md)、[架构](NATIVE_ARCHITECTURE.md) 和 [兼容规则](COMPATIBILITY.md)。各阶段独立提交，保留 tests、benchmarks 与 examples。遇到下表建议等级变化时先停下，说明阶段成果、验证缺口、下一项和建议等级，等待用户切换后继续。等级由用户控制。

| 阶段 | 建议等级 | 工作与退出条件 |
|---|---|---|
| P0 | Extra High | 冻结参考实现，验证 EL7 工具链，明确架构和兼容要求 |
| P1 | Medium | CMake/Ninja、独立核心库和 CLI 骨架，完成 ParamInfo、PortInfo、DutInfo 对照测试，建立双平台构建检查，单独验证 Qt 最小窗口可行性 |
| P2 | Extra High | 预处理、RTL 结构解析、顶层识别，比较模型与诊断 |
| P3 | High | 模板、生成上下文、CLI 及 TODO，比较生成工程和语法检查结果 |
| P4 | Extra High | 预览、增量更新、冲突保护、回滚、备份和迁移，故障注入验证 |
| P5 | Extra High | SV 反向同步、草稿及代码回写，验证往返一致性 |
| P6a | Medium | Qt 主窗口、导航、通用布局和基础表格 |
| P6b | High | 编辑交互、校验、撤销、补全、差异和性能对照 |
| P7 | High | 仿真调度、缓存、回归、报告及 Makefile 兼容，消除发布环境 Python 依赖 |
| P8a | High | 双平台打包、依赖审计、真实环境验收及优化 |
| P8b | Extra High | 最终审查与发布决策，列出未覆盖项 |

每个阶段补充可独立运行的检查，记录参考分支、变更范围、构建命令和结果。分阶段保留旧实现，只有在新实现的对照测试通过后才能切换生产入口。
