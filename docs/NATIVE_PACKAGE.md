# SVUT 原生预览包

请先阅读包根目录的 `OFFLINE_EDITIONS.md`。仅有 UVS 和 UVD 的环境请用 UVS 版的协议向导。以下命令用于检查系统和旧工程工作台。

请先用随包示例在可写目录中试运行。保留解压后的目录结构。生成工程和运行工作台无需 Python 或开发工具。P8b 审查暂缓生产切换。不要让原生版和 Python 版写入同一工程副本。

## CentOS 7 x86_64

命令行使用系统 glibc 2.17 与 libstdc++。在包根目录执行检查。第二条要求 X11 桌面或有效的 X 转发。

```bash
bash verify-el7.sh
bash verify-el7.sh --gui
export PATH="$PWD/bin:$PATH"
svut -f examples/increment.sv -o "$HOME/ut_increment_demo"
svut --gui -o "$HOME/ut_increment_demo"
```

如果图形检查失败，先检查 DISPLAY、X11 授权和字体。桌面基座需提供 fontconfig、freetype、libpng、基础 libxcb 与 XKB（libxkbcommon、libxkbcommon-x11、xkeyboard-config）及可显示中文的字体。包内提供 Qt 6、xcb 平台插件和六个不保证现场已安装的 XCB 辅助库（cursor、icccm、image、keysyms、render-util、util），并保留对应许可。无需修改系统库或全局 LD_LIBRARY_PATH。使用 UTF-8 区域设置。若 EDA 预设了其他 Qt 插件目录，先在独立终端验证。

## Windows x64

使用 Windows 10 或 11 的 64 位桌面。可双击 `bin\svut-studio.exe` 或在解压目录用 PowerShell 运行。选用同一包中的 DLL，避免混合 MSVC 和 MinGW 文件。

```powershell
$demo = Join-Path $env:TEMP "测试 UT demo"
.\bin\svut.exe -f examples\increment.sv -o $demo
.\bin\svut.exe --gui --check-gui -o $demo
$LASTEXITCODE
.\bin\svut-studio.exe $demo
```

## 使用与验收

- `--gui` 启动工作台。Ctrl+O 打开已有工程，F5 重读，Ctrl+F 筛选。带 `-f` 时先生成再打开。CLI 会等到窗口退出。`--check-gui` 配合 `--gui` 使用，窗口显示并绘制、可选工程读取成功后返回 0。
- 窄屏上用 Ctrl+B 收起左栏，再打开右侧属性。Ctrl+Shift+D 切换行高，Ctrl+0 恢复默认字号。建议预留至少 800×560 个逻辑像素。缩放较大时先最大化窗口。
- Ctrl+S 保存到工程草稿。要更新 SV，点击「预览回写」，逐个核对文件和差异，再确认回写。取消预览不会写入 SV。需要恢复时打开「工程工具 → 审阅并恢复上次回写」。主动保存源文件会直接改磁盘。
- Ctrl+J 打开仿真，运行使用磁盘上的 SV。若有未回写的编辑，请先审阅，或明确确认本次运行使用磁盘版本。自 R1 起，面板选择 `sim` 时会核验普通构建或先执行 `make all`。命令行 `make sim` 仍只仿真。旧 G4 包可能运行旧的 uvsim，内部验证请选 `all` 并核对编译输入和产物。
- 新建示例须使用尚不存在的目录。再次运行前可加 `--update --dry-run` 预览。修改 SV 前先备份。检查编辑、撤销、草稿、回写预览、关闭时取消与放弃两个分支，复核中文字形及输入法。
- 仿真需要 GNU Make、POSIX shell、grep 等工具和已获许可的 UVS/UVD。仅运行可信工程。按生成提示完善文件列表、协议和参考模型。将 bin 加入 PATH 或将 SVUT 设为 CLI 绝对路径。使用已知通过的真实工程，在 sim 目录执行两次 `make comp MODE=fast` 检查缓存，再运行 `make regress REGRESS_JOBS=1` 和 `make report`。核对预期用例、退出码、覆盖率和 log/report.html。另验波形、UVD、取消后无残留进程及许可证释放。自定义模板可能有其他依赖。
- `SHA256SUMS` 记录文件校验值，`dependencies.json` 记录导入依赖。请从可信渠道核对外部压缩包的 SHA-256。校验和不提供签名认证。
- 名称含 `v2-candidate` 的试用包还记录完整源码提交 SHA、编译器与 Qt 源码摘要。用 `python3 tools/verify_native_archives.py --source-commit <完整SHA> <双平台包目录>` 核对两包同源。候选包不表示已经通过现场 Windows 桌面、EL7 桌面与商业仿真器签字。
- `licenses` 含 Qt LGPLv3、GPLv3 及第三方声明，Qt 源码配套归档见 `licenses/Qt.txt`。这些是内部验证构建。对外分发之前还须核实项目授权、各运行库与源码交付要求、安全更新及签名。
