# ON02-02 · PASS

被测提交 `8432b01fd73793837a4108c2f1a574b38ac0dbc1`

环境 Debian 13 x86_64 · GCC 14.2 · Qt 6.8.2 offscreen · Icarus 12

测试 on02_negative_ui_contract · on02_table_tool_repair · on01_backend_preflight

退出码 0

```sh
SVUT_ON02_SCREENSHOTS="$PWD/f2-evidence" ctest --test-dir "$BUILD" -j2 -V --no-tests=error -R '^(table_check_contract|table_check_ui|on02_negative_ui_contract|on02_table_tool_repair|on01_import_ui|on01_import_readonly_ui|on01_backend_preflight)$'
```

## 验收要求

逐一定位无效项并禁止沿用旧结果。无有效功能检查只能明确显示未检查或阻断。不能显示功能通过，0 次比较不得当作完成

## 操作与证据

逐项先运行有效表，再实际点击预览和运行。宽度变化额外直接尝试沿用旧准备结果，核对具体 RTL 文件或 IR 变更，再重开核对绑定拒绝。每次阻断比较工具调用、原始仿真日志、已保存表格的前后字节。工具修复先只检查版本，显式再次运行才启动 DUT。

events.jsonl 记录每次操作、诊断、工具及日志摘要。rows、source、ir 各自的 tools 和 physical 日志记录当组实际调用及输出，对应截图按故障命名。整轮退出结果见 ../ON02-01/ctest.txt。

## 实测

空期望、无有效拍、4096、零掩码、RTL 及 IR 位宽变化全部阻断，未复用通过，已保存表格不变。修复工具路径后实测 4/4。

## 范围

只使用仓库夹具，日志的临时路径已脱敏。事件中的原始摘要对应脱敏前临时文件。
