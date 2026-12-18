# 编译原生预览版

P2 已实现核心数据模型和 RTL 解析器。发布入口目前仅支持 --help、-h 和 --version，其他调用返回 2。生产工程仍使用 gen_sv_ut.py。核心和 CLI 无 Qt 依赖，测试对照使用 Python 3.12 以上。CMake 最低 3.23。

## 本机开发

Linux 安装 C++20 工具链和 Ninja 后执行下列命令。Windows x64 使用 VS 2022，将 release 替换为 windows-x64。也可以在已初始化的 MSVC x64 开发终端中使用 Ninja。

```sh
cmake --preset release
cmake --build .work/release --config Release
ctest --test-dir .work/release -C Release --output-on-failure
cmake --install .work/release --config Release --prefix .work/install
```

确认 CTest 列出 model_parity、parser_parity、parser_edges。缺少合适的 Python 时只运行三项 CLI 测试。发布构建可通过 -DBUILD_TESTING=OFF 关闭测试。

## CentOS 7

在 [P0 的构建镜像](MIGRATION_STATUS.md) 中准备 CMake 3.31.6、Ninja 1.11.1 和 devtoolset-10。使用 el7 预设，构建、测试和安装均在同一环境和相同路径下运行。只切换预设无法将其他发行版的系统库变为 EL7 库。参见 .github/workflows/native.yml 的 centos7 作业。

```sh
export PATH=/opt/rh/devtoolset-10/root/usr/bin:$PATH
cmake --preset el7
cmake --build .work/el7
ctest --test-dir .work/el7 --output-on-failure
bash tools/check-el7-abi.sh .work/el7/gen_sv_ut .work/el7/model_probe .work/el7/parser_probe
cmake --install .work/el7 --prefix .work/centos7
```

## 可选 Qt 试验

在开发机提供 Qt 6 Widgets 开发包和 Xvfb。独立窗口会绘制中文标题、抓取窗口图像并自动退出。需另验中文字形和输入法。

```sh
cmake --preset release -B .work/qt -DSVUT_QT_PROBE=ON
cmake --build .work/qt --target qt_probe
xvfb-run -a .work/qt/qt_probe
```

Debian 13 Qt 6.8.2 的 QtCore 导入 GLIBC_2.35 等超限符号。该库不能用于 CentOS 7 发布。需要在目标 ABI 下另建 Qt、xcb 插件及相应依赖，并在 EL7 复测。

## P2 解析验证

parser_probe 只用于开发测试，未包含在安装目标中。首个参数是 DUT 文件路径。其余选项可以是 -m、-I、-D、--clk、--rst、--rst_pol 及 -E。-E 输出预处理文本，默认以 NUL 分隔字段，供 Python 对照测试读取。以下命令适用于 Linux Release 构建。

```sh
.work/release/parser_probe examples/bus.sv -E
.work/release/parser_probe examples/demo_alu.sv -m demo_alu | tr '\0' '\n'
python3 native/tests/parser_parity.py .work/release/parser_probe
python3 native/tests/parser_edges.py .work/release/parser_probe
```
