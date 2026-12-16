# 验收记录

本地使用 Windows、Python 3.14.2、pyslang 12.2.0 和 Icarus 13。生成器只依赖 Python 3.12+ 标准库。CI 使用 3.12，结果以远端执行记录为准。

| 功能 | 检查方法 | 已验证范围 |
|---|---|---|
| CLI、宏、参数、时钟、复位、ANSI 和非 ANSI、数组、模板嵌套 | tests/test_generator.py、tests/test_lint.py | 生成和静态检查，包含无显式时钟的组合逻辑 |
| 端口变化、原文件保护、预览、回滚、备份、迁移 | tests/test_update.py | 验证未变化文件时间戳、保留 RM 修改、冲突拒写、模拟写入失败、旧工程只读 |
| GUI 生成、反向同步、约束和用例管理 | tests/test_gui.py | 双指令、拼包、多输出、回写后静态检查、删除受管用例。另在 Windows 隐藏 Tk 窗口检查了初始化 |
| 完整 SV 工程 | tests/test_lint.py | 3 个带 RM 的例子和 6 个独立 RTL，开启 SVA 绑定，检查声明、引用、类型和展开 |
| 固定延迟与复位 | benchmarks/fixed.py | 提取生成的两拍延迟，运行示例 RTL 并检查输出和异步复位 |
| 编译复用 | tests/test_cache.py | 模拟编译调用，核对重复调用、源码变化、参数变化和不可解析 include |
| 回归、清理、报告 | tests/regress.sh | GNU Make 4.4.1 和模拟 UVS 进程，覆盖五种状态、陈旧日志、保留手写文件及 HTML 生成 |
| UVS、UVD | benchmarks/uvs.py | Windows 本机没有 UVS，尚未实测 |

## 工作台复测

Windows 隐藏窗口执行 `python benchmarks/gui.py`。一次实测中，10,000 个端口按 `data_99` 筛选显示 111 个匹配项耗时 86.4 ms，载入 1,000 行激励耗时 51.2 ms，追加 500 行耗时 24.6 ms，校验 1,500 行耗时 24.7 ms。该基准直接调用筛选和表格逻辑，排除键入防抖、剪贴板对话框和桌面合成耗时，结果随主机变化。

设置 `$env:UT_TEST_TK='1'` 后运行 `python -m unittest discover -s tests`。工作台测试包含互斥条件、相邻拍冲突、参数位宽、检查差异、错误行号、过滤恢复、日志切换、按失败用例及种子重跑、修改 RTL 或 Makefile 后拒绝复用。进程与可执行产物由测试模拟。Windows 本地 21 项测试全部通过。示例 ALU 工程通过带 SVA 绑定的静态编译检查，未运行 UVS。

## 单入口版本复测（a032200）

Windows 同机运行 `python benchmarks/generate.py --sizes 10 100 1000 --runs 5`，旧版通过 `--root` 指向 9f3400d。两版使用同样的显式模块名及输出目录。下表比较整轮重构的累计效果。

| 数据端口数 | 原版中位数 | 本版中位数 | 本版生成 SV 字节数 |
|---:|---:|---:|---:|
| 10 | 61.03 ms | 22.61 ms | 105100 |
| 100 | 93.08 ms | 21.52 ms | 210035 |
| 1000 | 174.34 ms | 51.09 ms | 1293585 |

`test_entry.py` 单独检查仅提供 `-f` 的生成流程、宏分支、显式覆盖和歧义提示。在 Windows 设置 `$env:UT_TEST_TK='1'` 再运行 `python -m unittest discover -s tests` 可包含桌面交互测试。Icarus 的两拍测试完成 100000 次比对，运行对象为示例 RTL 和独立测试台。尚无 UVS 实测数据。

## 生成性能（历史数据，重构版本 54be7a2）

对照版本为 cac 的 9f3400d。生成目标为 32 位输入输出各半，加一个时钟和一个复位。每档同一 Python 进程预热一次，再生成 5 个全新工程取中位数。包含读取、解析、渲染、落盘及 TODO 扫描，排除解释器启动。峰值为单独一轮 tracemalloc 跟踪值，不等于进程总内存。文件缓存、杀毒软件和磁盘会影响测量。首次基线见 [baseline.md](baseline.md)，下表为最后一次成对复测。

| 端口 | 原版 ms | 新版 ms | 加速 | 原版 → 新版峰值 MiB | 原版 → 新版 SV 字节 |
|---:|---:|---:|---:|---:|---:|
| 10 | 68.54 | 28.03 | 2.45× | 0.31 → 0.46 | 117715 → 107480 |
| 100 | 105.38 | 35.15 | 3.00× | 0.67 → 0.75 | 252890 → 212415 |
| 500 | 144.63 | 41.47 | 3.49× | 2.58 → 2.17 | 872240 → 693965 |
| 1000 | 189.03 | 56.59 | 3.34× | 5.13 → 3.93 | 1646490 → 1295965 |
| 5000 | 522.79 | 171.93 | 3.04× | 26.06 → 18.37 | 8025990 → 6263465 |

小工程的峰值上升。5,000 端口时峰值下降约 29.5%，生成 SV 字节下降 22.0%。新增更新保护和 GUI 功能后，仓库源码没有达到原定减行比例。保留原有验证组件、示例注释和用户扩展入口。

## 解析和展开

pyslang 读取文件列表、构建编译对象并取得完整诊断，预热后取 5 次中位数。原版的日志拼接存在类型错误，基准仅在临时生成副本中将 s[i] 换为 s.substr(i,i) 以便比较。该测试不含 UVS 代码生成、优化或链接。

| 端口 | 原版 ms | 新版 ms |
|---:|---:|---:|
| 10 | 24.12 | 23.71 |
| 100 | 35.34 | 33.21 |
| 500 | 86.26 | 68.45 |
| 1000 | 146.79 | 111.19 |

## 运行与复现

Icarus 使用独立测试台检查示例 RTL 和配置的输出延迟。完整类库、约束求解、SVA 和覆盖组的运行行为仍需 UVS 验证。

```sh
python -m unittest discover -s tests
python benchmarks/generate.py --root ../original_cac
python benchmarks/generate.py
python benchmarks/frontend.py --root ../original_cac
python benchmarks/frontend.py
python benchmarks/fixed.py -n 1000000
bash tests/regress.sh
```

Windows 可使用 PowerShell 运行 tests/windows.ps1。可选开发依赖为 pyslang 和 PATH 中的 iverilog、vvp。对照命令中的 ../original_cac 指向旧版的独立检出目录。Linux UVS 主机可运行下列命令，输出目录必须为新目录。

```sh
python3 benchmarks/uvs.py ./uvs_results -n 100000
```

此脚本编译三个示例，检查唯一正式通过标志和匹配笔数，并输出编译秒数及每秒事务数。UVS 最终验收还应覆盖实际项目中的复位边界调度、多 RM 和重叠窗口、用户扩展接口、SVA 失败、无检查字段、零事务、丢失与重复响应、覆盖率和波形。对比实际性能时保持 DUT、激励数、随机种子、波形、覆盖率和日志级别一致。
