# gen_sv_ut 原生版 Linux 执行机检查清单

基于 refactor/performance 的 e9dca22。此表用于 C++20 与 Qt 6 Widgets 方案的部署准备。执行机基线为 CentOS 7 x86_64、glibc 2.17、GLIBCXX 最高 3.4.19。文件系统和 EDA 环境已由用户确认。原生包尚未发布，以下容量为估计值。

## 一、在目标账户和实际作业环境预检

填写现有输出父目录。仿真任务应在计算节点加载厂商环境后运行检查。只检查要用的模式。

```bash
bash tools/check-linux.sh cli .
bash tools/check-linux.sh gui .
bash tools/check-linux.sh sim .
# 拿到发布包后可以附加 ELF 路径，all 表示本次会话也需要 GUI
bash tools/check-linux.sh all . ./gen_sv_ut
```

将 tools/check-linux.sh 与 tools/check-el7-abi.sh 放在同一目录。检查器需要 Bash，传入 ELF 时建议提供 GNU readelf，以检查 [EL7 版本上限](COMPATIBILITY.md)。脚本不会启动传入的 ELF、生成工程、调用 UVS 或申请许可证。退出码 0 表示未发现所查阻塞项，1 表示存在阻塞项，2 表示参数错误。CHECK 项需要复核。静态检查仅列出指定 ELF 的直接依赖和版本信息，不能证明完整发布包可运行。

## 二、所有模式

- [ ] 记录发行版、架构、内核、glibc 版本和作业资源限制。在 EL7 上验收，保留系统运行库。
- [ ] 确认可读 RTL、include 和外部模板。程序可执行，安装目录允许执行。输出目录可写、可进入，空间与配额允许同时保留原件、暂存和备份。确认 UTF-8 和中文路径。
- [ ] 对 NFS 等共享目录，用临时工程验证重命名、文件变更检测和恢复。避免多进程同时更新同一工程。
- [ ] Windows 生成后转移至 Linux 时，核对 rtl/rtl.f 中 DUT 与 +incdir+ 的绝对路径、文件名大小写和空格。
- [ ] 容量规划可先按 CLI 2 vCPU / 2 GiB、桌面 4 vCPU / 8 GiB 试配。仿真另计，依据实测单作业峰值、并行数、波形与覆盖率调整。

## 三、按需检查

- [ ] 无桌面 CLI 需要在无显示服务、无 Qt 图形依赖的环境单独启动。拟通过独立 CLI 和按需启动的 GUI 组件实现。仅跳过 QApplication 初始化无法消除 ELF 直接链接的 QtWidgets 依赖。
- [ ] GUI 必须有可连接的 X11 或 Wayland 会话。X11 检查 Qt xcb 插件及 XCB、xkbcommon 等依赖，Wayland 检查匹配的插件。验证中文字体、输入法、剪贴板和缩放。分别在加载 EDA 环境前后启动，排除 LD_LIBRARY_PATH、QT_PLUGIN_PATH 等冲突。
- [ ] 现有 Makefile 需要 GNU Make、Shell 和基础命令。快速编译缓存、回归与报告仍会调用 uvs_tools.py，默认使用 python3。当前 Python 生成器要求 Python 3.12+，工作台还需 Tk。原生化目标是消除生产 Python 依赖。
- [ ] 按厂商支持矩阵核对 UVS、编译链接工具、许可证和并发数。sim 目录所在挂载点允许执行 uvsim。UVD 用于波形和覆盖率查看。用代表性 DUT 在获授权的环境完成一次编译、仿真和日志判定。

## 四、收到可信发布包后验收

- [ ] 在最老目标机检查 CLI、GUI、随附共享库及 Qt 平台插件，逐项排查缺库、GLIBC、GLIBCXX 和 CXXABI 不匹配。不要替换目标机系统 glibc。
- [ ] 在解压根目录使用干净临时工程，执行下列原生版目标命令。确认第二次预览没有写文件，手写 RM 内容及文件时间戳得到保留。
- [ ] GUI 打开临时工程，编辑并保存，再次打开，检查同步、中文输入和差异预览。无桌面机器跳过此项。

```bash
env -u DISPLAY -u WAYLAND_DISPLAY ./gen_sv_ut --help
./gen_sv_ut -f examples/demo_alu.sv -o ut_probe
./gen_sv_ut -f examples/demo_alu.sv -o ut_probe --update --dry-run
./gen_sv_ut --gui -o ut_probe
```

示例假设 examples/demo_alu.sv 已从仓库复制到当前目录下的 examples/，且 ut_probe 尚不存在。部署参考 [Qt Linux 平台](https://doc.qt.io/qt-6/linux.html) 和 [Qt X11 依赖](https://doc.qt.io/qt-6/linux-requirements.html)。
