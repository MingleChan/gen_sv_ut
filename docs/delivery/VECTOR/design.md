# VECTOR 详细设计

本包承接 `docs/delivery/spec.psv` 中的 S06、S09。分支为 `implementation/ut-roadmap`，项目基线 `05fe9f5`，本次开始时 HEAD 为 `57399ea`，已有 S01 至 S04。

公共入口在 `native/core/vectors.hpp` 与 `native/core/vectors.cpp`。主程序传入去掉可执行文件名的 UTF-8 字符串数组，要求 `args[0] == "vectors"`。

```cpp
namespace svut {
int vectors_cli(const std::vector<std::string>& args);
}
```

使用 `svut vectors --help` 查看帮助。命令成功返回 0，参数、输入语法或数值错误返回 2，文件操作等运行错误返回 1。错误去 stderr。两条命令都要求 `--preview` 与 `-o 新文件` 二选一，W 默认为 16，可取 1 至 256。选项和值用空格分隔，不得重复。

## S06 向量文件导入

### 接口与数据模型

```sh
svut vectors import examples/vectors/alu.csv --width 8 --signed a,b \
  --map clock=tick,a=lhs,b=rhs,opcode=op,valid=en,reset=rst --preview
svut vectors import examples/vectors/alu.txt --width 8 --signed a,b -o imported.memh
```

每行代表同一时钟域的一个采样拍。`--map` 左侧为编译器角色，右侧为源文件列名，可仅覆盖部分列。未覆盖的角色使用同名列。六个角色必须全部找到且一一对应，物理顺序任意。额外列允许保留作备注，但列名仍需唯一，行长度仍需匹配表头。列名区分大小写，映射表达式中的逗号与等号为保留字符。

|角色|取值和语义|
|---|---|
|clock|十进制拍号 0 至 65535，严格递增。第一个拍号前及相邻拍间的空缺均补全零 idle。没有隐式首拍复位|
|reset|无符号 1 位，1 为断言。源为低有效复位时应先转换为断言标志|
|valid|无符号 1 位，无效拍仍保留显式输入且须通过范围检查|
|opcode|无符号 1 位，按原始位传输|
|a、b|等宽 W 位。无符号为默认，可选 `--signed a`、`--signed b`、`--signed a,b` 或 `--signed b,a`|

`--format csv|txt` 可以覆盖扩展名推断。自动识别小写 .csv、.txt。接受 UTF-8 BOM、LF、CRLF、空行和末行无换行。CSV 支持单行双引号、引号内逗号和成对双引号转义，不跨物理行。TXT 使用一个或多个空格或制表符分列，忽略以井号开头的整行注释。首个有效行是表头。

### 数值转换与错误定位

无符号十进制范围为 0 至 2^W−1。有符号十进制范围为 −2^(W−1) 至 2^(W−1)−1。无负号的 `0x`、`0X` 十六进制总按原始 W 位位串读取，有符号列的 `-0x` 表示负的幅值。例如 W=8 时，signed 的 -1 和 0xff 都编码为 ff，十进制 255 则越界。拒绝 X/Z、正号、下划线、浮点、随机关键字和表达式。每项最多 256 个数字。

`operand` 逐字符在最多 64 个十六进制位上做乘加，先检查进位与未使用高位，再按符号范围检查最高位。负数在 W 位内保留最低的 1 并翻转其上各位，负零归零。该方法可精确处理 256 位最小值，无有符号主机整数溢出。进入编译器的操作数统一为补零十六进制。

错误形如 `line 3, column 5: lhs (a): signed value out of range`。行号为从 1 开始的物理行，列号为从 1 开始的字段序号。重复表头指第二次出现的位置，缺少表头名指向表头末尾的下一个位置并给出缺失名称。短行指首个缺列，长行指首个多余列，映射冲突指源列。只有不属于某个单元格的命令和文件级错误省略行列。

### 预览、输出及边界

输入须为普通文件，最多 1 MiB，每行最多 4096 字节，最多 128 列，至少一条数据。先校验当前拍号和列值，再由 `Product::append` 形成显式 reset、valid、opcode、a、b 语句。需要补拍时在该语句前加 `idle=N`。每条都是确定值，独立调用 `scenario::compile` 后顺序拼接，避免把稀疏拍号展开成巨大的源文本。总拍数由末拍号加一限定为 65536 以内。最大输出为 8519680 字节。

预览按物理数据行列出 line、clock、补拍数 idle、标准化信号和最后一拍的 memh。预览及输出均等全表成功后才交付。输出沿用 S03 的 `{reset,valid,opcode,a,b}`，每拍一行固定宽度小写十六进制，字段之间不补位，结尾 LF。普通导入成功写文件后只打印 cycles 和 width。参考场景为 `examples/vectors/alu.stim`。

`publish` 在目标目录独占创建临时文件，核对写入长度和关闭状态，用硬链接将完整内容发布到尚不存在的目标路径，再清理临时名。已有文件包括源文件同名都不会覆盖。目录不支持硬链接时返回 I/O 错误。清理失败会报告遗留路径。此机制不提供断电持久性保证。

## S09 算术边界模板

### 接口与语义

```sh
svut vectors arithmetic --width 8 --op add -o add.memh
svut vectors arithmetic --width 8 --op shift --shift-width 3 --opcode 1 --preview
svut vectors arithmetic --width 8 --op div --preview
```

`--op all|add|shift|div` 选择分组，默认 all。每个可表示的用例生成一个复位未断言、valid=1 的输入拍。`--opcode 0|1` 是本次调用所有行的 DUT 操作码，默认 0。S03 仅保留一个操作码位。all 适合枚举输入边界，实际使用多种 DUT 运算时应分组调用并按 DUT 规格指定操作码。类别标签只在标准输出，不写入 memh。

### 模板生成

调用 S01 的 `scenario::pattern` 获取全 1、补码最小值和最大值。设 M=2^W−1，S=2^(W−1)。以下为按顺序生成的输入位串。

|分组与标签|a|b|边界及限制|
|---|---|---|---|
|add / carry|M|1|无符号进位|
|add / overflow_positive|S−1|1|最大正数加一。W=1 无有符号正一，明确跳过|
|add / overflow_negative|S|M|补码最小值加负一|
|shift / shift_0、shift_W-1、shift_W、shift_W+1|S 按位或 1|0、W−1、W、W+1|高低端均置位，以便观察移位。只生成可编码计数|
|div / divide_by_zero|1|0|除数为零，结果与异常由设计规格决定|
|div / min_div_minus_one|S|M|最小负数除以负一，溢出处理由设计规格决定|

移位量字段宽 B 由 `--shift-width` 指定，默认 W，范围 1 至 W。用 256 位位串右移 B 检查高位，避免计算主机的 2^256。不能表示时打印 SKIP、标签、count、shift_width 和原因，不截断、不取余、不占用拍号。W=1 下 0 和 W−1 的标签都保留。不同目的相同位串也保留各自拍号。

### 兼容性和失败策略

每个合法用例与 S06 共用 `Product::append`、`scenario::compile` 和独占发布逻辑。预览和写文件均列出 case、clock、操作数及打包字。除法组打印 `NOTE division_expected=spec-defined`，没有虚构的商、余数或异常位。非法位宽、分组或操作码导致整次失败。示例 `examples/vectors/add8.memh` 供 W=8 加法回放。未修改 Python 或 SV 模板、Qt、主入口、构建配置和既有场景编译器。
