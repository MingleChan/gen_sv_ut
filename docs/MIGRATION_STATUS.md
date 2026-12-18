# 原生迁移进度

**P1 已完成，停在 P2 之前。建议下一轮切换到 Extra High。** 工作分支 refactor/native，参考提交 e9dca22。尚未切换生产入口或改动测试、模板、示例。原生 CLI 预览版仅支持帮助和版本查询。

## 验证记录

| 检查 | 结果 |
|---|---|
| 旧版 Python 测试 | Debian 13 x86_64、Python 3.12.14、pyslang 12.2.0、Tk 9 和 Xvfb 下 68 项通过，无跳过 |
| 模拟 UVS 回归 | tests/regress.sh 通过，包含预期失败场景 |
| 固定延迟 | Icarus 12，延迟 2 拍，10,000 次比对通过 |
| Debian 13 默认 g++ 14.2 编译探针 | 需要 GLIBC_2.34、GLIBCXX_3.4.32、CXXABI_1.3.9，检查器拒绝，CentOS 7.9 容器实测无法加载 |
| EL7 devtoolset-10 的 g++ 10.2.1 编译同一探针 | 最高导入 GLIBC_2.14、GLIBCXX_3.4.11、CXXABI_1.3.5，静态检查通过，独立 CentOS 7.9 容器成功输出示例.sv |
| 仍待验收 | 原生产品、Qt 6 和插件、Windows、实际执行机内核、真实 UVS/UVD 与许可 |

运行基线的命令如下，依赖仅用于开发和验证。

```bash
UT_TEST_TK=1 xvfb-run -a -s "-screen 0 1600x1000x24" python3 -m unittest discover -s tests -v
bash tests/regress.sh
python3 benchmarks/fixed.py -n 10000
```

EL7 构建参考为 quay.io/pypa/manylinux2014_x86_64@sha256:87d00d62fe5a878c2ac82a1b6dd025b930ff665db6204298eff11f5d13cd0c35，编译器路径 /opt/rh/devtoolset-10/root/usr/bin/g++。云端 Docker 的 vfs 存储驱动逐层复制会超出磁盘容量，本次使用同一镜像合并后的文件系统 svut-p0-el7:local，需显式设置编译器 PATH。独立运行镜像为 quay.io/centos/centos@sha256:e4ca2ed0202e76be184e75fb26d14bf974193579039d5573fb2348664deef76e。两个容器共享宿主机内核。详见 [复测命令](COMPATIBILITY.md)。

## P1 构建与模型

[构建说明](NATIVE_BUILD.md)。使用 CMake 3.31.6 和 Ninja，Debian 13 GCC 14.2 与 EL7 GCC 10.2.1 各通过 4 项 CTest。对照 3 个参数、128 个端口，共 876 行。干净的 CentOS 7.9 容器通过 CLI 和模型探针启动验证。CLI 导入最高 GLIBC_2.2.5、GLIBCXX_3.4.9，模型探针最高 GLIBC_2.14、GLIBCXX_3.4.11、CXXABI_1.3.5。

Qt 6.8.2 在 Debian 13 的 Xvfb/xcb 环境通过窗口试验，但该发行版 QtCore 超过 EL7 上限。EL7 的 Qt 专用构建和桌面验收仍待完成。Windows x64 已有构建配置，尚未在 Windows 上执行。新增 CI 尚未远端运行。

## 下一步

P2 从 core/parser.py 开始，在原生核心中实现预处理、顶层识别、端口及参数解析和诊断。保留 interface 展开名称与原始成员的映射。通过现有样例和异常输入对照 Python，进入 P3 前按 [迁移计划](MIGRATION_PLAN.md) 停下交接。
