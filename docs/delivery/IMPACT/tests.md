# 变更影响索引测试记录

## I04 变更影响索引

### 环境与命令

在 Linux 共享工作区使用已有原生生成器、静态库、g++ C++20 和 Python 3。先在 /tmp 下用仅转发 argv[1:] 的临时 main 链接独立入口，后用集成方提供的新可执行文件直接验证。以下两次回归均已执行，未运行全量构建。

```bash
cd /workspace/gen_sv_ut
source /tmp/svenv
g++ -std=c++20 -Wall -Wextra -Wpedantic -Inative native/core/impact.cpp \
  /tmp/impact-check/main.cpp /tmp/build/libsvut_core.a -pthread -o /tmp/impact-check/impact
SVUT_IMPACT_EXE=/tmp/impact-check/impact python3 -B native/tests/impact_test.py /tmp/build/svut
python3 -B native/tests/impact_test.py /tmp/build/svut
```

临时入口仅供本机复核，集成后只需最后一条 Python 命令。脚本用参数指定的 svut 分别执行 `-f RTL -o ROOT`，随后删除工程外 RTL，直接编辑临时工程内的 SV 作为索引输入。环境变量仅用于切换 impact 子命令的测试入口。两次最终运行均退出 0，输出相同。

```text
I04 passed: 16 changes, 4 exact tag_i references, configuration, read-only and failure cases
```

### 逐例证据

| 场景 | 期望 | 实测 |
|---|---|---|
| 同一工程及重复比较 | 自比无变更，跨版本重复结果相等 | 两个空数组，重复解析的 JSON 相等 |
| 改名、删除、新增 | tag_i 和 key_i 分列，删除 obsolete_o、BIAS，新增 carry_o、GAIN | 共 16 个名称集合精确匹配，缺失侧为 null |
| 默认参数和传递依赖 | W 从 8 改为 4，N=W*2 随动 | data_i 宽 8→4，result_o 宽 16→8，N 标记 parameter_dependency |
| 多维与未知位宽 | 打包维度相乘，非打包变化单列，无法求值不填数值 | bundle 宽 8→6，lanes 仅 unpacked，addr_o 的 $clog2 返回 null 并标依赖 |
| 方向及各类引用 | mode 仅改方向，tag_i 各类恰好一处 | direction 单项，旧侧四个 HIT 标记分别对应约束、RM、指令、断言。所有引用逐条按文件、行、字节列回读并匹配 symbol |
| 同名与伪引用 | 排除行注释、块注释、字符串、fake 成员、foreach 索引、局部 W 和 tag_i、断言形参及 initial 块局部量 | tag_i 无多余项，W 仅约束一处，check_obsolete_o 单独命中对应端口 |
| 配置充分 | 同方法写值并开启检查，支持外部 RM 子类及数组 | result_o、lanes 无缺项，lanes 命中 tb/tests/custom.svh，已引用 data_i 无缺项 |
| 配置不足 | 新输入缺使用，输出只有断言或给输入事务赋开关不得抵消缺项 | key_i 缺 input_reference，carry_o 缺 expected_value 和 check_enable，fresh_o 写 0 或读比较均未算开启，mode 经 win[0] 赋值后只缺 check_enable |
| 跨方法错误拼接 | split_o 的值和检查分散在两个方法时提示 same_rm | 首轮仅按文件分组漏报，改为方法与接收者共同分组后复测通过 |
| 只读与路径 | 中文路径和含空格路径可用，外部 RTL 缺失不阻断，读前读后文件一致 | 目录内全部文件相对路径、SHA-256 和 mtime_ns 快照相等 |
| 非法输入 | 少路径返回 2，缺失状态、截断 JSON、摘要冲突、重复端口分别返回 1 | 五例均有 error，无 changes，退出码符合预期 |

### 证据限制

测试断言见 `native/tests/impact_test.py`。夹具为真实生成后添加正反例文本的工程，含故意无定义的对象。未编译或仿真这些 SV，未验证商业工具、复杂宏展开、并发改写或运行时通道覆盖。测试使用临时目录，结束后自动清理。
