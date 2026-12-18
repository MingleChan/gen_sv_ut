# 兼容规则与验收

## Linux x86_64

用户确认执行机为 CentOS 7、glibc 2.17、GLIBCXX 最高 3.4.19，工程文件系统和 EDA 环境可用。沿用 x86_64 架构假设。参考 CentOS 7.9.2009 的 libstdc++-4.8.5-44.el7，另设 CXXABI_1.3.7 上限。不要替换执行机系统库，不要求安装新编译器。

以现有的 GNU 工具链为例，在仓库根目录执行下列命令。第一步应使用面向 EL7 的编译器环境，最后一步应在干净目标系统验证。tools/probes/el7.cpp 只覆盖路径、字符串、线程、span 和 ranges。

```bash
g++ -std=c++20 -O2 -pthread -march=x86-64 tools/probes/el7.cpp -o ./svut-el7-probe
bash tools/check-el7-abi.sh ./svut-el7-probe
./svut-el7-probe '目录/../示例.sv'
```

期望标准输出为 `示例.sv`。通过同一流程检查后续产物。检查器接受一个或多个 ELF 文件，检查架构、类型、加载器、DT_RELR 和三个版本族的导入需求。符号定义不计入导入。版本超限或文件无效时返回 1，缺工具或参数时返回 2。对发布包内所有 ELF 执行检查，包括库和 Qt 插件。分发到目标机后再验证动态加载、运行行为、系统调用及指令集。静态检查无法证明环境完整。

## Windows x64

使用 MSVC C++20 和匹配的 Qt 6 Widgets，便携包包含允许分发的运行库、平台插件和许可证。干净 Windows 用户环境验证 GUI 入口、标准流、中文和空格路径、文件占用与回滚、进程取消和退出码。

## 与 Python 的行为对照

- 固定参考提交 e9dca223ba43a3870f363ed47e0001f1d2e29a23。保留原有 tests、benchmarks、examples 以及用户模板接口。Python 直接导入模块的单测用于参考实现，原生实现另加进程级对照，不能仅用旧单测判定新程序合格。
- 同一输入生成到不同目录，比较文件集合、内容、退出码、诊断与端口顺序。仅对已知生成时间和输入根路径做受控归一化。比较 .ut-state.json 时按实际未归一化生成内容独立校验 SHA-256，用户块合并后记录的基准仍为未合并的生成版本。
- 无变化重复更新不得改写文件或时间戳。--dry-run 不得创建输出。检查 --force 与 --update 互斥，冲突、路径越界、符号链接和写入失败都不能破坏原件。保留 USER_CODE_BEGIN/END 和 ut_gui_config.json，验证从旧工程读取和保存后再打开。
- 样例包含 increment、pipe、demo_alu 和 bus。测试宏、include、顶层歧义、类型和数组。使用 pyslang 静态检查、Icarus 固定延迟比对和模拟进程回归，真实 UVS 在授权执行机另验。
- 原生性能对照须使用同硬件、同一工作负载和相同的计时边界。分别记录新进程耗时、重复调用、无变化更新及峰值 RSS。不能将 Python tracemalloc 的数值与原生进程 RSS 直接比较。
