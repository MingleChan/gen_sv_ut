# SVUT · R3 实机验收单　|　f920b75

应用源码为 `refactor/native` 的 `f920b7558ad4a1eab49ce541f63bb0517fa01859`。本次选用一键构建验证时生成的两份归档。仅用本次随附的 SHA256SUMS，勿混用同名历史归档。执行机可离线解压，不需要 sudo、Python 或开发工具。

| 归档 | SHA256 |
| --- | --- |
| `gen_sv_ut-preview-windows-x64-mingw.zip` | `8cc97b9957fdce620a4103f439a68700f0b4f6862ccc1d40910d2b9ad2d243bc` |
| `gen_sv_ut-preview-linux-x86_64-el7.tar.gz` | `ce230619e58b1c786794e390fcd7768724758aa269504db2fcbcd6fa82863c7d` |

Windows 原生和真实 UVS/UVD 均待实机验收。100 行筛选 P95 尚未证明不劣化。

日期 ______　执行人 ______　Windows 版本 ______　CentOS 主机 ______　UVS / UVD 版本 ______

两端都先对照 SHA256SUMS，校验不符就停止。完整解压到新目录，保留 bin、库及插件的相对位置。以下均从各自解压根目录执行，使用临时工程，不替换生产入口。

## Windows x64　启动与基本操作

- [ ] 解压前在 PowerShell 运行 `Get-FileHash .\gen_sv_ut-preview-windows-x64-mingw.zip -Algorithm SHA256`，核对 ZIP。
- [ ] 在没有外部 Qt 路径注入的 PowerShell 中执行下列命令。前两次调用 gen_sv_ut.exe 后分别查 `$LASTEXITCODE`，应为 0。最后一条应打开示例，无 DLL 或平台插件报错。

```powershell
$ut = Join-Path $env:TEMP ("SVUT 测试 " + [guid]::NewGuid())
.\bin\gen_sv_ut.exe -f .\examples\increment.sv -o "$ut"
.\bin\gen_sv_ut.exe --gui --check-gui -o "$ut"
.\bin\gen_sv_ut_gui.exe "$ut"
```

- [ ] 筛选并清空端口，切页、切换明暗主题，改一处草稿后打开回写审阅。取消并放弃草稿，重开工程，确认磁盘 SV 和配置未被回写。

## CentOS 7 x86_64　真实 UVS / UVD 与旧产物检查

- [ ] 解压前用 `sha256sum gen_sv_ut-preview-linux-x86_64-el7.tar.gz` 核对。登录有 X11 显示、字体和 EDA 授权的终端，在包根目录执行以下命令，确认检查通过、工具路径正确。环境变量仅用于本终端。

```bash
bash verify-el7.sh --gui
command -v uvs uvd make
export PATH="$PWD/bin:$PATH" SVUT="$PWD/bin/gen_sv_ut"
./bin/gen_sv_ut_gui /绝对路径/已备份的测试工程副本
```

- [ ] 选使用匹配默认 Makefile 的已知通过工程，确认编译清单指向副本内的 RTL。记录用例 ______ 种子 ______ 事务数 ______。在 Qt 普通模式执行 `all`，确认真实 UVS 编译和用例通过，保留日志及 sim/uvsim 的 SHA256。
- [ ] 同会话、同参数先点一次 `sim` 作对照。只改一处能被该用例观测到的 RTL 并保存，例如将已覆盖的加一改为减一，保持 RM 不变。保留旧产物和缓存，不清理、不强制编译、不换模式。
- [ ] 再点 Qt 的 `sim`。核实日志依次出现 `make comp`、真实 UVS 重编和 `make sim`，记录新产物摘要，确认输出或比对失败符合改动预期。若复用旧版或没有可辨别的变化，不能判通过。勿以终端 `make sim` 替代。
- [ ] 先保存上述证据，再用调试模式生成波形并用真实 UVD 打开，定位变化信号。恢复 RTL，回普通模式重跑相同用例，确认恢复通过。

Windows □通过 □失败 □待验　CentOS □通过 □失败 □待验　证据路径 / 异常 ____________________
