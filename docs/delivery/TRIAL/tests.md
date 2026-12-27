# 草稿试跑原生测试

## I06 草稿试跑

### 独立复测

基线 `44c917a`，Linux、GCC 14.2.0、C++20。使用现成无 Qt 的 `svut` 和 `libsvut_core.a`，仅在独立临时目录产生编译输出。[原生测试](../../../native/tests/trial.cpp) 的两个参数依次为生成器和示例 RTL。

```bash
cd /workspace/gen_sv_ut
source /tmp/svenv
out=$(mktemp -d /tmp/svut-i06-XXXXXXXX)
core=/tmp/svut-nogui
g++ -std=c++20 -Wall -Wextra -Wpedantic -Werror -I native \
    native/core/trial.cpp native/tests/trial.cpp "$core/libsvut_core.a" \
    -pthread -o "$out/trial_test"
"$out/trial_test" "$core/svut" examples/demo_alu.sv
```

另用 `-O2 -DSVUT_NO_RENAMEAT2` 并在静态库之前编译链接 `native/core/transaction.cpp`，覆盖旧内核的逐文件安装路径。两种构建均使用 `-Werror`，包括 GCC 14 的 `-Wdangling-reference` 检查。

### 正例

- 在带空格的外部目录放置 `demo_alu.sv`，生成多层正式工程。首次打开时没有配置文件，只传 `gui` 和 `_revision`，接受条件改为 `valid_i`。中文多层目标和经 `../project-trial` 到达的兄弟目录都能使用，正式工程仍无配置文件。
- 完整文档用 `data_a_i` 区分磁盘 11、未保存草稿 22、上次日志 33。副本中的 SV 只有新约束 22，保留手写的 `data_b_i == 7`。运行参数为 `tc_new`、seed 807、9 笔。新增 `tc_new.sv`，删除 `tc_old.sv`，正式用例不变。两类文档都逐一断言正式工程和副本重新同步的完整版本号与返回值一致。
- 核对嵌套 `-F` 清单、外部 RTL 引用、额外断言、CRLF 头文件和生成状态的字节，检查副本文件不与源文件共享身份。`source_fingerprint` 从副本 `sim/` 解析两份清单成功。20 MiB 波形、旧可执行文件、缓存、覆盖率、日志、历史及备份都未带入。写入试跑失败日志并删除副本后，正式文件集合、各文件摘要及修改时间相同，外部 RTL 摘要相同。

### 反例和清理

| 注入 | 实测结果 |
|---|---|
| 同步后外部追加协议代码 | 报 `Stale document`，保留外部修改。 |
| 修改手写约束、跨目录用例名、两用例共用 RM 未确认 | 分别报 `Handwritten constraint`、`Invalid case name`、`Shared RM confirmation required`。 |
| 同目录、祖先、深层子目录、已有空或非空目标、缺失目录再接 `..` | 全部拒绝，已有哨兵和空目录均保留。 |
| 源或目标祖先链接、链接后接 `..`、目标悬空链接、TB 子目录和悬空头文件、外部 RTL 链接 | 全部拒绝。还把 `sim/`、Makefile、两份清单、顶层、配置及状态逐个换成指向原内容的链接，全部拒绝。 |
| TB 及嵌套 RTL 清单越界、循环、改写 Makefile 输出目录、写锁、17 MiB 的 `.sv` | 均未发布副本。 |
| 子进程将 `RLIMIT_FSIZE` 设为 1024 字节，忽略 `SIGXFSZ` | 真实暂存写失败，异常含 `Cannot write`。目标父目录快照与调用前相同，无副本及暂存残留。 |

符号链接和文件大小故障注入依赖 POSIX。Windows 未实测。

### 补充编译证据

另用临时原生调用程序给生成工程传入 `valid_i`、固定值 22 和 `tc_smoke`。本次原版本前 12 位为 `4160f0b05f70`。接口返回的草稿版本和现有 `svut sync` 对副本的读回均为 `aeb6017144cba3e0628587e6c9029addc41f0647907edbcf6df0cc52614682b7`。版本随工程内容和生成时间变化。

在副本 `sim/` 下，`make -n comp` 展开到 `../rtl/rtl.f` 和 `../tb/tb.f`，输出指向 `log/comp.log`。执行 `python3 -B /workspace/gen_sv_ut/benchmarks/lint.py`，pyslang 12.3.0 编译 `tb_top`，启用 SVA 后报告 `Build succeeded: 0 errors, 0 warnings`。本项未运行 UVS。

### 主审离屏集成复测

在 Unix 的 Qt 构建中运行 `QT_QPA_PLATFORM=offscreen ctest --test-dir /tmp/build -R '^draft_trial_ui$' -V`。使用真实 CLI 生成工程及回写副本，以受控 make 替身验证运行参数、失败和重试，未调用商业仿真器。未保存草稿的三列分别读出 22、11、33。故障退出后 SEED=808 重试成功。另从主窗口打开已保存草稿并返回，检查过期输入拒绝和目录清理。[专项日志](../evidence/trial-timing.log)
