# ON03 补测 · 隔离环境中的回归资格

被测版本见 [subject](final/subject)。宿主 Linux 的私有挂载不可用，原 CTest 报告中两项均保留跳过。补测在断网、无宿主目录挂载、无外置磁盘的 QEMU 10.0.13 虚拟机里执行，系统是 Debian 13.7、Linux 6.12.117、Python 3.13.5、CTest 3.31.10。使用宿主的 Release CLI、测试二进制、Icarus、VVP 和原封不动的 CTest 注册文件及三个 Python 测试。虚拟机里的 Python 命令指向 Debian 自带的解释器。[装入清单](final/inputs.sha256) 和 [两套构建的二进制摘要](host-binaries.sha256) 可交叉核对。

| 测试 | 环境 | 实际结果 |
|---|---|---|
| formal_authority_provider_namespace | 以普通账户 1000 启动，在测试程序自己的私有用户和挂载命名空间内执行 | [13.94 秒，退出 0](final/user.xml)。未映射文件属主、权限、授权撤回、同内容替换及其他负例均实际执行 |
| regress_policy_mapped_authority | 在虚拟机内运行原有私有挂载包装程序 | [17.01 秒，退出 0](final/results.xml)。Icarus 轻跑真实执行，6 种不具正式资格的回归均退出 1，报告均退出 0 |

[最终串口原文](final/serial.log.gz) 保留 CTest 的完整逐项输出、两个 JUnit 原件及退出码。CTest 自身对写入 XML 的较长标准输出有截断。复核器用原始串口全文核对关键拒绝原因，再比对两份 XML 的字节。测试中的 UVS 兼容调用为受控夹具，真实受信站点正例及商用 VA02 仍为 BLOCKED。

## 首轮、失败与补测

- [首次尝试](initial/serial.log.gz) 的两个 CTest 都退出 0，但权限测试明确打印了跳过文件属主子项，因此没有将它计入最终核验。
- [第二次](setup/attempt-2.log.gz) 选到了 BusyBox 内置命令，不支持切换用户的参数。[第三次](setup/attempt-3.log.gz) 镜像的根目录权限为 0700，普通账户无法读取运行库。两次均未产生普通账户 JUnit。
- [最终启动程序](final/init.sh) 在只包含测试材料的内存根文件系统里分别以适合两个夹具的身份运行。普通账户调用系统工具，根文件系统允许普通账户读取。每次关机后内存环境失效。

## 离线复核

在仓库根目录运行下列命令。若仍保留同版构建，第一条可追加 `--build /path/to/build`。

~~~sh
python3 -OB tools/v3_qa/check_policy_guest.py
python3 -OB tools/v3_qa/test_policy_guest.py -v
~~~

[五个复核器测试](checks.log) 含缺项、替换 JUnit、不同构建和错误接受回归。复跑原始试验可在允许私有用户与挂载命名空间的独立 Linux 测试机上，分别执行以下两项。第二项的包装程序自行探测条件，不支持时应照实保留跳过。

~~~sh
ctest --test-dir "$B" -V --output-junit provider.xml -R '^formal_authority_provider_namespace$'
ctest --test-dir "$B" -V --output-junit mapped.xml -R '^regress_policy_mapped_authority$'
~~~

[镜像打包](setup/makeguest.py)、[实际启动命令](setup/run.sh)、[系统包摘要](setup/packages.sha256) 和 [存档核对](setup/guest-images.checked) 是本次隔离实验的环境记录。脚本使用本实验的工具路径，供审阅与同布局复跑。发布内容不附系统二进制或虚拟机镜像。
