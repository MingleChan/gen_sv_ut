# EV01-02 · 外部修改冲突拦截、取消零写入、原子回滚与独立验证逻辑保护

**通过**　受测提交 `632fb6a48c417f37172e8cb69acac7a205ffd475`。Ubuntu 24.04 x86_64 · GCC 13.3.0 · Qt 6.4.2 (`offscreen`) · Python 3.12。

## 实测负例与恢复验证

1. **预览后取消（零写入）**：打开端口改名与新输出迁移预览后点击 `取消 / 关闭`，逐文件比对整个工程目录 SHA-256 快照与操作前完全一致（零部分写入）。
2. **预览后外部修改另一文件（冲突拦截 + 保留外部修改）**：预览迁移差异后，在磁盘外部修改工程内 `ut_gui_config.json`，点击 `确认应用迁移` 时由预像摘要 `review_digest` 拦截（`hadConflict() == true`），外部修改内容字节级保留，工程其他文件零写入。
3. **成功后原子回滚（三类工程均验证）**：
   - 接口演进应用成功后点击 `恢复上次迁移`（`svut project-ir rollback` 校验 `.svut_rollback.json` 摘要与后置快照），工程全部文件 SHA-256 精确恢复至迁移前快照。
   - CSR（P09）与外设响应器（P10）编辑成功后分别点击恢复按钮，工程全部文件 SHA-256 均精确恢复至编辑前状态。
4. **零静默覆盖独立验证逻辑**：三类工程在演进、编辑和回滚全流程中，用户手写的 `tb/env/dut_rm.sv` `USER_CODE_BEGIN: rm0` 逻辑及运行历史文件字节级保持完整；`review.cpp` `fingerprints()` 同步覆盖 `svut.project.json`、`tb/tb_top.sv`、`tb/peripheral/svut_responders.sv`、`tb/env/dut_csr_agent.sv`。

## 原始证据

- 完整 CTest 日志（9/9 通过）：[ctest-ev01.log](../EV01-01/ctest-ev01.log)
- 测试与实现代码：[ev01_evolution_ui.cpp](../../../../../native/tests/ev01_evolution_ui.cpp)、[review.cpp](../../../../../native/gui/review.cpp)
