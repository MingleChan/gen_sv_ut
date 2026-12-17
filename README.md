# gen_sv_ut 快速上手：从 RTL 到自动化验证

以 [demo_alu.sv](https://github.com/MingleChan/gen_sv_ut/blob/e40ddbc77c6374dfffefb046564e5cea2b2abf10/examples/demo_alu.sv) 为例，把两拍流水线的接口规格写成一套自动检查。先看参考模型如何算出期望值，再跟着工作台配置输入、运行用例，最后从一条进位错误回到对应的输入。

**[下载 MP4](https://github.com/MingleChan/gen_sv_ut/raw/video-guide/gen_sv_ut_guide.mp4)** · [讲稿与示例代码](gen_sv_ut_guide_script.md) · [中文字幕](gen_sv_ut_guide.srt) · [对应版本使用手册](https://github.com/MingleChan/gen_sv_ut/blob/e40ddbc77c6374dfffefb046564e5cea2b2abf10/WIKI.md)

片长 10 分 44 秒，1920 × 1080，30 fps，H.264 / AAC。画面已含中文字幕，支持 MP4 章节的播放器可以直接跳转。

## 章节索引

| 起点 | 章节 | 内容 |
| --- | --- | --- |
| 00:00 | 01　从 RTL 开始 | 认识两拍流水线的输入与输出 |
| 00:47 | 02　自动检查原理 | 从输入快照到计分板比对 |
| 01:37 | 03　生成与打开工程 | 生成工程、核对端口、选择激励信号 |
| 03:00 | 04　配置协议时序 | 设置输入拍数、输出延迟和采样条件 |
| 04:50 | 05　激励与测试用例 | 配置随机范围，创建 alu_mix |
| 05:54 | 06　编写参考模型 | 计算期望结果，打开字段检查 |
| 07:33 | 07　仿真与批量回归 | 调试单个用例，按种子并行回归，查看总覆盖率 |
| 08:42 | 08　定位与复现 | 核对字段统计，定位进位差异，复现失败 |
| 09:44 | 09　维护已有工程 | 预览接口变化，更新并复跑回归 |

## 演示范围

工程和 GUI 截图来自 `refactor/performance` 的 `e40ddbc`。示例工程通过了 SystemVerilog 静态检查。录制环境没有运行 UVS 或 UVD，回归结果、覆盖率和故障日志使用示例数据。视频沿用了原教程的部分普通话旁白和原理图。
