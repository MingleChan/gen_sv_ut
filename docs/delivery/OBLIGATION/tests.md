# 输出义务专项测试

## F06 输出拍和条件义务

从仓库根目录运行，传入已重建且包含配套 audit 的原生 CLI。脚本的输出文件、生成工程和模拟器构建全部位于独立临时目录。

```sh
source /tmp/svenv
python3 -B native/tests/obligation_regression.py /path/to/svut
python3 -B native/tests/obligation_regression.py /path/to/svut --verilator "$(command -v verilator)"
```

第一条测试命令需要 Python 3.12、Icarus 和 vvp。安装 pyslang 后自动对启用 SVA 的完整生成工程做静态编译。第二条增加 Verilator 类仿真，需支持 SV 类、时序、虚接口的版本及 C++20 工具链，建议 CTest 超时 300 秒。脚本明确列出未执行项，工具出错、计数、首错或判定不符合预期时退出非零。

### 覆盖方法

- 原生、Python 两条生成路径分别写入规则、条件与 RM 用户区，增加输入端口后执行更新，再更新应为零写入。比较生成的全部 TB SV 文件，静态编译发生在仿真适配之前。
- Icarus 不支持完整类环境，脚本将生成的 register_head、record、apply_output_rule、普通比较及打印逻辑放入模块，使用定宽结构替换类存储。首错出口和终态由夹具提供。8 例覆盖掩码外 Z 对 X、掩码内 X、同 X、单侧 Z、X 对 Z、未投期望、条件未达、仅有豁免。
- Verilator 夹具驱动生成接口，在负沿设值，使用实际 mon_cb、monitor、multicycle RM、邮箱、计分板和复位清理。5.054 对虚接口事件触发和关联数组队列传 const ref 有限制，脚本在临时副本把单接口同步事件移至编译单元，把只读窗口按值传参。夹具根据计分板返回值打印终态。完整环境的顶层、driver、coverage 和 SVA 调度未在该夹具运行。
- 每例原始输出交给 `svut audit LOG --json`，核对退出码、判定、字段、输出索引、五项计数、UNREACHED、WAIVED、掩码以及理由的明文与十六进制。输出末尾的 FAIL 或 INCOMPLETE 表示该样本的预期审计结论。

### 类仿真样本

| 样本 | 关键判据 |
|---|---|
| normal、no_fire | 两笔 ADD 和一笔 XOR。ADD 的延迟为 2、0、2，三项分别检查 1、2、2 次。no_fire 的两笔 ADD 都没有全局握手，仍完成 7 对比较。 |
| silent、silent_all、drop、filter | 只保留 XOR、完全静默、只丢第一个索引 0、过滤全部 ACT。静默不能通过，单次丢失后其余 6 对仍匹配，过滤报 MISSING。 |
| skip、diff | 只关目标字段或翻转掩码内一位，首错分别为 SKIP 和 DIFF，事务 1、周期 2。 |
| unreached、waiver、reset | 未达与豁免各两次，后者解码为“保留 bit”。复位取消未到期拍，保留已完成的零延迟拍。 |
| legacy、mixed | 空声明没有新日志，旧 require_field 与不同字段的索引规则共存，旧字段检查 6 次。 |
| bad_port、bad_index、bad_kind、blank、bad_mask、overflow、conflict、overlap、bad_cond、bypass | 输入端口、越界索引、未知指令、空白理由、零掩码、掩码溢出、重复冲突、与旧字段重叠、未定义条件和旁路均被拒绝。 |
