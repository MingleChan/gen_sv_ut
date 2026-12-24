# gen_sv_ut & SVUT Studio v4 快速上手：从 RTL 到自动化验证

以 [demo_alu.sv](https://github.com/MingleChan/gen_sv_ut/blob/native_fine_gui/examples/demo_alu.sv) 为例，完整演示原生 C++20 / Qt 6 `gen_sv_ut` 与 **SVUT Studio v4** 的模块级自动化验证流程：从工程生成与免审阅直写 `rtl.f` / `sim/Makefile`，到独立输入采样条件、参考模型与统一差异回写，再到直调 `sim/Makefile` 批量回归、只看差异过滤、内置日志查看器与采样拍闭环定位。

**[下载 MP4](https://github.com/MingleChan/gen_sv_ut/raw/video-guide/gen_sv_ut_guide.mp4)** · [讲稿与示例代码](gen_sv_ut_guide_script.md) · [中文字幕](gen_sv_ut_guide.srt) · [对应版本使用手册](https://github.com/MingleChan/gen_sv_ut/blob/native_fine_gui/WIKI.md)

片长 10 分 27 秒，1920 × 1080，30 fps，H.264 / AAC。画面已含中文字幕，支持 MP4 章节的播放器可以直接跳转。

## 章节索引

| 起点 | 章节 | 内容 |
| --- | --- | --- |
| 00:00 | 01　从 RTL 到原生 SVUT Studio v4 | demo_alu.sv 两拍流水线规格与 C++20 / Qt 6 原生架构 |
| 01:02 | 02　自动检查原理 | 驱动、采样包首、参考模型期望与计分板逐字段比对 |
| 01:56 | 03　生成、打开与工程直写 | gen_sv_ut CLI、工程概览、DUT 端口与左下角免审阅直写 rtl.f / Makefile |
| 03:19 | 04　配置协议与时序 | 独立输入采样条件、紧凑指令卡片、ALU 两拍流水线与多拍分次输出 |
| 04:46 | 05　随机激励与测试用例 | 操作数全位宽随机、valid_i 权重分布与 tc_alu_mix 自定义覆盖 |
| 05:40 | 06　编写参考模型与自动回写审阅 | RM 编辑器与自动补全、字段检查开关、草稿保存与自动统一差异回写 |
| 07:02 | 07　仿真与批量回归 | 草稿回写门禁、直调 sim/Makefile、仅编译/启动仿真、批量回归与实时输出筛选 |
| 08:04 | 08　故障诊断、日志直开与波形复现 | 字段统计核对、只看差异、内置日志查看器、采样拍证据、波形与回归历史 |
| 09:20 | 09　效率工具与工程增量更新 | Ctrl+K 命令面板、? 快捷键、深浅主题与 --update --dry-run 增量更新 |

## 演示范围

- 工程与全部 GUI 截图均采集自 `native_fine_gui` 分支提交 `397cff3` 的原生 C++20 / Qt 6 `gen_sv_ut` 与 **SVUT Studio v4**。
- 录制环境未安装商业仿真器 UVS / UVD；单次仿真、批量回归及 Seed 102 `carry_o` 进位不匹配故障日志使用与真实 `SVUT_RUN_V1` / `SVUT_FAIL_V1` / `[SCB MISMATCH]` 格式一致的示例输出，用于完整展示工作台的运行、诊断与复现流程。
