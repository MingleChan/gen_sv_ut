# EV05-02 · 缺查看器、错源码、无波形、未知时间单位降级与返回状态保留

**通过**　受测提交 `1c49629fa52ffc996bf2b480ad546a0f52959de6`。Ubuntu 24.04 x86_64 · GCC 13.3.0 · Qt 6.4.2 (`offscreen`)。

## 实测负例与降级验证

1. **缺外部查看器**：
   - 指定不存在的查看器二进制路径，`wave_jump::plan()` 返回 `Mode::manual`、空 `program`/`argv`，不伪造成功启动状态。
2. **错版本源码（SHA-256 不匹配）**：
   - 绑定错误快照 SHA-256 后点击 `对应源码`，`Ev05SourcePanel` 进入 `VERSION_MISMATCH`，候选行数为 `0`（绝不伪造行号），`ev05DegradeLabel` 明确提示“已降级为事件/采样点查看（不伪造行号）”。
3. **无波形（缺 VCD）**：
   - `mini_wave::build` 明确降级为 `Level::samples`；`wave_jump::inspect` 返回 `wave_verified=false`，`plan()` 返回 `Mode::manual`，不伪造波形或时间。
4. **未知时间单位（`$timescale 5 zz`）**：
   - `wave_jump::inspect` 拦截非法时间单位，置 `wave_verified=false`、`precision_fs=nullopt`，`plan()` 返回 `Mode::manual`。
5. **返回保留原任务、选中字段与时间窗**：
   - 无论正常查看还是错版本降级后点击 `返回事件与波形`（`ev05ReturnBtn`），`EventEvidencePanel` 均完整保留 `eventSelectedTask="case_00042"`、`eventSelectedField="bus"` 以及活动时间窗 `[85000000..725000000] fs`。

## 原始证据

- 完整 CTest 日志（7/7 通过）：[ctest-ev05.log](ctest-ev05.log)
- 实现与测试：[source_linkage.cpp](../../../../../native/sim/source_linkage.cpp)、[event_evidence.cpp](../../../../../native/gui/event_evidence.cpp)、[ev05_wave_source_ui.cpp](../../../../../native/tests/ev05_wave_source_ui.cpp)
