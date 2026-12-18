# P8a 便携预览包的构建与复测

使用说明见 [解压包说明](NATIVE_PACKAGE.md)。工程源码不含二进制依赖。以下命令在仓库根目录执行，使用单独构建目录。打包程序需要 Python 3.12。仅普通 `cmake --install` 不会带上运行库。交付前对实际解压目录独立复测，不沿用开发机的 Qt 环境。

## Linux x86_64

在 P0 的 manylinux2014_x86_64 镜像中使用 devtoolset-10、CMake 3.31.6、Ninja 1.11.1 和 Python 3.12。准备 CentOS 7 开发包 fontconfig-devel、freetype-devel、libpng-devel、libxcb-devel、libxkbcommon-x11-devel、xcb-util-{image,keysyms,renderutil,wm}-devel，EPEL 7 的 xcb-util-cursor 和 xcb-util-cursor-devel 0.1.2，及其依赖。安装到隔离的构建环境中。旧仓库已归档，使用受信任的镜像与包签名。目标机无需这些开发包。

从 [Qt 官方归档](https://download.qt.io/archive/qt/6.5/6.5.3/submodules/qtbase-everywhere-src-6.5.3.tar.xz) 取得源码。在独立、空白的可写目录设定 B，设置 SRC 为归档绝对路径。脚本校验 SHA-256。复用目录时应保证原始解压树未被修改。构建仅需要 qtbase 子集，直接使用 Qt 构建树。

```bash
export PATH=/opt/rh/devtoolset-10/root/usr/bin:/opt/python/cp312-cp312/bin:$PATH
bash tools/build-qt-el7.sh "$SRC" "$B"
cmake --preset el7 -B "$B/app" -DSVUT_GUI=ON -DCMAKE_PREFIX_PATH="$B/qt"
cmake --build "$B/app" --parallel 2
ctest --test-dir "$B/app" --output-on-failure
cmake --install "$B/app" --strip --prefix "$B/install"
```

在能读取上述文件的 Linux 打包机准备 GNU binutils、patchelf 0.17.2 和 Python 3.12。RUNTIME 指向 EL7 的 /usr 或只复制了 lib64/libxcb-cursor.so.0 及 share/licenses/xcb-util-cursor-0.1.2/COPYING 的对应目录。不要用打包机的高版本库填补依赖。

```bash
python3 tools/package_native.py --target el7 --install "$B/install" --qt "$B/qt" \
    --qt-source "$SRC" --runtime "$RUNTIME" --output .work/dist
xvfb-run -a python3 native/tests/package_smoke.py .work/dist/gen_sv_ut-preview-linux-x86_64-el7.tar.gz
```

仅工作台、私有库和插件使用相对自身的 DT_RPATH。CLI 不能有私有搜索路径，也不能依赖 Qt。打包检查每一项 DT_NEEDED 并对每个 ELF 运行 check-el7-abi.sh。解压后在独立 CentOS 7 上先运行 `bash verify-el7.sh`，再在配置好 X11 的同版本桌面上运行 `bash verify-el7.sh --gui`。后者用 ldd -r 检查符号解析并实际加载 xcb。只在信任整个包时使用 ldd。

## Windows x64

优先使用 VS 2022 x64 和匹配的 Qt 6.8.3 MSVC 2022 x64。将 Qt 前缀设为 CMAKE_PREFIX_PATH，并把其 bin 加入开发用 PATH。按 [.github/workflows/native.yml](../.github/workflows/native.yml) 构建、测试及安装。CRT 指向有权分发的 VS 2022 x64 Microsoft.VC143.CRT 目录。SRC 为 [Qt 6.8.3 归档](https://download.qt.io/archive/qt/6.8/6.8.3/submodules/qtbase-everywhere-src-6.8.3.tar.xz)。使用 PowerShell。

```powershell
python -m pip install pefile==2024.8.26
cmake --preset windows-x64 -DSVUT_GUI=ON
cmake --build .work/windows-x64 --config Release
ctest --test-dir .work/windows-x64 -C Release --output-on-failure
cmake --install .work/windows-x64 --config Release --prefix .work/install
python tools/package_native.py --target msvc --install .work/install --qt "$env:CMAKE_PREFIX_PATH" --qt-source "$env:SRC" --runtime "$env:CRT" --output .work/dist
python native/tests/package_smoke.py .work/dist/gen_sv_ut-preview-windows-x64-msvc.zip
```

Linux 上可额外交叉编译 MinGW 预览包。使用 Debian 13 的 g++-mingw-w64-x86-64-posix、gcc-mingw-w64-base、对应的 binutils 和开发包，以及官方 Qt 6.8.3 win64_mingw 的 qtbase 归档。WINQT 为含 bin/Qt6Core.dll 的解压目录，HOSTQT 为 Linux 构建工具 Qt 前缀，MINGW 为交叉工具链的隔离 usr 目录。保留 share/doc 中的许可。Windows 打包需 pefile 2024.8.26。

```bash
cmake --preset release -B .work/mingw -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
    -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres \
    -DQT_HOST_PATH="$HOSTQT" -DQT_HOST_PATH_CMAKE_DIR="$HOSTQT/lib/x86_64-linux-gnu/cmake" \
    -DCMAKE_PREFIX_PATH="$WINQT" -DSVUT_GUI=ON -DBUILD_TESTING=OFF
cmake --build .work/mingw --parallel 2
cmake --install .work/mingw --strip --prefix .work/win-install
python3 tools/package_native.py --target mingw --install .work/win-install --qt "$WINQT" \
    --qt-source "$SRC" --runtime "$MINGW" --output .work/dist
```

打包扫描 PE 头、子系统、直接及延迟导入表，检查随包 DLL 的导出符号。静态检查不覆盖动态加载、系统 API 实现和 C++ ABI 交互。两种包都需要在无开发环境的 Windows 上运行 package_smoke.py 或按包内说明手工验证。还需实测打开中文路径、控制台标准流和退出码、文件占用冲突与回滚、仿真进程树取消。

## 交付限制

输出包括压缩包、外部 SHA-256 和对应的未修改 Qt 源码归档。归档内含文件清单、依赖记录、Qt 许可与第三方声明。P8a 只生成内部预览。对外分发需完成安全更新检查、所有许可证与相应源码的合规审查、Windows 签名及真实用户环境验收。Windows 便携包不自带 POSIX 工具、Make 或仿真器。
