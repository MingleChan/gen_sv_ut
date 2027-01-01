# 在 CentOS 7 本机构建 SVUT Studio 和原生 CLI

从 `implementation/ut-delivery-v3` 分支的仓库根目录执行。默认打包 OPEN，加 `--edition uvs` 可打包现场版本，见[离线交付](OFFLINE_EDITIONS.md)。默认目标是 **CentOS 7 x86_64**，可直接在本机编译，不需要 Docker。`el7` 是仓库内部使用的兼容性标识，出现在 CMake 预设、检查脚本和包名里。使用其他系统时见文末。

## 先按用途选入口

| 场景 | 命令或文档 |
| --- | --- |
| 拿到现成的 Windows 和 CentOS 7 包 | 按 [R3 实机验收清单](R3_CHECKLIST.md) 校验和启动。执行机不必安装构建工具 |
| 检查 CentOS 7 构建机缺什么 | 在仓库根目录执行 `bash tools/check-centos7-deps.sh`，无需 sudo 或联网 |
| 已备齐依赖，想编译 CLI 和 Qt | 运行下方的一键命令，离线构建需指定本地 Qt 源码 |
| 查找代码或修改模板 | 见 [native 目录地图](#native-目录地图) |

### 依赖检查与交付验证

1. [依赖清点脚本](../tools/check-centos7-deps.sh) 只读检查架构、glibc、工具链、Python、Qt 源码编译依赖、xcb-cursor 和显示条件。退出码 0 表示所列检查通过，1 表示有缺项，逐条查看 `MISSING`。自备运行库目录可执行 `bash tools/check-centos7-deps.sh /路径/usr`。它按默认的 Qt 源码构建检查，使用现成 Qt 时以实际参数的 `--check` 为准。
2. [构建入口](../tools/build_native.py) 的 `--check` 不下载或编译。使用本地 Qt 源码时请把实际构建用的 `--qt-source`、`--qt` 和 `--runtime` 等选项一并传入。只有预先安装好依赖或已由管理员提供相应环境的机器才能用这个入口。断网且没有 sudo 的执行机直接使用验收清单中的二进制包。
3. 中转机可用 Python 3.9 以上执行 `python3 tools/verify_native_archives.py /下载目录`。目录中需有原名的两份 R3 归档和 SHA256SUMS。此脚本不解压到磁盘、不执行归档内容，检查外部校验值、内部文件及摘要、平台、Qt 版本和必要的程序、插件。应看到两行 OK。校验文件本身要从可信渠道获得。
4. CentOS 7 包内的 `verify-el7.sh` 验证实际运行环境。另可在具备 Python 3.12 和桌面环境的同平台测试机上执行 `python native/tests/package_smoke.py 压缩包路径` 检查解压迁移、工程加载与更新。只对可信包运行。真实 UVS/UVD、Windows 原生操作须另行记录。

## 已有构建环境时

```bash
git status -sb
git rev-parse HEAD
python3.12 tools/build_native.py --qt-source /data/deps/qtbase-everywhere-src-6.5.3.tar.xz --check
python3.12 tools/build_native.py --qt-source /data/deps/qtbase-everywhere-src-6.5.3.tar.xz
```

最后一条就是完整构建命令。默认两路并发。脚本先校验 Qt 源码，再编译 Qt 和应用、运行 CTest、安装到工作目录、打包、检查每个 ELF 的依赖和 ABI、校验压缩包，最后解压到临时目录测试。失败会返回非零退出码。**确认退出码为 0 且末尾打印了 Archive 和 Checksum**，不要仅凭目录中存在压缩包判断成功。

默认产物位于 `.work/native/centos7/dist/`。

| 文件 | 用途 |
| --- | --- |
| `gen_sv_ut-preview-linux-x86_64-el7.tar.gz` | 完整便携包，含 CLI、GUI、Qt 库、插件、示例和许可 |
| 同名文件加 `.sha256` | 在该目录执行 `sha256sum -c *.tar.gz.sha256` 校验 |
| `qtbase-everywhere-src-6.5.3.tar.xz` | 配套的原始 Qt 源码，请保留 |

脚本不会写入系统安装目录、修改 Python 生产入口、推送代码或发布附件。不同构建的时间戳和工具链可能不同，请以本次生成的校验文件为准。

## 首次准备构建机

先确认 `uname -m` 为 `x86_64`，`getconf GNU_LIBC_VERSION` 为 `glibc 2.17`。用普通用户在可写、可执行的目录构建，临时目录也要允许执行。建议为 Qt 编译留出至少 10 GiB 可用空间，内存紧张可用 `-j 1`。使用 UTF-8 终端，先退出可能设置其他 Qt 路径的 EDA 环境。

**系统依赖只准备一次。** CentOS 7 已停止维护，请使用单位批准且验签的 CentOS 7、SCLo 和 EPEL 7 归档源。以下命令供管理员在已配好源的机器上使用。

```bash
sudo yum install devtoolset-10-gcc devtoolset-10-gcc-c++ devtoolset-10-binutils \
  make binutils perl pkgconfig tar xz coreutils zlib-devel \
  fontconfig-devel freetype-devel libpng-devel libxcb-devel \
  libxkbcommon-x11-devel xcb-util-devel xcb-util-image-devel \
  xcb-util-keysyms-devel xcb-util-renderutil-devel xcb-util-wm-devel \
  xcb-util-cursor xcb-util-cursor-devel xkeyboard-config dejavu-sans-fonts \
  xorg-x11-server-Xvfb xorg-x11-xauth
```

- 系统 GCC 4.8 不足以构建本工程。脚本在子进程中启用 `/opt/rh/devtoolset-10/root/usr/bin`，无需改系统 GCC、glibc 或 libstdc++。
- 使用 EPEL 7 的 xcb-util-cursor 0.1.2。打包要读取 `/usr/lib64/libxcb-cursor.so.0` 和 `/usr/share/licenses/xcb-util-cursor-0.1.2/COPYING`。隔离安装时可用 `--runtime /路径/usr` 指定含上述相对路径的目录，编译和运行仍需能找到开发库和系统库。
- 解压测试使用 X11。有桌面或已授权的 X 转发时用现有 DISPLAY。无显示器时确认 `command -v xvfb-run Xvfb xauth` 均有输出。若发行包只有 Xvfb，请另装对应的 xvfb-run 脚本，或在已配置好的虚拟显示会话内构建。中文显示另需中文字体。

**Python 只用于构建、测试和打包。** 准备兼容 glibc 2.17、带 pip、venv、SSL 和 lzma 的独立 Python 3.12，不要替换 CentOS 7 的系统 Python。以下示例把构建工具装进仓库下已忽略的虚拟环境。

```bash
python3.12 -m venv .venv
source .venv/bin/activate
python -m pip install cmake==3.31.6 ninja==1.11.1.4 patchelf==0.17.2.4
python tools/build_native.py --qt-source /data/deps/qtbase-everywhere-src-6.5.3.tar.xz --check
python tools/build_native.py --qt-source /data/deps/qtbase-everywhere-src-6.5.3.tar.xz
```

每次新开终端先激活该环境。预检查不下载、不编译，只检查关键工具、版本、库和路径。最终以实际编译和解压测试为准。

### 内网、已有 Qt 和增量构建

- 离线机器可从匹配平台的 wheel 目录安装上面的三个包，在 `pip install` 后加 `--no-index --find-links /路径/wheels`。另准备 [Qt 官方 qtbase 6.5.3 原始压缩包](https://download.qt.io/archive/qt/6.5/6.5.3/submodules/qtbase-everywhere-src-6.5.3.tar.xz)。使用 `--qt-source` 后脚本从本地读取并按仓库固定的 SHA256 校验。省略时只查找该构建工作目录中的同名文件。缺失时停止并提示补齐，脚本不联网。
- 默认通过 [build-qt-el7.sh](../tools/build-qt-el7.sh) 从源码构建 Qt。已有同环境、相同配置的 Qt 6.5.3 开发树时可传 `--qt`，仍需原始源码提供许可。开发树应包含 include、lib/cmake/Qt6、Widgets、Concurrent、Test、xcb 和 offscreen 插件。不要使用新发行版的预编译 Qt 或仅含运行库的解压包。
- 用 `--work` 改变构建目录。重跑相同命令会复用同一目录，换工具链、Qt 或源代码位置时换一个空目录。不要并发写入同一目录。

```bash
# 离线构建，自动编译 Qt
python tools/build_native.py --qt-source /data/deps/qtbase-everywhere-src-6.5.3.tar.xz \
  --work /data/svut-build -j 2

# 已有 Qt 开发树时使用此命令
python tools/build_native.py --qt /data/sdk/qt-6.5.3 \
  --qt-source /data/deps/qtbase-everywhere-src-6.5.3.tar.xz --work /data/svut-sdk-build
```

## native 目录地图

| 路径 | 职责与排查入口 |
| --- | --- |
| `CMakeLists.txt`、`CMakePresets.json` | 编译目标、工具链和 CTest 注册 |
| `cmake/embed.cmake`、`templates/` | 把模板内嵌到程序，并把默认 Makefile 的仿真命令转换成原生 CLI 调用 |
| `native/cli/main.cpp` | 命令行参数、工程操作、GUI 启动和 uvs 子命令分发 |
| `native/core/` | RTL 解析、模型、模板渲染、工程生成及更新。写入冲突、备份和回滚看 transaction.cpp |
| `native/core/workbench/` | SV 反向解析、用例和 RM 关联、草稿同步、回写计划与应用 |
| `native/gui/` | Qt 窗口、编辑、时序、审阅、仿真面板和失败定位。入口为 main.cpp |
| `native/sim/` | 编译输入识别、缓存、进程控制、回归调度和报告 |
| `native/third_party/` | 内嵌第三方代码和许可 |
| `native/tests/` | 原生测试、Python 对照测试、模拟仿真和 package_smoke.py 解压验证 |
| `tools/` | 一键入口 build_native.py、打包 package_native.py、ABI 审计 check-el7-abi.sh、实机检查 verify-el7.sh |
| `.work/native/centos7/` | qt 为 Qt 构建树，build 为应用构建树，install 为中间安装目录，dist 才是交付目录 |

仓库根目录的 `gen_sv_ut.py`、`core/`、`gui/` 保留 Python 实现。验证原生默认模板时不要指定 `-t templates`。更多细节见 [架构](NATIVE_ARCHITECTURE.md)、[开发与调试](NATIVE_BUILD.md) 和 [底层打包命令](NATIVE_PACKAGING.md)。

## 验收清单

### 1. 构建结果

- [ ] 保存 Git 提交号、工作区状态、构建日志和归档校验值。当前 CentOS 7 配置预期 CTest 24 项全部通过。少于 24 项时检查是否找到 Python 3.12，确认 Qt 和测试已开启。失败详情见 `build/Testing/Temporary/LastTest.log`。
- [ ] 核对每个打包 ELF 都有 `[OK]`，包括平台插件。上限为 GLIBC 2.17、GLIBCXX 3.4.19、CXXABI 1.3.7。若超限，检查是否混入较新系统库，不能通过升级执行机系统库绕过。
- [ ] 归档解压测试覆盖校验清单、迁移路径、生成、无变化更新、工作台加载和 GUI 缺失处理。自动测试中的模拟 UVS 不计入真实 EDA 验收。

### 2. CentOS 7 实机启动与编辑

把压缩包和同名校验文件复制到执行机的空目录。在普通用户的干净终端中执行，使用受信任的包。

```bash
pkg=gen_sv_ut-preview-linux-x86_64-el7
sha256sum -c "$pkg.tar.gz.sha256" && tar -xzf "$pkg.tar.gz" && cd "$pkg" || exit 1
bash verify-el7.sh
bash verify-el7.sh --gui
ut=$(mktemp -d)/increment
./bin/svut -f examples/increment.sv -o "$ut"
./bin/svut -f examples/increment.sv -o "$ut" --update
./bin/svut-studio "$ut"
```

- [ ] 看到 `CLI passed`、`X11 project load and render passed` 和 `Written: 0 files`。无开发用 Qt 或 Python 环境也能运行。若缺库，按[执行机依赖](NATIVE_PACKAGE.md)检查 X11、系统库、字体和 EDA 注入的插件路径。
- [ ] 在示例工程筛选端口、切换明暗主题、查看指令时序和用例/RM。改一项配置，检查审阅范围与双行号。取消回写并放弃编辑，重开后磁盘内容应保持原样。另在副本中确认回写并检查备份。
- [ ] 100 行端口筛选 P95 需要独立的同条件性能验证。当前仍未证明不劣化，不能用启动成功或 CTest 通过替代。

### 3. 旧工程 Makefile 下的 UVS/UVD 与 RTL 重编

使用有许可证、已加载 EDA 环境的 CentOS 7 终端，回到解压包根目录。只操作可信工程的独立副本，确认 `rtl/rtl.f` 实际指向副本中的 RTL，使用匹配本版的默认原生 Makefile。不要修改生产 RTL。

```bash
command -v uvs uvd make
export SVUT="$PWD/bin/svut"
export PATH="$PWD/bin:$PATH"
./bin/svut-studio /绝对路径/测试工程副本
```

1. [ ] 选择已知通过的用例，记录用例名、种子、事务数和磁盘 SV 版本。普通模式执行 `all`。确认 UVS 编译并通过，保留编译日志与工程目录下 `sha256sum sim/uvsim` 的输出。
2. [ ] 在同一会话、同一模式、相同参数下先点一次 `sim` 作为对照。只改一处能被该用例观察到的 RTL 并保存，例如把已覆盖的加一改成减一。保持 RM 不变，保留缓存和旧 uvsim，不清理、不手工编译。
3. [ ] 再点 **Qt 面板的 sim**。日志应显示 `make comp`、实际 UVS 编译、`make sim`。复核产物摘要和仿真行为，确认输出变化或预期的比对失败。若直接跑旧版或无法证明新 RTL 已生效，记为未通过。终端的 `make sim` 只运行已有产物，不能用来做这项检查。
4. [ ] 先保存重编证据，再进入调试模式生成波形，用真实 UVD 打开并确认变化信号。恢复 RTL，切回普通模式重跑相同用例，确认恢复通过。
5. [ ] 小规模回归中核对失败计数、源码和 RM 跳转、按原用例与种子重放。缺少可靠失败拍时应显示“未采集”。详见[复用规则](SIMULATION_REUSE.md)和[失败回放](SIMULATION_REPLAY.md)。

## 其他构建目标

**Windows x64 本机**安装 VS 2022 的 C++ 桌面开发组件、Windows SDK、VC143 x64 可再发行运行库、Python 3.12 及 CMake 3.23 以上。以下在 PowerShell 中执行，已有 Qt 6.8.3 MSVC 开发包时可跳过 aqt 下载。

```powershell
py -3.12 -m pip install pefile==2024.8.26 aqtinstall==3.3.0
py -3.12 -m aqt install-qt windows desktop 6.8.3 win64_msvc2022_64 -O .work/qt --archives qtbase
py -3.12 tools/build_native.py msvc --qt .work/qt/6.8.3/msvc2022_64 --qt-source D:\sdk\qtbase-everywhere-src-6.8.3.tar.xz
```

脚本通过 vswhere 查找 VS 2022 的 CRT，也可传 `--runtime` 指向 `Microsoft.VC143.CRT` 目录。输出为 `.work/native/msvc/dist/gen_sv_ut-preview-windows-x64-msvc.zip`。用 `Get-FileHash -Algorithm SHA256` 核对 ZIP。换到没有 Qt 开发环境的 Windows 机器，完整解压后在包根目录执行下列命令。

```powershell
$ut = Join-Path $env:TEMP ("SVUT 测试 " + [guid]::NewGuid())
.\bin\svut.exe -f .\examples\increment.sv -o "$ut"
.\bin\svut.exe --gui --check-gui -o "$ut"
.\bin\svut-studio.exe "$ut"
```

- [ ] 前两条程序调用后分别核对 `$LASTEXITCODE` 为 0。检查中文路径、窗口启动、切页、筛选、编辑撤销和取消回写。Windows 原生操作需独立验收。

**Linux 交叉构建 Windows x64** 使用[打包文档](NATIVE_PACKAGING.md)中的 Debian 13 MinGW 工具链和对应的 Qt 目录。以下命令在该交叉构建机执行。此目标仅做编译、PE 依赖审计和打包，不运行 Windows 测试。

```bash
python3.12 tools/build_native.py mingw --qt "$WINQT" --host-qt "$HOSTQT" \
  --runtime "$MINGW" --qt-source "$SRC"
```

产物在 `.work/native/mingw/dist/`，文件名以 `-mingw.zip` 结尾。仍需 Windows 实机验收。若只在现代 Linux 上开发，安装 Qt 6 Widgets、Concurrent、Test、offscreen、C++20 工具链和 Ninja 后运行 `python3.12 tools/build_native.py dev`。该目标只编译、测试和安装，不输出 CentOS 7 包。
