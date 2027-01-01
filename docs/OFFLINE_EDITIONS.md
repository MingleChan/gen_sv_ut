# SVUT Studio 离线交付

## 工程师拿到包后

按操作系统和仿真器选择包。两版共享端口识别、事务编排、定向补测、自动生成和 RM 检查。Windows 用 x64 包，Linux 用 x86_64 的 EL7 包。在可写目录完整解压，保留 bin、lib、plugins 和 share 等目录的相对位置。不要把两个包解压到同一目录。先看 `bin/svut edition`（Windows 用 `.\bin\svut.exe edition`），再核对 `dependencies.json` 中的 edition 和 protocol_tools。

| 版本 | 现场协议仿真所需工具 | 输出范围 |
|---|---|---|
| OPEN，默认开发版 | Verilator 5.054、同版 verilator_coverage、make、C++20 工具链，严格模式另用 Icarus Verilog 12 的 iverilog、vvp | RM、SVA 触发、功能点、四态复查和可核验的 DUT 原生覆盖 |
| UVS，包名含 `-uvs-` | 已获许可的 uvs 与 uvd，及厂商运行环境。加载厂商环境后确认这两个程序在 PATH 中 | RM、SVA 触发和功能点，UVD 波形和代码覆盖库入口 |

只生成环境时两版均不需要仿真器。离线协议向导和原生命令行无需 Python、pip、在线账号或下载器。UVS 版协议流程直接调用厂商程序，不调用 Make、Bash、Verilator、Icarus 或 C++ 编译器。厂商程序本身的许可、操作系统支持和依赖由现场提供。请只运行可信的本地 RTL 和检查器。

1. 双击 `bin/svut-studio` 或 `bin\svut-studio.exe`。UVS 版默认打开协议向导，OPEN 版选「工程 → 协议激励快速配置」。也可直接用 `svut-studio --protocol`。点「环境检查」核对编译版本与本机工具路径。
2. 选包内 `examples/rtl/rv_slice.v`、`examples/rm/rv_slice.sv`，指定新的输出目录，确认 Ready/Valid 端口，点「仅生成环境」。核对生成的 `tb.sv`、`coverage.svh` 和 `protocol.json`。仅生成不会产生通过报告。
3. 点「生成并仿真」。UVS 版在 `uvs.json` 中列出计划，在 `session/manifest.json` 中保存本次展开的参数。核对 `session/compile.log`、`session/runtime.log` 和 `session/result.json`。失败先看 `failure.json`。每次运行新建目录，不复用上一次的可执行程序。
4. 在「UVD 波形」核对 `wave.usdb` 和对应的 .ddb，在「UVD 代码覆盖」核对 `uvs.cdb`。缺少数据库时检查本次编译、仿真参数和厂商版本。
5. 留着原结果，在副本中改坏一处被 RM 检查的数据路径，保持 RM 不变，再按当前 RTL 复测。确认首错和编译输入摘要。恢复 RTL 并复测，在同一版本上对未命中的适用点生成补测。保留正例、故障和恢复三份记录。

Linux 示例在解压目录执行，换用现场程序的绝对路径。Windows 把 `./bin/svut` 换成 `.\bin\svut.exe`，给 `--uvs` 传入实际的 .exe 路径。两个版本会拒绝对方的协议仿真参数。

```bash
./bin/svut protocol generate examples/rtl/rv_slice.v examples/rm/rv_slice.sv /tmp/rv-preview
./bin/svut protocol run examples/rtl/rv_slice.v examples/rm/rv_slice.sv /tmp/rv-uvs \
  --execute --strict --uvs /opt/eda/bin/uvs
```

UVS 参数沿用本项目 `native/templates/sim/Makefile.tpl` 中的约定。编译需要 `-ddb -usdbon -cov ... -covdir uvs.cdb -o uvsim`，Windows 输出 uvsim.exe。运行开启 `-usdb=all +usdbfile=wave.usdb`。查看器使用 `uvd -d <设计.ddb> -u wave.usdb` 和 `uvd -ucdb uvs.cdb`。首次部署须用现场版本实测这四步，并试验关闭断言、故障 RTL 和重新编译。没有厂商环境时可做生成和故障拦截测试，不能据此确认厂商兼容性。

**结果口径**　UVS 的 `--strict` 要求全部适用的协议点命中。四态探针须在同一次仿真中识别实际的 X 值。只有 RM_PASS、缺少计数、没有断言激活、检查字段未执行或仿真失败都不能通过严格检查。`report.json` 中 `UVS_PROTOCOL_ONLY` 与 `UVS_LOG_ONLY` 表示仅有协议日志证据。`strict_pass` 和 `formal_signoff` 保持 false，`code_coverage` 为 `UVD_REVIEW_REQUIRED`。UVD 中的语句、条件、翻转和状态机覆盖要单独复核。OPEN 的四态复查和代码覆盖数据不会代入 UVS 报告。

**使用边界**　`--workbench` 保留旧工程工作台，其中旧工程 Makefile 仍可能要求 GNU Make、shell 和其他工具。只有 UVS/UVD 时请从协议向导开始。已删除外部 AI 服务连接、密钥输入、上传审批和远程发送。工程诊断、草稿和覆盖建议仍在本地工作，已有工程和用户文件保留。

## 现场系统基线

- Windows 10/11 x64 使用 MSVC 版。包内包含所需 Qt DLL、平台插件和匹配的 VC143 x64 运行库，保留 Windows 系统 DLL。不要混用 MinGW DLL。
- Linux x86_64 最低目标为 CentOS 7，系统提供 glibc 2.17、libstdc++ 等基础运行库。GUI 需可用的 X11、字体、fontconfig、FreeType、libpng、基础 libxcb 和 XKB 环境。随包带 Qt、xcb 平台插件和六个 XCB 辅助库。不覆盖系统 glibc。先执行 `bash verify-el7.sh`，有桌面时再执行 `bash verify-el7.sh --gui`。在最小化无桌面系统可用原生 CLI。缺少图形基座时，请在交付前通过单位的离线系统镜像补齐。
- 若 EDA 修改了 Qt 环境或动态库搜索路径，在独立终端验证包的 GUI，再加载必要的 EDA 路径和许可。不要将本应用的库目录写到全局环境中。

## 构建与打包人员

以下操作在独立构建机执行。现场不需要安装 SDK 或运行构建脚本。准备 Python 3.12、CMake 3.23 以上和对应目标的离线工具链。发布脚本只读取本地 Qt 原始源码压缩包，按固定 SHA256 校验，连同许可证交付。构建脚本不会下载缺失的文件。CI 的环境准备与现场交付相互独立。

| 目标 | CMake 预设 | 打包依赖 |
|---|---|---|
| Windows x64 | windows-x64-open、windows-x64-uvs | VS 2022、Windows SDK、Qt 6.8.3 MSVC x64、VC143 CRT、pefile |
| CentOS 7 x86_64 | el7-open、el7-uvs | EL7 构建机、devtoolset-10、Ninja、Qt 6.5.3、EL7 XCB 库及许可、patchelf、binutils、X11 或 Xvfb |
| 现代 Linux 本机开发 | linux-x64-open、linux-x64-uvs | C++20、Ninja、Qt 6 开发包。该产物仅供本机测试 |

只编译应用可用 `cmake --preset el7-uvs -DCMAKE_PREFIX_PATH=/opt/qt-6.5.3` 和 `cmake --build --preset el7-uvs`。其余目标换用表中同名配置和构建预设。预设只编译 CLI 和 Studio，打包时用以下命令。将示例中的 uvs 换为 open 可构建开源版。

```powershell
py -3.12 tools/build_native.py msvc --edition uvs --qt D:\sdk\6.8.3\msvc2022_64 --qt-source D:\sdk\qtbase-everywhere-src-6.8.3.tar.xz
```

```bash
python3.12 tools/build_native.py centos7 --edition uvs --qt /opt/qt-6.5.3 \
  --runtime /usr --qt-source /data/deps/qtbase-everywhere-src-6.5.3.tar.xz
```

- 同一命令加 `--check` 预检。详细离线清单见源码树中的 `docs/NATIVE_QUICKSTART.md`。构建和回归机可以保留开源仿真器。离线构建的 wheel 可从单位介质用 `pip install --no-index --find-links` 安装。
- 脚本运行 CTest、安装、检查依赖、打包并解压试运行。输出在 `.work/native/msvc/` 或 `.work/native/centos7/` 下的 `dist/`（OPEN）和 `uvs/dist/`（UVS）。核对压缩包及同名 .sha256，随附对应版本的 Qt 源码和许可。按版本分别收集 Linux 与 Windows 包及其 SHA256SUMS，运行 `python tools/verify_native_archives.py 目录`，混用版本会失败。
- EL7 打包逐个检查 ELF，拒绝非 x86_64、超出 GLIBC_2.17、GLIBCXX_3.4.19、CXXABI_1.3.7 的导入及不兼容的加载器。Windows 打包检查 PE 位数和 DLL 依赖。缺少匹配的目标工具链时不能把现代 Linux 编译结果作为 EL7 包交付。
- 在与生产机一致且断网的 Windows 和 CentOS 7 环境解压复测，保存版本、系统信息、生成结果和 UVD 波形、代码覆盖复核记录。供应商工具和许可证不在包内。
