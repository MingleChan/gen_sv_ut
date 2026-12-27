# 回写测试报告

## I05 回写冲突防护

执行 `ctest --test-dir /tmp/build -R '^(transactions|workbench_parity)$' -V`。两项通过，见 [日志](../evidence/write.log)。

1. 对共享 RM 预览后在父类文件追加一行，使用旧文档即使携带 --allow-shared-rm 也收到 Stale document。patch 帮助函数逐文件对比拒绝前后快照，外部追加内容保留。
2. 恢复原字节，未授权写入和不兼容双重修改仍拒绝。授权的一致修改写入成功。
3. 启用与禁用备份各注入 14 次错误，全部恢复原字节与修改时间。
4. 复用 [FIELD 更新测试](../FIELD/tests.md) 和 [完整回归](../evidence/batch-regression.log) 的 field_contract，新增输出后必检声明保留，重复更新零写入。
