# E07 参数扫描退出和焦点复核

基线为 036e99d，独立 v3 工作树从 2d5c375 分支。红例提交 d07c26a，修复提交 09b56f8。v2 任何源码、测试和原始证据均未修改。只读参考 /workspace/qa/baseline-physical/ctest.log 的 189–200 行，节录于 baseline-excerpt.log。两提交间参数扫描产品文件未变，原测试只改为走 v3 的区域菜单。对应差异见 baseline-to-v3-*.diff。

## 已重现的两项缺陷

1. 关闭时的只读查询生命周期。主扫描结束后，定时器启动的最后一次 status 可能尚未退出，手动刷新也可再启动只读查询。旧代码仅以主进程状态判断 busy，finish 中向查询进程发 kill 不代表完成回收。默认析构使 QProcess 迟至 QObject 子对象清理时才被销毁，此时面板数据和作为回调目标的控件可能已经销毁。查询尚在 Starting 时真实点击刷新并按 Esc，稳定复现 QProcess 析构警告。只检查 NotRunning 会放过该错误，因为 QProcess 自己的析构也能发出这个信号。加强回归因此检查信号到达时 sweepStatus 控件仍存在，且对话框和进程最终都已销毁。
2. 新窗口从区域菜单打开时未请求激活，Xcb 下键盘焦点留在主窗口 navigation，参数单元格虽已被鼠标选中，编辑器无法获得焦点。修复在菜单退出后请求激活新打开的非模态窗口，保留原有编辑命中点、真实 F2、键盘粘贴和提交检查。

修复先停定时器并断开内部进程回调，再明确终止仍活动的自有辅助进程，kill 后使用有限的 waitForFinished 回收。未改 CTest 超时、未加测试延时，未改变审核和物理取消机制。正常运行时扫描窗和主窗均拒绝关闭，避免主窗销毁正在工作的面板。测试仍通过真实可见控件发起取消，验证已完成项与物理 CANCELLED，重新打开后续跑并检查二维有限结果，最后才发起刷新和即时关闭。

## 原始结果

| 子目录 | 环境 | 退出 | 结果 |
|---|---|---:|---|
| red | 复制的 v3 测试及同目录 CLI，offscreen | 0 | 一次原样运行约 9 秒，未复现 240 秒超时 |
| red-xcb | 同一原版，Xvfb 1600×1000 | 134 | 编辑器焦点失败，留存 e07-cell-editor.png |
| red-close | 原产品，真实刷新后立即关闭 | 0 | 出现 Destroyed while process 警告，单看最终停止信号无法捕获 |
| red-strict | 原产品，要求控件销毁前回收 | 134 | 同一警告，时机断言命中 |
| green/offscreen | 修复版，offscreen | 0 | 两次真实单元格编辑、运行中双关闭防护、取消续跑及刷新关闭均通过 |
| green/xcb | 修复版，Xvfb 1600×1000 | 0 | 同上，无进程析构警告 |
| green/xcb-1280 | 修复版，Xvfb 1280×800，strace -f | 124 | 测试进程 118982 已退出 0，status 进程 119792 收到 SIGKILL 并已 waitid 回收。跟踪器还在追踪自动派生的 dbus-launch 和 dbus-daemon，外层 50 秒保护触发，原始 process.log 保留。 |
| green/xcb-isolated | 修复版，Xvfb 1280×800，独立 D-Bus 会话中运行 strace -f | 0 | 重放 25 秒，测试进程 120127 回收最后一个实际 status 子进程 120574 后退出。无析构警告。 |

各子目录的 test.log、test.exit 为原始输出及退出码。绿例 e07-review.png 与 result.png 为真实窗口抓图。subject 记录基线、独立树起点及直拷二进制和工具摘要。没有证据可以把旧版一次 240 秒超时完全归因于相同缺陷。上述测试确认了 v3 共享的析构时序风险与菜单焦点缺陷，二者均已有针对性回归。

## 复跑隔离产物

原始比较使用 /workspace/build/integration 下两个程序的独立副本。试验版按文件逐个编译，先用 compile_one.py 编译 parameter_sweep.cpp 和 parameter_sweep_ui.cpp，再用 link_one.sh 链接这两个对象和既有桌面库，未用 CTest 指向其他构建。

```bash
cd /workspace/svut-audit
source /workspace/toolchain/env.sh
export D=/workspace/build/audit/e07-exit
export HOME=$D/home TMPDIR=$D/tmp XDG_CONFIG_HOME=$D/home/config XDG_DATA_HOME=$D/home/data XDG_CACHE_HOME=$D/home/cache XDG_RUNTIME_DIR=$D/home/runtime
args=("$PREFIX/bin/iverilog" "$PREFIX/bin/vvp" "$PREFIX/lib/x86_64-linux-gnu/ivl")
QT_QPA_PLATFORM=offscreen timeout -k 3s 50s "$D/green/parameter_sweep_ui_test" "${args[@]}"
QT_QPA_PLATFORM=xcb timeout -k 3s 50s xvfb-run -a -s '-screen 0 1600x1000x24' "$D/green/parameter_sweep_ui_test" "${args[@]}"
QT_QPA_PLATFORM=xcb timeout -k 3s 50s xvfb-run -a -s '-screen 0 1280x800x24' dbus-run-session -- strace -f -s 128 -o "$D/repeat-process.log" -e trace=process,kill "$D/green/parameter_sweep_ui_test" "${args[@]}"
```
