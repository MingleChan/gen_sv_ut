# UX00-03 · V3 改动前的构建和测试登记

被测版本：`c76e597534d13a00383d32b4988d3e9a53d9a8e6`（包含已有 ON02，尚未修改 V3 导航）。v2 回归参考 `036e99d4c9c92e133cd784620f70bd04abe78dff`。冻结的 92 项测试契约对象为 `c09af01665741d6b826f0e5190d6a397a3a95fd8`，与规划分支主表一致；没有修改冻结规格或测试门槛。

## 两套独立构建

- Debian 13 x86-64、GCC 14.2、CMake 4.5.1、Ninja、Python 3.12.16、Qt 6.8.2（仅 GUI 配置）。
- Icarus Verilog/vvp 12.0、pyslang 12.2.0、Tcl 8.6、OpenSSL 与现代 libcurl 头文件可用。Icarus 从 Debian 包解出；编译和运行包装仅补充已搬迁的 ivl／VPI 组件目录。E07 使用真实编译器和运行器的独立参数。
- 两套同为 Release，有意统一 `-O2 -DNDEBUG`，`BUILD_TESTING=ON`，`SVUT_CLASS_BENCH=OFF`。未注册的 class 试验不冒充实际运行；无可信商用验证环境，不能将开源通过升级为签核。
- GUI 通过 Qt offscreen 事件／截图实测；并非真实设计师、物理显示器、多屏混合 DPI 或生产桌面的验收。此执行环境不可创建 Xvfb 的本地 UNIX server socket；未将 X11 路径虚记通过。
- 运行日志、枚举 JSON 和 JUnit 中的机器私有前缀和宿主名，经一致替换为 `{SOURCE}/{WORKSPACE}`、`{RUNTIME}` 或 `{TMP}` 后随文登记，生成文本的行末格式空白统一收尾。测试名称、原始诊断、状态及耗时不改写，原始副本留在原验证环境。

在同一机准备上述依赖并放入 PATH，按实际路径填写 Qt、pyslang 和 Icarus 三项设置；未设置可选项时核对 inventory，不能将未注册项计通过。

```bash
git checkout --detach c76e597534d13a00383d32b4988d3e9a53d9a8e6

for profile in cli gui; do
  with_gui=OFF
  if test "$profile" = gui; then with_gui=ON; fi

  cmake -S . -B "build-$profile" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release '-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG' \
    -DSVUT_GUI="$with_gui" -DBUILD_TESTING=ON -DSVUT_CLASS_BENCH=OFF \
    -DSVUT_E07_IVERILOG_NATIVE="$IVL_BIN" -DSVUT_E07_IVL_BASE="$IVL_ROOT" \
    -DSVUT_E07_VVP_NATIVE="$VVP_BIN" -DSVUT_TEST_PYSLANG_DIR="$PYSLANG_ROOT"
  cmake --build "build-$profile" -j4
  ctest --test-dir "build-$profile" -N
  ctest --test-dir "build-$profile" --show-only=json-v1 > "$profile-discovery.json"
  env -u SVUT_SMOKE QT_QPA_PLATFORM=offscreen \
    ctest --test-dir "build-$profile" -j3 --no-tests=error --output-on-failure \
    --output-junit "$profile-ctest.xml"
done
```

## 读取证据

1. **登记**：`*-inventory.txt` 逐项列出 REGISTERED、NOT_REGISTERED、COVERAGE_MODE、MANUAL_ONLY 和 ONSITE_ONLY。`*-ctest-list.txt` / `*-discovery.json` 为实际构建的 CTest 名单；未注册的条目不会进入 CTest 让总分母缩小后伪通过。
2. **实跑**：`*-ctest.xml` / `*-ctest.log` / `*-ctest.exit` 和逐测输出。少量基线快速验证的 `gui-early-ctest.*` 只是一个独立子集，不与全量名单叠加计数。
3. **深度**：`project_ir_formal`、`generic_scenario_formal` 在本配置仅为 pyslang 静态；`obligation_contract` 有 Icarus 的四态检查但无 Verilator class；`field_contract` 有审计与四态；`installed_native` 分别验证安装态 CLI 和 CLI + Studio。测试名含 formal 并不等于现场签核。
4. **界面和回归**：J1–J6 的可见控件事件单独记录在 UX00-02。已有 ON02 的定向基线不等于新导航集成后通过。缺少现场 UVS/UVD、原生 Windows 与设计师长期试验，保留待验。
