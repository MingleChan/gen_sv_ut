# EV05-01 · 小波形微窗性能、大波形外部跳窗与只读源码联动

**通过**　受测提交 `1c49629fa52ffc996bf2b480ad546a0f52959de6`。Ubuntu 24.04 x86_64 · GCC 13.3.0 · Qt 6.4.2 (`offscreen`)。

## 实测验证项

1. **小 VCD 微波形索引就绪 P95 性能（32 次实测 ≤ 200 ms）**：
   - 在已校验 F4 小 VCD 上连续执行 **32 次** `mini_wave::build` 索引与 ±32 拍窗口（tick `8..72`，时间窗 `[85000000..725000000] fs`）构建：
     - **P50 = `4.99 ms`**
     - **P95 = `7.34 ms`**（远低于 `≤ 200 ms` 指标）
     - **Max = `8.45 ms`**
   - 完整 32 组原始计时保存于 [ev05-wave-bench.json](ev05-wave-bench.json)。
2. **大于 16 MiB VCD 外部查看器精确跳至同一时间窗**：
   - 生成真实 `17,825,801` 字节（`> 16 MiB`）VCD 并与运行日志全 SHA-256 绑定。
   - `wave_jump::inspect` 与 `wave_jump::plan` 将活动 ±32 拍时间窗 `[85000000..725000000] fs` 精确透传至：
     - GTKWave Tcl 脚本（`svut_from_fs=85000000`、`svut_to_fs=725000000`、`gtkwave::setToEntry`）；
     - 实际可执行的外部探针查看器（`qualified_argv`），实测捕获参数精确包含 `> 16 MiB` VCD 路径及对应时间窗 `[85..725] ns`。
3. **只读 RTL 源码联动（版本核验、映射依据、候选明确标“推测候选”）**：
   - 在 `EventEvidencePanel` 点击 `对应源码`（`Ev05SourcePanel`），按运行快照 SHA-256 只读核验 `bus_top.sv`（文件 SHA-256 前后零修改，`verdict_immutable=true`）。
   - 界面清晰展示源码快照版本与映射依据；端口声明标注 `精确声明`，静态赋值驱动候选明确标注 `推测候选`。

## 原始证据

- 完整 CTest 日志（7/7 通过，含 `ev05_wave_source_ui`、`mini_wave_ui`、`wave_jump_ui`）：[ctest-ev05.log](ctest-ev05.log)
- 32 次微波形计时原始数据：[ev05-wave-bench.json](ev05-wave-bench.json)
- 实现与测试：[wave_jump.cpp](../../../../../native/sim/wave_jump.cpp)、[source_linkage.cpp](../../../../../native/sim/source_linkage.cpp)、[ev05_source_panel.cpp](../../../../../native/gui/ev05_source_panel.cpp)、[ev05_wave_source_ui.cpp](../../../../../native/tests/ev05_wave_source_ui.cpp)
