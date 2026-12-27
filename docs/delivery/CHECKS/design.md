# CHECKS 详细设计

对应 [交付规格](../spec.psv) 中 A01 至 A04、I01、R01、R02。审计入口在 `native/sim/audit.cpp`，文件列表和清单入口在 `native/sim/manifest.cpp`。两条路径分别回答“这份日志能证明哪些检查已完成”和“当前工程与留存运行条件是否一致”。二者都不启动仿真器。

## A01 解析字段与首错

`svut::audit::parse_issue(std::string_view)` 返回可选的 Issue，供 CLI 和 GUI 复用。内部 `parse_field` 解析字段汇总。两者按固定键序消费所有令牌，检查前缀、单空格和行尾，拒绝额外键、残留文本与错误枚举。日志示例如下。

```text
[SVUT_ISSUE_V1] KIND=DIFF CH=ADD TXN=17 CYCLE=42 FIELD=lanes[0][2] EXP=1 ACT=0
[SVUT_FIELD_V1] CH=ADD FIELD=lanes REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=1
[SVUT_FIELDS_END_V1] COUNT=1
```

- CH 和字段基础名采用 `[A-Za-z_][A-Za-z0-9_$]*`。字段可附多级十进制下标，名称连下标最长 1024 字节。只接受规范的非负整数，拒绝空下标、范围、负数、前导零别名及溢出。CH 不允许下标。字段汇总保留原键，不将端口与元素自动合并。
- KIND 允许 SKIP、UNKNOWN、DIFF、EXTRA、MISSING、VALID_X。事件中通道、事务号、周期、字段及值缺省时用 `-`。EXP 和 ACT 接受十六进制字符及大小写 X、Z，原样保留。TXN、CYCLE 校验后保留字符串，避免大整数精度损失。
- 使用 `from_chars` 全串读取无符号 64 位十进制数。先验证 CHECKED 不超过 REQUIRED，再用减法验证 MISSED，避免加法回绕。UNKNOWN 和 DIFF 分别不得超过 CHECKED，允许两者重叠。

## A02 识别证据缺失

`svut::audit::read(std::istream&)` 按单次运行读取，接受 LF 和 CRLF。单行上限 65536 字节，字段记录上限 65536 条。出现 NUL、行内回车、过长记录或带额外前缀的机器行时标记无效，不能用已读的正常前缀得出通过。

1. 收集字段时用通道和完整字段名组成唯一键。按出现顺序保留记录及第一条合法首错。
2. `[SVUT_FIELDS_END_V1] COUNT=N` 关闭汇总，N 必须等于实际记录数。重复尾标、尾标后再写字段或事件、终态后补尾标均无效。
3. 只接受一个 TB_TOP 终态。兼容简写 PASS。扩展 PASS 须有完整 DUT 和 TIME 列，时间支持整数、小数及 s 至 fs 的常用单位。重复、相互冲突、粘连或截断的终态不允许通过。读到 PASS 后仍扫描后文。
4. 缺尾标、缺终态、没有必检记录或明确旁路时保留未验证状态。结构破损与证据缺失分别处理。日志自身无法恢复未声明的义务，也无法识别恰好仍组成完整合法记录的内容替换。

## A03 检查完整性结论

判定优先级从上至下，首个命中条件决定 Result.verdict。Result.reason 给出原因，first 独立保存第一条合法事件，后续事件仍参与判定。

| 结论 | 触发条件 |
|---|---|
| INVALID | 格式、范围、唯一性、顺序或尾标数量校验失败 |
| FAIL | 终态失败、非 SKIP 异常、UNKNOWN 或 DIFF 非零，或存在明确错误、超时及失败汇总 |
| UNVERIFIED | 旁路、缺终态、缺尾标或没有必检记录 |
| INCOMPLETE | 其余证据完备，但有 SKIP、漏检或零次触达 |
| COMPLETE | 唯一正常 PASS，汇总完整，每个键均触达且全部已检，无失败证据 |

兼容旧日志中的计分板、logger、测试管理器和用例结束信息。检查计分板错误、缺失、多余、零匹配或零检查，以及错误计数、旁路配置和超时。真实失败不会因缺尾标或旁路而降为未验证。只依据可识别的日志证据判定，不能推断运行外的设计正确性。

## A04 CLI 与 CI 导出

接口为 `svut audit LOG [--json|--junit]`。默认文本第一行含结论、原因和可用首错，后续列出各字段统计。JSON 输出单个对象，包含 schema、verdict、reason、fields 和 first_issue。无首错时为 null。JUnit 输出一个 testsuite 和一个 testcase，未通过时 failure 的 type 为结论。XML 只使用固定说明及经字符集校验的令牌。

只有 COMPLETE 且输出成功时返回 0。其余判定和文件错误返回 1，调用参数错误返回 2。日志必须是普通文件。机器模式读不到日志时仍输出单一 UNVERIFIED 文档，便于 CI 区分输入缺失与参数错误。

## I01 导入工程依赖

`Snapshot::list` 复用 `filelist_line` 分词。读取 UTF-8 列表，兼容文件头 BOM、CRLF、双引号空格路径及词首 #、// 注释。先记列表引用，随后深度优先展开，保留同一源的重复出现。order 各项记录 list、从 1 开始的 line、kind 和 value。kind 包括 filelist、source、include、define。

| 语法 | 解析规则 |
|---|---|
| 顶层 filelists、-f、-filelist | 列表内部相对路径以工程根目录为基准 |
| -F | 子列表内部相对路径以该子列表所在目录为基准。子列表文件名本身依父列表规则解析 |
| +incdir+、-I、-incdir | 检查目录存在，记录工程相对路径。支持组合目录和紧连的 -I 参数 |
| +define+、-D、-define | 检查宏名和字面值，保留顺序。支持组合宏和紧连的 -D 参数 |

禁止 Shell 求值和环境变量展开。拒绝缺失或空参数、把下一选项当操作数、未知选项、非法宏、无源输入、循环及越界引用。逐层附加文件名和行号。活动引用深度上限 32，每个列表最多 1 MiB，单行最多 8192 字节，总行数及顺序项各最多 50000。未扩展到任意仿真器私有语法或完整 RTL 预处理。

## R01 生成可移交清单

`svut manifest ROOT RUN.json` 读取十项运行配置，向标准输出写入一份 `svut.manifest.v1` JSON。顶层为 schema、run、order、files。

- run 保留 case、tool、top、seed、transactions、parameters、defines、args、files、filelists。工具版本由调用方写入 tool。seed 和 transactions 均为无符号 32 位整数，事务数必须非零。参数和宏为名称到字符串的映射。三个数组各不超过 10000 项。
- 顶层 files 以工程相对路径为键，值为原始字节的 SHA-256 小写十六进制摘要，依赖总数最多 10000。列表摘要与分词使用同一份原始字节，原始换行和注释也影响摘要。重复引用的顺序记录保留，文件摘要按路径去重。
- 除显式输入外，递归纳入 .sv、.svh、.v、.vh、.f、.inc、.memh 及 Makefile。扩展名忽略大小写。默认不打包源码、波形或环境变量。调用方显式填写的参数和宏会保留，应避免填入秘密。
- 将工程根目录规范化，逐段检查相对路径。禁止绝对路径、控制字符、越根、树内符号链接和不可用的中间目录。不会将 `missing/../file` 简化为有效文件。扫描范围限于当前工程树及受支持的依赖声明。

## R02 复现前差异校验

`svut manifest ROOT RUN.json --check MANIFEST.json` 先从当前工程及运行配置生成快照，然后把留存清单作为数据校验。不会按留存清单中的路径打开文件，也不执行其中的参数。

JSON 输入最多 16 MiB，解析深度小于 32，拒绝嵌入 NUL、重复键、非无符号整数的数值及尾随垃圾。先检查 schema、运行配置、摘要格式、顺序项类型和来源，再做 JSON 差异比较，避免 103.0 与 103 的宽松比较掩盖类型损坏。生成的序列化内容须小于 16 MiB。

一致时返回 0 和 `{"match":true,"changes":[]}`。不一致时返回 1，changes 列出从旧清单到当前快照的 add、remove、replace 及 JSON Pointer 路径，省去 value。必需文件缺失、读取或结构校验失败时返回 1，输出 match=false 和 error。无法构建快照时只报告阻断原因。清单用于差异核查，不认证来源或保证运行期环境等价。
