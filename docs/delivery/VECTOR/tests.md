# VECTOR 测试记录

测试环境为 Linux x86_64、GCC 14.2.0、Python 3.12.14、Icarus Verilog 12.0、vvp 12.0。项目基线 `05fe9f5`，开始实施时为 `implementation/ut-roadmap` 的 `57399ea`。测试通过临时 main 直接调用 `svut::vectors_cli`，静态链接集成方提供的 `/tmp/build/libsvut_core.a`。手写场景参照独立调用 `/tmp/build/svut scenario`。

以下为可复跑的命令。实测临时目录是 `/tmp/vectors-check.UDfSWb`，重跑请新建目录以免与已有输出重名。S06 和 S09 后续命令共用这组变量。

```sh
cd /workspace/gen_sv_ut
source /tmp/svenv
d=$(mktemp -d /tmp/vectors-check.XXXXXX)
p=$(mktemp -d)
cat > "$d/main.cpp" <<'CPP'
#include "core/vectors.hpp"
int main(int argc,char** argv) {
    return svut::vectors_cli({argv+1,argv+argc});
}
CPP
g++ -std=c++20 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror -O2 -Inative \
  native/core/vectors.cpp "$d/main.cpp" /tmp/build/libsvut_core.a -pthread -o "$d/svut"
python3 native/tests/vectors_test.py "$d/svut" --scenario-cli /tmp/build/svut S06 S09
g++ -std=c++20 -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -no-pie -Inative \
  native/core/vectors.cpp "$d/main.cpp" /tmp/build/libsvut_core.a -pthread -o "$d/sanitized"
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 \
  python3 native/tests/vectors_test.py "$d/sanitized" --scenario-cli /tmp/build/svut S06 S09
```

普通版编译成功，14 项 OK，2.845 秒。ASan 与 UBSan 版 14 项 OK，8.549 秒，未报告异常。检测插桩只覆盖本次编译的 VECTOR 和临时入口，已有静态库未重新插桩。未运行全量构建或 CTest。

## S06 向量文件导入

回归类 `S06` 共 10 项。单独复跑可将上述脚本最后两个编号改为 S06。

|用例|输入与期望|实测|
|---|---|---|
|test_examples|乱序 CSV 使用列映射，TXT 同名列，W=8、有符号，均须等于手写场景和固定值|三份输出逐字节一致，共 6 拍|
|test_preview_and_clock|BOM、CRLF、引号转义、带逗号备注、乱序、首拍 1 和次拍 3，W=5|物理行 2、3 均标 idle=1，预览不落盘。输出 0000、0bff、0000、1601|
|test_signed_all_widths|遍历 1 至 256 位，校验十进制上下界、全一十六进制、负十六进制、负零及无效拍载荷|768 个打包字与 Python 任意精度整数移位结果一致|
|test_ranges|1、5、8、64、65、127、256 位各 6 类 signed 或 unsigned 越界，含 valid=0|42 例均退出 2，定位第 2 行第 6 列，无输出|
|test_bad_records|短行、空值、长行、重复或过大拍号、控制位错误、非法数据、坏引号、重名或缺失表头|14 种输入分别走预览与写文件，28 次均定位预期行列，无部分预览及输出|
|test_txt_mapping|TXT 注释、空行、制表符、显式格式、别名、缺列、同一列被重复映射|预览为第 4 行 2ff，错误分别指向第 3 行第 6 列和第 1 行第 5 列|
|test_limits_and_output|只提供第 65535 拍，尝试同名、覆盖、父目录缺失、空文件、仅表头、超限行列、超过 1 MiB、NUL|生成 65535 行 00 和末行 09。拒绝 3 个 I/O 反例及 6 个格式反例，既有文件不变|
|test_dense_limit|1037495 字节输入，65536 个连续拍，W=256|输出全部 8519680 字节逐字节通过|
|test_publish_race|两个进程分别以 W=1、256 写同一路径|一个返回 0，一个返回 1，目标完整匹配成功者，无临时名残留|
|test_options|帮助、冲突选项、重映射、错误格式、非法位宽、缺文件|帮助成功，7 个参数反例退出 2，缺文件退出 1|

### 导入和实仿命令

```sh
"$d/svut" vectors import examples/vectors/alu.csv --width 8 --signed a,b \
  --map clock=tick,a=lhs,b=rhs,opcode=op,valid=en,reset=rst -o "$p/import.memh"
"$d/svut" vectors import examples/vectors/alu.txt --width 8 --signed a,b -o "$p/txt.memh"
/tmp/build/svut scenario examples/vectors/alu.stim --width 8 -o "$p/reference.memh"
cmp "$p/reference.memh" "$p/import.memh"
cmp "$p/reference.memh" "$p/txt.memh"
sha256sum "$p"/*.memh
iverilog -g2012 -Wall -s scenario_tb -Pscenario_tb.W=8 -o "$p/alu8.vvp" \
  examples/demo_alu.sv examples/scenarios/scenario_tb.sv
vvp "$p/alu8.vvp" "+MEM=$p/import.memh" +N=6
```

两个 cmp 均退出 0，三份 SHA-256 均为 `315a042b4cb5dd277375a462772d67a8e914712e5c461586e6f04d4bcaac5600`。实测向量与 vvp 输出如下。

```text
40000
2ff01
3807f
00000
27fff
0fe80
PASS W=8 cycles=6 reset=1 valid=3 bubble=2 flushed=0 checked=3
```

另以 `--width 8 --signed a` 验证十进制 128、末列缺失、表头末列重复 a。实测三次返回 2，均无目标文件。

```text
[ERROR] vectors: line 2, column 5: a (a): signed value out of range
[ERROR] vectors: line 2, column 6: missing column
[ERROR] vectors: line 1, column 6: duplicate header a
```

未实测 Windows、禁用硬链接的文件系统、写满磁盘或异常断电。测试覆盖逐拍文件，未导入跨时钟域时间戳。

## S09 算术边界模板

回归类 `S09` 共 4 项。单独复跑可将上述脚本最后两个编号改为 S09。

|用例|输入与期望|实测|
|---|---|---|
|test_all_widths|枚举 1 至 256 位，独立计算进位、正负溢出、移位和除法的输入位串、标签、顺序和拍数|W=1 输出 7 行、跳过 2 项，其余各 9 行。共 2302 行逐字节一致，均提示除法期望由规格决定|
|test_shift_field|W/B 为 1/1、8/3、9/3、16/4、255/8、256/8、256/9，opcode=1|7 组均正确保留可编码计数，跳过项列出原计数及字段宽，不回卷|
|test_groups_and_preview|仅 div 预览和仅 add 写文件，W=8|预览无目标文件。加法结果与固定值、examples/vectors/add8.memh 一致，分组无混入|
|test_reject|非法 W、组名、opcode、B、错误的导入选项、非整数及已有目标|8 个参数反例退出 2，已有目标退出 1 且内容未变|

### 模板预览与加法实仿命令

```sh
"$d/svut" vectors arithmetic --op shift --width 8 --shift-width 3 --preview
"$d/svut" vectors arithmetic --op div --width 8 --preview
for w in 8 256; do
  iverilog -g2012 -Wall -s scenario_tb -Pscenario_tb.W=$w -o "$p/alu$w.vvp" \
    examples/demo_alu.sv examples/scenarios/scenario_tb.sv
  "$d/svut" vectors arithmetic --op add --width "$w" -o "$p/add$w.memh"
  vvp "$p/alu$w.vvp" "+MEM=$p/add$w.memh" +N=3
done
cmp "$p/add8.memh" examples/vectors/add8.memh
```

加法 cmp 返回 0。移位预览保留 28100、28107，除法预览为 20100、280ff。实测摘要如下。

```text
SKIP case=shift_W count=8 shift_width=3 reason=unrepresentable
SKIP case=shift_W+1 count=9 shift_width=3 reason=unrepresentable
NOTE division_expected=spec-defined
PASS W=8 cycles=3 reset=0 valid=3 bubble=0 flushed=0 checked=3
PASS W=256 cycles=3 reset=0 valid=3 bubble=0 flushed=0 checked=3
```

Icarus 实仿使用原始 demo_alu 和 S04 夹具，核对 ADD 的结果和进位。该示例没有独立的 signed overflow 端口，也没有移位或除法操作。后两组仅核对激励编码、预览和拒绝行为。未使用商业仿真器。

主审已用正式 CLI 运行 vectors_contract，覆盖导入及算术边界模板，结果通过。详见 [完整回归](../evidence/batch-regression.log)。
