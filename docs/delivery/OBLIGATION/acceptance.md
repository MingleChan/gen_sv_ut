# 输出义务验收记录

## F06 输出拍和条件义务

以 `63d9580` 为基线，按 [分项验收表](../S08-F06.md) 对照。已在独立构建目录执行 [专项脚本](tests.md) 的完整命令。原生与 Python 生成和受保护区更新一致，pyslang 对配置后的完整 TB 和自动 SVA 静态编译通过。Icarus 四态与计数 8/8、Verilator 生成类 23/23 符合预期。失败注入例的通过条件包含计分板拒绝和 audit 非零退出。

| 步骤 | 实测 |
|---|---|
| F06.1 指令与位置 | 0x15 和 0x16 连续输入，ADD 三项应检及已检分别为 1、2、2。索引 0 未命中一次，索引 0 和 2 同拍仍独立，XOR 不消耗 ADD 义务。两个无全局握手的包首也得到同样计数。 |
| F06.2 关闭期望投递 | 两笔 ADD 共 6 个 ACT、0 个 EXP，三项 MISSED 为 1、2、2，首错为 SKIP，终态和审计均为 FAIL。保留一笔正常 XOR 仍失败。只丢第一个索引 0 时其余 6 对正确匹配。 |
| F06.3 条件与豁免 | carry_o 条件始终为假时 UNREACHED=2，审计 INCOMPLETE。显式豁免时 WAIVED=2，理由解码为“保留 bit”，不计入应检或已检。仅有豁免的独立样本审计 INCOMPLETE。 |
| F06.4 掩码与四态 | 低四位掩码下 8'hz5 对 8'hx5 通过，普通比较也通过。掩码内同 X 得到 UNKNOWN=1、DIFF=0。单侧 X、单侧 Z、X 对 Z 均为 UNKNOWN=1、DIFF=1。 |
| F06.5 兼容与更新 | 无新声明的 7 对比较成功且没有新行或尾标。混合配置下旧字段已检 6 次。另从基线导出旧生成器和模板，在旧工程手工启用 ADD/carry_o，分别由当前原生和 Python 更新，声明保留、TB 目录一致，静态编译 0 错误 0 警告。 |

### 兼容回归

私有构建 CTest 11/11 通过，范围为 `field_class`、`field_contract`、`observer_contract`、`audit_contract`、`generation_parity`、`update_parity`、`cutover`、`simulation_parity`、`impact_contract`、`import_integration`、`bind_contract`。Python `test_update.py` 的 5 项通过。全量回归及状态索引由主审负责。

### 验收边界

Verilator 5.054 提供二态类执行证据，临时副本的两处适配见测试文档。Icarus 提供生成比较和计数逻辑的四态证据。未在 UVS/UVD 上执行完整 TB，尤其是 SVA Reactive 区与 monitor 的同拍顺序、异步复位抢占和顶层终态传播，仍需现场仿真。当前主要适用单采样时钟和协议表描述的固定延迟输出。规则须在连接前声明，掩码限每元素 1024 位。

### 主审结论

通过。保留字错误和自定义包首关联问题已修复并重新验证。[专项日志](../evidence/obligation.log)中 PASS 后一列为样本预期的审计结果。[七组端到端检查](../evidence/obligation-audit.log)与独立 CLI 审计的 117 组输入和 9 组命令错误均通过。加入混合记录漏检、重叠声明、尾标缺失、无效理由等反例。[全量回归](../evidence/batch-regression.log)共 62 项通过。
