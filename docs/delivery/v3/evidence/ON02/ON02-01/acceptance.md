# ON02-01 · PASS

被测提交 `8432b01fd73793837a4108c2f1a574b38ac0dbc1`

环境 Debian 13 x86_64 · GCC 14.2 · Qt 6.8.2 offscreen · Icarus 12

测试 table_check_ui · table_check_contract · on01_import_ui · on01_import_readonly_ui

退出码 0

```sh
SVUT_ON02_SCREENSHOTS="$PWD/f2-evidence" ctest --test-dir "$BUILD" -j2 -V --no-tests=error -R '^(table_check_contract|table_check_ui|on02_negative_ui_contract|on02_table_tool_repair|on01_import_ui|on01_import_readonly_ui|on01_backend_preflight)$'
```

## 验收要求

正常应检=已检=4、差异=漏检=0，资格 LIMITED。错误版在第 2 笔检出 4095 与 -4096 的差异。无外部脚本、手改 TB 或从 DUT 回填预期

## 操作与证据

从空工程点击导入，选取两层 top.f 清单，重新检查并确认。在用例与检查打开输入与期望，按 Ctrl+V 录入四行独立期望 3、4095、−4096、−1。点击预览，核对尚未落盘，再保存。销毁整个窗口，从打开工程重新进入，逐格核对输入、期望、有效端、两拍延迟和 0x1fff 掩码，实际运行。移除饱和截断构造回绕错误，重复相同操作。

当前 GUI 子进程的标准输出见 gui-on02-{normal,fault}.json，日志、表格和界面对应 .log、-table.json 和 .png。测试以只读方式观察该进程，并校验磁盘表格和原始日志的 SHA-256。仅将临时路径改为变量。ctest.txt 含本轮 7/7 退出结果及主要动作。无 gui- 前缀的旧图与 observations.txt 留作历史。

## 实测

正常应检 4、已检 4、差异 0、漏检 0。故障版差异 2，首错事务 2 第 3 拍 result 期望 4095、实测 −4096。均为 LIMITED，formal_pass=false。

## 范围

实际 Icarus 编译及仿真，Qt 离屏操作。仅验证单时钟定延迟。未进行设计师现场试点。
