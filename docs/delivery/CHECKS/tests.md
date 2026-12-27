# CHECKS 测试记录

在 Linux 共享工作区使用 Python 3.12.14 和集成方提供的 `/tmp/build/svut`。本次复核直接运行已有测试，不重新构建工程。两个脚本都在临时目录创建夹具并调用真实 CLI。审计输入是构造的日志，清单输入是临时工程文件，不涉及商业仿真器运行。

```bash
cd /workspace/gen_sv_ut
source /tmp/svenv
python3 -B native/tests/audit_contract.py /tmp/build/svut
python3 -B native/tests/manifest_contract.py /tmp/build/svut
```

两条命令均返回 0。标准输出如下。

```text
94 audit fixtures, text/JSON/JUnit; 9 CLI errors passed
I01 R01 R02: ordered nested lists, literal paths, alias rejection, stable export, relocation, drift and malformed manifests passed
```

A01 至 A04 共享第一条命令的 94 组日志，每组分别运行文本、JSON、JUnit 三个模式，另有 9 项 CLI 错误检查。I01、R01、R02 共用第二条命令，脚本未输出独立用例总数。以下结果按断言归类，负例的预期是正确拒绝。

## A01 解析字段与首错

命令为 `python3 -B native/tests/audit_contract.py /tmp/build/svut`。

| 输入及预期 | 实测 |
|---|---|
| CRLF、ADD 与 XOR 同名字段、合法 64 位最大计数应可读 | 正常样本均为 COMPLETE |
| 两个索引键 lanes[0][2]、lanes[0][3] 应可区分 | 两条独立记录，COUNT=2，COMPLETE |
| 先写索引事件，再写其他事件，应保留第一条 | JSON 首错字段为 lanes[0][2]，实际值保留 aXzF，结论 FAIL |
| 越界事务周期或计数、恶意 XML 值、非法枚举、CH 带下标应拒绝 | INVALID，三种输出均非零 |
| 空下标、负下标、范围、前导零、残缺括号、字母、溢出、超长名称等分别放入字段行和事件行 | 两类记录均被拒绝 |
| 已检、漏检不守恒或未知或差异超过已检数应拒绝。两者同时等于已检数允许重叠 | 前者 INVALID，后者 FAIL，未误判成格式错误 |

限制为手写索引语法与 V1 数据层。没有凭日志推断 RTL 的实际数组上下界。

## A02 识别证据缺失

命令为 `python3 -B native/tests/audit_contract.py /tmp/build/svut`。

| 输入及预期 | 实测 |
|---|---|
| 字段、尾标和唯一 PASS 齐全 | 简写 PASS、完整 DUT/TIME、100.250ns 均为 COMPLETE |
| 分别去掉尾标、终态，仅保留旧 PASS，或输入空日志 | 均为 UNVERIFIED，退出 1 |
| 重复字段键、尾标数量不符、重复尾标、尾标晚于终态、关闭后追加事件 | 均为 INVALID，退出 1 |
| 双 PASS、PASS 和 FAIL 分行并存、同一行拼接终态 | 均为 INVALID |
| 带前缀的事件、尾随空格、双空格、行内 NUL、超长事件、残缺标签或缺失 DUT/TIME 值 | 均为 INVALID，未使用前面的正常记录放行 |

复核前曾在原程序上重现带前缀的 DIFF、截断的 PASS 分隔列和同一行追加 FAIL 返回 COMPLETE。本次测试已覆盖并拒绝这些输入。未穷举所有字节截断位置。

## A03 检查完整性结论

命令为 `python3 -B native/tests/audit_contract.py /tmp/build/svut`。

| 输入及预期 | 实测 |
|---|---|
| 正常必检记录及唯一正常终态 | COMPLETE，退出 0 |
| 必检零触达、漏检、独立 SKIP，其他证据完备 | INCOMPLETE，退出 1 |
| 普通旁路终态、计分板旁路摘要、运行配置或警告指明旁路 | UNVERIFIED，退出 1 |
| UNKNOWN、DIFF、EXTRA、MISSING、终态 FAIL 或额外错误标识 | FAIL，退出 1 |
| 正常 PASS 同时出现测试管理器失败、用例失败、计分板异常计数、零匹配、零字段、logger 错误计数或排空超时 | 均阻断 COMPLETE，得到 FAIL |
| 异常事件、漏检及旁路终态同时存在 | FAIL，保留第一条事件，未降为 UNVERIFIED |

这里验证可观测证据的判定优先级。没有检测完全未出现在日志中的业务义务。

## A04 CLI 与 CI 导出

命令为 `python3 -B native/tests/audit_contract.py /tmp/build/svut`。夹具路径含中文和空格，文件名为 `日志 with spaces.log`。

| 检查 | 期望与实测 |
|---|---|
| 94 组日志的三种输出 | 282 次调用均满足返回码断言。文本首词匹配，JSON 用 json.loads 解析，JUnit 用 ElementTree.fromstring 解析，失败类型与预期相符 |
| 无日志参数、仅 --json、仅 --junit、未知选项、同时请求两种机器格式 | 5 项均返回 2 |
| 文本模式缺文件、传入目录 | 2 项均返回 1 |
| JSON 和 JUnit 模式缺文件 | 2 项均返回 1。JSON 为 UNVERIFIED，XML 的 failures 为 1，各自可作为单文档解析 |

未在外部 CI 平台导入 JUnit，证据限于标准解析器和 CLI 退出码。

## I01 导入工程依赖

命令为 `python3 -B native/tests/manifest_contract.py /tmp/build/svut`。

| 输入及预期 | 实测 |
|---|---|
| top.f 通过 -F 引入 rtl/lib.f，通过 -f 引入 end.f | 按顺序得到 rtl/pkg file.sv、rtl/top.sv，带空格的源是一个路径，前者来源行号为 2 |
| top.f → deep.f → end.f 两级嵌套，deep.f 带 BOM 和 CRLF | 顺序项逐项相等。第 2 行展开 include 的 rtl、点目录及宏 A、B=2，第 3 行展开紧连参数 rtl、VALUE=3 和子列表，随后是 end.f 第 1 行两个源 |
| 直接及跨列表循环、缺源、缺目录、未知选项、未闭合引号、空参数、-D 吞选项、空宏、NUL、越根路径 | 非零返回。坏行可定位到 end.f:2，间接循环包含 top.f:1、rtl/lib.f:2 和 cycle |
| 命令替换文本、空列表、纯注释、仅目录与宏无来源 | 均拒绝。夹具工作目录与工程根均未生成 boom 文件 |

未对不同商业工具的全部私有选项、递归上限或最大文件规模做压力测试。

## R01 生成可移交清单

命令为 `python3 -B native/tests/manifest_contract.py /tmp/build/svut`。

| 输入及预期 | 实测 |
|---|---|
| 同一工程两次导出，文件名含空格，根目录含中文 | 序列化输出相同，schema 与十项 run 配置符合预期。6 项摘要逐个等于 Python hashlib 对实际文件字节计算的 SHA-256 |
| 工程含 trace.vcd、.env 和示例源码 | 输出未出现临时根目录、私密标记及源码正文，默认文件集合未增加 |
| 直接指定文件，seed=0，transactions=4294967295 | 导出成功，保留 rtl/pkg file.sv |
| 负数、越界、浮点、布尔、零预算、额外键、非法名称、命令参数 | 拒绝导出，match=false |
| 绝对路径、越根、文件当目录、不存在目录后接 ..、NUL 及文件或目录符号链接 | Linux 上全部拒绝，目录链接引用还定位到 end.f:1 |

此处只检查生成的内容和路径约束。tool 为配置中的版本文字，不表示执行过对应工具。

## R02 复现前差异校验

命令为 `python3 -B native/tests/manifest_contract.py /tmp/build/svut`。

| 输入及预期 | 实测 |
|---|---|
| 复制到另一根目录并核验，末尾恢复原清单再核验 | 两次均返回 0，match=true，changes 为空 |
| util.svh 单字节大小写变化、删除该头文件、增加 other.sv | 分别返回 replace、remove、add。路径包含 /files/rtl~1util.svh 或 /files/other.sv |
| 分别更改 seed、事务数、工具、宏、参数、顶层、执行参数、用例 | 全部返回 1，差异路径指向对应 run 属性 |
| 同时增加 more.SVH、改 top.sv、改工具和执行参数 | 一次列出四项差异，每项仅含 op 和 path |
| 删除必需 rtl/top.sv | 返回 1，error 指向缺失文件 |
| 破损 JSON、重复键、非法根类型、尾随 NUL 或第二文档、整数被等值浮点替换、错误版本及非法摘要 | 10 组均返回 1，match=false 并提供 error |

复核前曾重现 103.0 与 103 比较相等、清单尾随 NUL 后仍 match=true。上述负例覆盖了这两类问题。本次没有验证并发写入下的原子快照或跨操作系统迁移。
