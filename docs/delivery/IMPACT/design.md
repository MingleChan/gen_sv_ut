# 变更影响索引设计

## I04 变更影响索引

### 入口与数据来源

`native/core/impact.hpp` 声明 `svut::impact_cli(const std::vector<std::string>& args)`，实现位于同目录的 `impact.cpp`。调用形式为 `svut impact OLD NEW`，参数向量从 `impact` 开始。两个路径分别指向有生成状态的工程根目录，允许指向同一工程。成功向标准输出写单个 JSON 对象并返回 0，有变更或未配置项也返回 0。参数错误返回 2，读取、解析或快照校验失败返回 1，错误 JSON 包含 `error`，不提供部分索引。

两个 `ProjectTree` 分别读取 `.ut-state.json` 与当前工程内 SV。用 `wb::document` 解析状态，用 `sv::parse_declarations` 逐条还原 `dut.params` 和 `dut.ports` 的声明，校验名称唯一性、参数类别、方向及顶层 `ports` 的数量和类型摘要。摘要按 token 校验，容许空白差别。读取用户实际编辑的工程源码，不要求与生成时文件摘要相同。输出前对两侧调用 `verify()` 检查读取期间的变化。没有写入、自动替换或调用仿真器的路径。I01 对应的 RTL 解析结果已固化在生成状态内，无需重新展开 filelist，也不访问 `dut_file` 指向的外部文件。

### 机器接口和差异分类

顶层包含 `schema=svut.impact.v1`、`old_module`、`new_module`、`changes`、`unconfigured`。先列参数再列端口，每组按名称排序。同名项比较属性，改名分别报告删除和新增，不推断二者关系。未变化且未受参数影响的对象省略。

| 字段 | 约定 |
|---|---|
| `kind`、`name`、`change` | parameter 或 port，区分大小写的基础名，added、removed 或 modified |
| `old`、`new` | 缺失的一侧为 null。参数含 kind、type、default。端口含 direction、type、signed、packed、unpacked、width |
| `reasons` | 同名项变化的属性名和可能的 parameter_dependency。新增或删除由 change 标识 |
| `references[]` | side 为 old 或 new，category 为 constraint、rm、instruction、assertion。file 相对对应工程，line 与 column 从 1 开始，列按 UTF-8 字节计。symbol 为命中的实际拼写，role 为 read、write、expected_value 或 check_enable |
| `unconfigured[]` | name 标出新版受影响端口，missing 列出缺失证据。空数组表示本次未发现缺项 |

`width` 表示单个元素的打包位数。内建类型基宽乘各打包维度两端差的绝对值加一，非打包维度另比。按声明顺序解析可支持的参数默认值，使用有界十进制整数、括号、一元正负号与加减乘。表达式递归深度上限 64，中间值绝对值和宽度上限 2147483647。自定义类型、系统函数、超界或无法求值时返回 null 并保留维度。按类型、默认表达式和维度内的参数标识符迭代传播依赖，因此 `W` 改动可关联 `N=W*2` 及使用 N 的端口。依赖只说明可能受影响。数值采用受支持表达式的数学结果，不处理完整 SV 定宽截断、参数实例覆盖或等价式化简。

### 引用绑定

使用 `wb::Code` 跳过注释，字符串整体分词，按完整标识符匹配。由 token 起始字节和行首表反查位置。扫描 `track_sources()` 跟踪的 tb/env、tb/tests 源码及指定的 `tb/sva/dut_sva.sv`，要求生成的 dut_txn、dut_rm、dut_protocol 和 dut_sva 文件存在。两侧独立建索引，新版仍保留已删除端口名的候选，以提示残留引用。

* 约束读取 dut_txn 及其直接派生类的 constraint 块，包括裸字段与 this 成员，识别 foreach 索引遮蔽。
* RM 和协议分别读取 dut_rm.sv 和 dut_protocol.sv 的方法，以及直接继承内建 RM 或 dut_protocol 的扩展方法。跳过初始化助手 init_exp_from_in。按形参及简单局部声明识别 dut_txn、dut_vif_t，支持数组接收者、mon_cb、drv_cb、检查开关及 inout 的驱动与使能别名。单独出现的局部端口同名量和未知对象成员不作为事务端口。
* 断言在 dut_sva.sv 的 property、sequence 体及 assert、assume、cover 表达式中取引用。屏蔽形参、常见局部声明及嵌套块遮蔽。生成的 X/Z 断言也会列出，不用于判断 RM 是否配置。

### 缺项判定与边界

仅检查新版新增或受影响的端口，排除状态中标出的时钟和复位。输入在约束、协议或 RM 中均无引用时标记 input_reference。输出和双向口要求在同一文件、同一方法、同一可写事务形参上找到期望赋值及显式开启检查的赋值。形参须为非 const 的 ref、output 或 inout，记录 receiver、method_line 和从零开始的 method_offset 字节位置用于分组。缺失时分别记录 expected_value、check_enable。两项分散在不同组时记录 same_rm。开关仅认直接赋值 1、'1、1'b1 或 1'B1。

该规则提供静态改动清单。未展开宏、跨文件 include、复杂类型别名、多级继承、任意层次路径或完整 SV 作用域。条件编译分支、同方法互斥路径、仅部分数组元素赋值、未被调用的模型都需要人工确认。动态使能和委托助手可能被提示缺项。未变化的端口不作全工程配置审计。
