# 原生迁移进度

**P2 已完成，停在 P3 之前。建议下一轮切换到 High。** 工作分支 refactor/native，参考提交 e9dca22。尚未切换生产入口或改动测试、模板、示例。原生 CLI 预览版仅支持帮助和版本查询。

## 验证记录

| 检查 | 结果 |
|---|---|
| 旧版 Python 测试 | Debian 13 x86_64、Python 3.12.14、pyslang 12.2.0、Tk 9 和 Xvfb 下 68 项通过，无跳过 |
| 模拟 UVS 回归 | tests/regress.sh 通过，包含预期失败场景 |
| 固定延迟 | Icarus 12，延迟 2 拍，10,000 次比对通过 |
| Debian 13 默认 g++ 14.2 编译探针 | 需要 GLIBC_2.34、GLIBCXX_3.4.32、CXXABI_1.3.9，检查器拒绝，CentOS 7.9 容器实测无法加载 |
| EL7 devtoolset-10 的 g++ 10.2.1 编译同一探针 | 最高导入 GLIBC_2.14、GLIBCXX_3.4.11、CXXABI_1.3.5，静态检查通过，独立 CentOS 7.9 容器成功输出示例.sv |
| 仍待验收 | 原生产品、Qt 6 和插件、Windows、实际执行机内核、真实 UVS/UVD 与许可 |

运行基线的命令如下，依赖仅用于开发和验证。

```bash
UT_TEST_TK=1 xvfb-run -a -s "-screen 0 1600x1000x24" python3 -m unittest discover -s tests -v
bash tests/regress.sh
python3 benchmarks/fixed.py -n 10000
```

EL7 构建参考为 quay.io/pypa/manylinux2014_x86_64@sha256:87d00d62fe5a878c2ac82a1b6dd025b930ff665db6204298eff11f5d13cd0c35，编译器路径 /opt/rh/devtoolset-10/root/usr/bin/g++。云端 Docker 的 vfs 存储驱动逐层复制会超出磁盘容量，本次使用同一镜像合并后的文件系统 svut-p0-el7:local，需显式设置编译器 PATH。独立运行镜像为 quay.io/centos/centos@sha256:e4ca2ed0202e76be184e75fb26d14bf974193579039d5573fb2348664deef76e。两个容器共享宿主机内核。详见 [复测命令](COMPATIBILITY.md)。

## P1 构建与模型

[构建说明](NATIVE_BUILD.md)。使用 CMake 3.31.6 和 Ninja，Debian 13 GCC 14.2 与 EL7 GCC 10.2.1 各通过 4 项 CTest。对照 3 个参数、128 个端口，共 876 行。干净的 CentOS 7.9 容器通过 CLI 和模型探针启动验证。CLI 导入最高 GLIBC_2.2.5、GLIBCXX_3.4.9，模型探针最高 GLIBC_2.14、GLIBCXX_3.4.11、CXXABI_1.3.5。

Qt 6.8.2 在 Debian 13 的 Xvfb/xcb 环境通过窗口试验，但该发行版 QtCore 超过 EL7 上限。EL7 的 Qt 专用构建和桌面验收仍待完成。Windows x64 已有构建配置，尚未在 Windows 上执行。新增 CI 尚未远端运行。

## P2 原生解析器

入口为 `native/core/parser.hpp` 的 `svut::preprocess` 和 `svut::parse_file`。返回值分别为预处理文本和完整 DutInfo。每次调用独立建立宏表。ParseOptions 的 warn 回调接收含 [WARN] 前缀、不含末尾换行的警告。调用者需显式设置回调以展示警告。解析失败抛出 ParseError。核心不依赖 Python、Qt 或第三方解析库。

- 对照 Python 参考实现的 59 个场景逐个比较预处理文本、完整 DUT 字段、退出码和诊断。118 次比较全部一致，含 21 项预期解析失败与一个 10,000 数据端口用例。
- Debian 13 Release、Debian 13 ASan/UBSan、EL7 Release 均通过 6 项 CTest。EL7 解析探针最高导入 GLIBC_2.14、GLIBCXX_3.4.18、CXXABI_1.3.5。独立 CentOS 7.9 容器成功解析 4 个仓库示例及 10,002 个总端口的合成输入。
- parser_edges 单独验证有意修正的行为。属性扫描跳过字符串及 @(*)，避免跨模块误删。缺失 endmodule 时不会借用下一个模块的结束符。缺失文件与目录输入返回可读错误。
- 维持当前工具的轻量 SV 子集。仅展开同一预处理文本中无参数、无外部端口的简单 interface.modport。保留 64 层 include 上限，原生宏展开另设 256 层嵌套保护。未支持完整 SystemVerilog 语义展开。
- 本机临时计时使用 Python 3.12.14 与 GCC 14.2 Release，按 benchmarks/generate.py 构造 32 位交替输入输出，加 clk 和 rst_n。仅调用各自 parse_file，含读取与预处理，各预热一次，11 次取中位数。100、1,000、10,000 个数据端口分别为 Python 0.754、8.662、86.521 ms 和原生 0.066、0.833、10.457 ms。未计进程启动、渲染和工程写入，数据不代表完整生成性能。

## 下一步

P3 使用 High。先接入 ParseOptions 与 CLI 参数，再迁移 core/generator.py、core/template.py 和 TODO 收集。保持模板路径、用户模板覆盖及嵌套指令，验证生成内容与 SV 静态检查。P4 实现写入保护之前，原生入口不能静默覆盖现有工程。进入 P4 前按 [迁移计划](MIGRATION_PLAN.md) 暂停交接。
