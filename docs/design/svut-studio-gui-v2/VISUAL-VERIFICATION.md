# V2 原稿复刻验收

视觉基准固定为本目录 (设计输入 `0ac4662) 的 PNG，原生基线为 `8c203ce`。图片中用于讲解的历史、运行状态、按钮是否可用、项目名和配置值不是产品默认数据。产品显示真实工程和当前权限；不把 PNG、示例日志或颜色示例当作实际状态。

## 重拍真实应用

在启用了 Qt GUI 和测试的既有构建目录执行：

```bash
cmake --build build --target visual_fixture
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1 \
  ./build/visual_fixture ./build/gen_sv_ut examples/demo_alu.sv actual
```

在 Qt offscreen 默认屏幕不足 1320 × 780 的环境，用相应 Qt 版本的测试配置设置 1320 × 780、96 dpi、DPR 1，再运行同一命令。测试驱动真实工作台，临时生成公开 ALU 示例、加一条长输入并载入可重复的草稿，同时保存程序窗口截图和命名控件的几何。窄版截图使用同一工程的 800 × 560 和指定长信号筛选。草稿不会保存到用户工程；不要求 UVS/UVD。另见自动化 `config_visual`、`studio_layout`、`review`、`case_form`、`simulation_gui` 覆盖的实际交互。

```bash
python3 tools/compare_v2_screens.py \
  docs/design/svut-studio-gui-v2/png actual diff \
  --regions-json docs/design/svut-studio-gui-v2/visual-regions.json \
  --pair 01-overview --pair 02-ports --pair 03-narrow --pair 04-conditions \
  --pair 07-range:07-stimulus --pair 10-case-rm --pair 19-history \
  --pair 24-parameters --pair 25-start
```

比较不对图做平移、拉伸或缩放。几何、关键边界、控件层级和状态分别核对。像素差异可定位残余问题，但数据、字体渲染或状态不同的区域不据此宣称逐像素相等。原稿 P20–22、P26–28 是独立的流程及迁移状态，不以假结果代替尚未开放的生产写入。

## V2.1 最终验收入口

V2.1 执行与证据以 [逐阶段验收报告](SVUT-Studio-v2.1-verification.md)
为准；遇到冲突时不按过时草图覆盖 V2.1 规则。常规 visual fixture
增加真实非模态回写页抓图。另用 `v21_workflows` 的 `final-tour` 路径
逐一鼠标命中九个页面，实际点击 DUT、指令、激励、用例行，留下各页
原 PNG，而非草图。其他工作流覆盖数据保护、运行前/首行/失败和历史证据。

```sh
cmake --build build-v21 --target v21_workflows visual_fixture
# 配置本文报告所示的 Qt offscreen 屏幕，或在真实桌面完全露出窗口。
SVUT_V21_STAGE=final-tour SVUT_TEST_SHA="$(git rev-parse --short HEAD)" \
  build-v21/v21_workflows build-v21/gen_sv_ut examples/demo_alu.sv actual-v21-pages
```

命名含 Qt 平台、实际窗口尺寸和 DPR；完整截图是 Linux Qt 6.8.2
offscreen 中文字体输出。窄窗、125%/150%、深浅和模拟 EDA 的证据不
替代 Windows、CentOS 7 X11 或真实 UVS/UVD 的现场验收。
