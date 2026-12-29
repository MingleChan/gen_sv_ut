# SVUT v2 交付检视

**结论为暂缓整体验收。** 交付版已有 47 项开发需求对应的实现入口和测试。最严重的问题出在结果判定。用交付版自己生成的 51 份 Verilator 适配日志复审，27 个正常对照全部得到 `formal_pass=true`，尽管该后端配置没有正式签核资格。另用真实 Icarus 快跑复现了首行丢失后冒烟结果升级为正式通过。两组现象均触及 [交付计划](DELIVERY_PLAN.md) 第五节的零越权、零损坏证据放行要求。

| 口径 | 本次判断 | 处置 |
|---|---|---|
| 原 43 项 | 规格和历史交付包保留，原主审结论有效 | 以原基线为准。本次复跑范围见下文，不能据此重签所有旧项 |
| 新范围 47 项 | 已合入实现，B02、E01、E04 有可复现的不符合项，其余按证据分层 | 先修判定和 CI 可见性，再按包复核。没有把源文件数量或 CTest 通过率换算成需求完成率 |
| V01、V02 | 两项均待现场 | 未取得授权 UVS/UVD 双轮记录或五人交叉试点数据。本次没有代为批准 |
| 92 项合计 | 维持原有 43 项通过记录，新增主审通过 0 项 | 本文是检视意见，未改状态表或冻结规格 |

## 1. 比较范围

- [交付快照 `41ff290`](https://github.com/MingleChan/gen_sv_ut/tree/41ff290ce9641299b87651e1317af728a600f7a1) 来自 `implementation/ut-delivery-v2-dot`。相对 [已验收基线 `1c9f668`](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery) 变动 449 个文件，新增 70,688 行，删除 792 行，`docs/delivery` 差异为空。提交说明明确只交源码和测试输入，提到另一测试版本 `4e2d905`。本次只对可取得的交付快照作结论。
- [规划快照 `b9de592`](https://github.com/MingleChan/gen_sv_ut/tree/b9de5920558c35ad02a275d4acdc696b13814ea3/docs/delivery) 的 [spec.psv](spec.psv) 是逐项判据，[DELIVERY_PLAN.md](DELIVERY_PLAN.md) 是跨项契约。[ROADMAP.md](ROADMAP.md)、[前次审稿](ROADMAP_REVIEW.md) 用于核对范围及演进背景。交付版 `native/tests/roadmap_contract/spec.psv` 与规划主表逐字节相同，SHA-256 为 `1fd4b478de4c38d574d084278e6d33755cacd4a7ebf8e419a85c95b291a1e293`。交付版同目录的计划摘录对应定稿第四节，含 49 行。
- 两个校验入口各有边界。交付版 `python3 -B docs/delivery/status.py --check` 仍报告 **76 项、43 通过、31 待实施、2 待现场**。[新版校验](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/tests/roadmap_contract/status.py) 覆盖 76 个旧 ID 的保留、43 项冻结、92 项依赖图与 49 项排期。它没有读取逐项验收结论。规划分支已移除该脚本，分支上 [README](README.md) 的 47 个“待实施”也不能直接解释为没有代码。
- 交付计划第六节要求开发侧留存 `design.md`、`tests.md`、`acceptance.md`。这个源码快照未附新包、分批审批、原始验收日志或截图。建议逐项补可核验的外部归档位置、对应提交与摘要，或在开发侧归档。规划分支只保留意见，不引入工程或测试脚本。

## 2. 优先处理的问题

### 2.1 阻断 · E01 / E04 / P08 实测后端资格没有随日志传递

[判定上下文](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/judge.hpp#L6-L14) 默认 `SUCCESS`、`FULL`、无过期原因。[独立审计](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/audit.cpp#L772-L825) 直接创建此上下文。[统一判定](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/judge.cpp#L130-L176) 对带轻量标记的证据等执行降级，但普通 P08 日志没有相应的来源约束。[后端矩阵](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/backend.cpp#L636-L674) 对 Verilator 5.054 已登记选项最多给出 L1，未登记组合不授予签核资格。

[原仓测试](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/tests/p08_class.py#L1-L5) 明示仅为二态兼容适配。它用真实 RTL 和生成类运行 [测试命令](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/tests/p08_class.py#L298-L306)，将原始 stdout 直接交给 [audit](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/tests/p08_class.py#L212-L222)。测试断言了业务结果、计数和事件，没有断言正例的签核上限。本次读取该测试生成的逐例 JSON 得到以下结果，无需改动任何日志。

| 物理样本 | 正常对照 COMPLETE | 预期故障 FAIL | 正常对照被判正式 PASS |
|---|---:|---:|---:|
| ordered_untagged | 13 | 11 | 13 |
| ordered_tagged | 14 | 13 | 14 |
| 合计 | 27 | 24 | **27** |

在下文扩展构建目录 `full` 运行 `ctest --test-dir full -R '^p08_class$' --output-on-failure` 后，可直接复核以下样本。每次使用空证据目录，避免跨次匹配。

```bash
log=$(find full/p08-class-evidence -name ordered_untagged-req_stall_100.log -print -quit)
full/svut audit "$log" --json | python3 -c 'import json,sys; print(json.load(sys.stdin)["judgment"])'
full/svut audit "$log" --json --qualification LIMITED
```

首条审计给出 `SUCCESS / COMPLETE / FULL / CURRENT / PASS`。显式限定资格可以阻止正式通过。业务对照确实算对了，风险在于读取者仅凭日志就能把有限能力结果当作正式签核。24 个故障都被检出，本例没有发现它们被改判正常。

### 2.2 阻断 · E01 / E04 快跑首行丢失后，独立审计和回归报告升级结论

在交付源码根目录执行下列最小复现。令 `SVUT` 指向已构建的 CLI 绝对路径，`iverilog`、`vvp` 为 Icarus 12.0 原生程序。

```bash
w=$(mktemp -d)
cp examples/demo_alu.sv "$w/"
"$SVUT" project-ir create "$w/demo_alu.sv" "$w/proj" -m demo_alu \
  --clk clk --edge posedge --rst rst_n --rst_pol low -P W=13 > "$w/ir.json"
"$SVUT" backend quick "$w/proj" --profile alu --iverilog "$(command -v iverilog)" \
  --vvp "$(command -v vvp)" > "$w/result.json"
cd "$w"
python3 -c 'import json,sys; sys.stdout.write(json.load(open("result.json"))["log"])' > orig.log
sed '1d' orig.log > short.log
"$SVUT" audit orig.log --json --project proj
"$SVUT" audit short.log --json --project proj
```

原日志首行为 `[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1`。删去这一行，保留两条 `CH=quick` 义务、每字段 12/12、结束计数和终态。带或不带 `--project proj` 结果相同。再使用下面的回放器把同一对文件交给原生回归和 HTML 入口。回放器只复制现有日志，不运行商用仿真。

```bash
cat > copy-log <<'SH'
#!/bin/sh
for v in "$@"
do
  case "$v" in
    TC=*) tc=${v#TC=} ;;
    SEED=*) seed=${v#SEED=} ;;
    LOG_DIR=*) dir=${v#LOG_DIR=} ;;
  esac
done
cp "$SOURCE" "$dir/sim_${tc}_${seed}.log"
SH
chmod +x copy-log
for a in orig short
do
  SOURCE=$a.log "$SVUT" uvs regress "$PWD/copy-log" "$a" demo_alu 1 caseA 9 0 0 100 TEST_FAIL
  echo "rc=$?"
  "$SVUT" uvs report "$a"
done
```

| 输入 | audit JSON | 回归任务与 HTML 的 data-judgment | 回归尾行 | 回归退出码 |
|---|---|---|---|---:|
| orig.log | LIMITED，formal_pass=false | SMOKE_PASS | Total=1, PASS=0, FAIL=1 | 0 |
| short.log | FULL，formal_pass=true | PASS | Total=1, PASS=1, FAIL=0 | 0 |

[快跑执行器](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/backend.cpp#L920-L941) 本身会检查标记、义务清单与波形；本次复现发生在日志脱离执行器、重新进入审计或回归时。[现有负例](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/tests/backend_quick.py#L118-L128) 只证明保留标记时显式请求 FULL 仍会降级。[日志读取](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/audit.cpp#L333-L337) 可以识别标记损坏，却无法凭标记缺席推断后端已满足 FULL。

**修复和验收建议**　把已验证的启动信息、工具版本及参数、任务、日志摘要和能力上限一起持久化。正式判定取请求与已验证能力的交集。独立旧日志可延续 A04 的 `audit=COMPLETE` 和退出码语义，缺少资格来源时保留“字段已检”且 `formal_pass=false`。对快跑来源缺标记、来源矛盾或摘要变化明确报证据无效或资格不足。用两种 P08 模式、完整及截首行的 ALU/RV、错配 sidecar、显式 FULL、真实合格对照，在 CLI、原生回归、Studio、HTML 同步断言资格。合格对照仍须能正式通过。

### 2.3 高 · E01 冒烟计数和退出码传达不同结果

上表第一行无需损坏证据即可复现。[regress.cpp](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/regress.cpp#L221-L236) 的尾行只统计 PASS，把其他结果全部记为 FAIL。退出码却把 SMOKE_PASS 一并视为成功。即使调用方未显式请求冒烟，本次回放仍返回 0。建议将请求等级与观察到的等级分开，正式任务收到低等级结果须阻断。明示冒烟的任务可返回 0，尾行单列冒烟成功、资格不足、失败、错误及超时，合计与子任务相等。补单条冒烟、正式与冒烟混跑、过期和失败混跑四组断言。

另测 `audit --junit` 对上述两份文件均输出 `failures="0"`。按 [现有实现](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/audit.cpp#L822-L848)，该用例只表达字段完整性。建议在 JUnit 中附带 execution、qualification、staleness 与 formal_pass，正式 CI 明确读取终判，保留既有审计退出码约定。

### 2.4 高 · B02 常规 CI 不能交代未运行的全部测试

在相同 Linux、Qt、Python、pyslang、Icarus 环境下，按 [native.yml](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/.github/workflows/native.yml#L18-L51) 的功能开关配置 GUI，另建启用 class bench、E07 原生工具路径和 M03 模块目录的扩展配置。按 CTest **名字集合**比较两份 `svut-test-inventory.txt`。

| 配置 | 注册数 | 差异 |
|---|---:|---|
| 常规开关 | 147 | 单独注册 peripheral_responders_pure |
| 扩展开关 | 197 | 共有 146 个名字，新增 51 个，含替代纯组件测试的 peripheral_responders_actual |

常规清单的 `NOT_REGISTERED` 只列出 `field_class`，另有一条 `obligation_contract` 的可选覆盖说明。[清单逻辑](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/cmake/TestLayers.cmake#L57-L95) 未逐名解释其余 50 个差集测试，涉及 `p08_class`、`sva_rules_contract`、`parameter_sweep_contract`、`scenario_shrink_actual`、`coverage_merge_actual`、`u02_matrix_actual`、`ai_draft_actual` 等。部分同名测试还会按开关切换深度，如 [S13](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/CMakeLists.txt#L292-L303) 在关闭 class 时仅静态验证。上述数量是本机配置实测，不能倒推远端 Actions 的历史执行结果。

建议定义统一测试清单与能力条件，每个未注册项输出原因和影响的 ID，将同名测试的静态、动态覆盖分别列出。发布任务保存实际 JUnit、未注册清单及失败重跑记录，检查“已执行、已跳过、未注册”三类是否覆盖预期集合。

### 2.5 范围差异及交付治理

- **D10**　[真实波形读取](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/mini_wave_vcd.cpp#L82-L87) 只接受已核验且不超过 16 MiB 的 VCD。连续采样和事务轨迹降级有测试。D05 能交给外部查看器的 FST/USDB 不等于内置切片。按契约 D 仍缺 UVS/FST 的内置切片证据。建议补读取器与跨格式同窗口对照，或明确阶段仅接收 VCD，保留超限、缺信号、时间精度不符时的提示。
- **契约 F**　[覆盖合并](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/coverage_merge.cpp#L116-L145) 已有九维身份与 seed 原文、十进制、域、后端请求和观察值。[独立清单](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/manifest.cpp#L64-L91) 仍只接收十个属性的 v1 输入。按 `manifest_contract.py` 构造合法输入后，单加 `project_id` 被拒绝，seed 取 `4294967296` 或字符串 `"0009"` 也被拒绝。越界拒绝本身正确，未发现这条路径静默截断。建议保留 v1，补版本化外层记录或映射测试，验证清单、缓存、聚类和合并能追溯同一任务并保留 seed 原文；现有证据不足以宣布全链路一致。
- **计划统计**　执行计划第二节实际为 A–F 六个契约，第三节的唯一批次按波次为 3、4、4、3、2，合计 16。标题分别写五个、17 个。V01/V02 跨批次复验，独立 ID 仍为两项。建议下次维护标题时一并校正，避免派工和计数偏差。

## 3. 本次复核方法与实测

Linux x86_64，2 个 CPU 配额，GCC 14.2、C++20、CMake 3.31.6、Ninja、Python 3.12、pyslang 12.2、Icarus/VVP 12.0、Verilator 5.054。Qt 配置使用 6.8.2。交付和规划分别在独立工作树核对。无 Qt CLI 的 `ldd` 仅见系统运行库，未链接 Qt。未覆盖 Windows、EL7、真实商用工具或现场设计师操作。

| 本次复核层次 | 结果与边界 |
|---|---|
| 无 Qt，class 关闭，显式启用 E07 | CTest 运行 79 项，**78 通过，1 超时，0 跳过**，总墙钟 240.06 秒。native 60/61、sv_component 6/6、legacy_compat 12/12。唯一超时为 events_contract |
| Verilator 扩展抽测 | 已核实 5 项通过，分别为 `code_coverage_actual`、`p08_class`、`p06_id_order_actual`、`s12_burst_actual`、`p07_multiclock_actual`。仅计已完成且通过的测试，选定命令见下方，未全量运行 197 项。 |
| 本地独立脚本 | M01 的 `ai_privacy_actual.py`（无 UI 参数）和 `ai_privacy_tls_actual.py` 在回环 HTTP/TLS 上通过，未调用外部模型。M03 的 `ai_draft_actual.py` 在独立目录只放 pyslang 及 nanobind_backend 后通过。初用整个 site-packages 超过 2048 条目上限，仅放 pyslang 又缺其依赖。建议在 CI 明确解析器依赖目录。 |
| E03 百万行 | 无优化、并发负载下触发 [240 秒上限](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/CMakeLists.txt#L140-L141)。使用相同输入生成逻辑与断言，将测试、事件解析、摘要三个编译单元单独以 `-O2` 编译，链接原静态库，退出码 0。1,000,000 行事件，364,555,742 字节，冷加载 38.815 秒，RSS 增量 12 KiB，首错序号 6，保留 38 拍，失败计数 2，4,000 次热查 P95 为 0.000036 ms。该值是 [内存索引访问](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/tests/events_contract.cpp#L139-L176) 的计时，受计时器分辨率影响。优化复测不能抹去初次超时，也不能推算完整 GUI 性能 |
| D10 微波形 | `mini_wave_contract` 两轮热索引取较高 P95，16/64/128 信号分别为 0.1574/0.5155/0.9028 ms。`mini_wave_actual_vcd` 三档均低于 0.46 ms。这里只测[数据模型](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/tests/mini_wave_contract.cpp#L24-L54)，首错窗口绘制需另看 [Qt 绘制计时](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/tests/mini_wave_ui.cpp#L180-L194) |
| Studio 与现场指标 | 已核对源码、注册条件与测试路径，尚未取得完整 Studio 回归结果。未据静态检查推断热复测、窗口绘制或设计师操作达标 |

### 复跑入口

从交付快照根目录运行。以下为等价配置示例，依赖工具须在 PATH，`IVL_BASE` 指向 Icarus 后端模块目录，`SLANG_ROOT` 指向隔离的解析包目录。测试清单可由下列三个构建目录的 `svut-test-inventory.txt` 核对。扩展测试复用了同一源版本的无 Qt CLI，仅对选定名字取证，不据此声称完成整套扩展构建。

```bash
common=(-G Ninja "-DPython3_EXECUTABLE=$(command -v python3)")
e07=("-DSVUT_E07_IVERILOG_NATIVE=$(command -v iverilog)" "-DSVUT_E07_IVL_BASE=$IVL_BASE"
     "-DSVUT_E07_VVP_NATIVE=$(command -v vvp)")
cmake -S . -B cli "${common[@]}" "${e07[@]}" -DSVUT_GUI=OFF -DSVUT_CLASS_BENCH=OFF
cmake --build cli -j2
ctest --test-dir cli -j2 --output-on-failure --output-junit "$PWD/cli.xml"
g++ -std=c++20 -O2 -I native native/tests/events_contract.cpp native/sim/events.cpp \
  native/core/digest.cpp cli/libsvut_sim.a cli/libsvut_core.a -pthread -o cli/optimized-events
cli/optimized-events "$PWD/cli/optimized-data"
cmake -S . -B ci "${common[@]}" -DSVUT_GUI=ON
cmake -S . -B full "${common[@]}" "${e07[@]}" -DSVUT_GUI=ON -DSVUT_CLASS_BENCH=ON \
  "-DSVUT_TEST_PYSLANG_DIR=$SLANG_ROOT" "-DSVUT_VERILATOR=$(command -v verilator)" \
  "-DSVUT_VERILATOR_COVERAGE=$(command -v verilator_coverage)"
for b in ci full
do
  awk '/^REGISTERED /{print $3}' "$b/svut-test-inventory.txt" | LC_ALL=C sort > "$b/tests.txt"
done
LC_ALL=C comm -13 ci/tests.txt full/tests.txt
cmake --build full -j2 --target svut
ctest --test-dir full --output-on-failure -R '^(code_coverage_actual|p08_class|p06_id_order_actual|s12_burst_actual|p07_multiclock_actual)$'
```

### 原 43 项的保留与抽查

下表按主表编号分组，合计 43 项。[旧版交付目录](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/docs/delivery) 与基线相同。列出的测试为本次通过的相关检查，部分只覆盖组件。旧桌面和正式工具路径仍要随版本回归。

| 原编号 | 数量 | 本次检查范围 | 后续联查 |
|---|---:|---|---|
| B01 | 1 | GCC 构建、cli_help、installed_native | Studio、跨平台安装 |
| T01–T03 | 3 | fault_lab 的隔离变异、标志与退出码 | 正式 TB 同一故障矩阵 |
| F01–F06、O01–O04 | 10 | field_contract、obligation_contract、observer_contract 与三个 legacy parity | P08 取消分母、F10、末拍与四态 |
| A01–A04 | 4 | audit_contract、e01_contract | 保留旧审计语义，另修正式资格 |
| R01–R03、I01–I06 | 9 | manifest_contract、import_integration、bind_contract、impact_contract、transactions、draft_trial | R03 原样和当前重跑、Studio 冲突提示 |
| D01–D02、D06–D07 | 4 | triage_contract、triage_history、events_identity | 桌面首错、历史和大组调度 |
| P01、P03–P05、S10 | 5 | flow_contract、timing_drag_contract | 时序预览、固定与弹性同工程回归 |
| S01–S04、S06、S08–S09 | 7 | scenario_vectors、scenario_replay、vectors_contract | 编辑器回放与通用 DUT 联动 |

## 4. 47 项开发需求逐项追踪

每行链接对应提交的实现。测试名后 **✓** 表示本次相应 CTest 通过，**超时** 保留初次结果，**脚本** 表示独立脚本验证，**待** 表示未取得该测试的完整复跑结果。末列同时说明已核对范围与仍需核实的验收边界。一个脚本可能覆盖多个 ID，不能按行累加测试数。任一单项的开发结论均不代替主审。

### Wave 1

| 批次 · ID | 需求与实现 | 测试取证 | 对照结论与复核重点 |
|---|---|---|---|
| W1.1 · **B02** | [单栈收口与旧生成器冻结](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/tools/check_legacy_freeze.py) | `legacy_freeze` ✓<br>`installed_native` ✓ | 原生成器冻结与安装态 CLI 可用。CI 漏列未注册测试，详见 2.4。另核对安装态 Studio。 |
| W1.1 · **E01** | [无 Qt 判定库](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/judge.cpp) | `e01_contract` ✓<br>`audit_contract` ✓<br>`e01_entry_parity` 待 | 旧审计 117 组和退化探针 16 组均通过，CLI 动态依赖无 Qt。资格传播与汇总反例见 2.1–2.3。 |
| W1.2 · **E06** | [声明式统一验证工程 IR](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/core/project_ir.cpp) | `project_ir_contract` ✓<br>`project_ir_rollback` ✓<br>`project_ir_formal` ✓<br>`project_ir_studio` 待 | 迁移、权属、回滚、嵌套 filelist 和 clk_b 下降沿生成有检查。L0 之外仍需实测 driver、monitor 和 SVA 在目标边沿一致。 |
| W1.2 · **E03** | [有界事件存储](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/events.cpp) | `events_contract` 超时<br>`events_identity` ✓ | 百万行与早首错见性能表。身份、分域、重复任务及 seed 原文要与截断独立验证。 |
| W1.3 · **P08** | [弹性握手协议并入主干生成器](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/core/elastic_protocol.cpp) | `p08_contract` ✓<br>`p08_fourstate` ✓<br>`p08_class` ✓<br>`p08_studio_tagged` 待<br>`p08_studio_untagged` 待 | 51 例覆盖 1/8/100 拍、超时、静默 RM、标签和取消。16 种四态控制组合只有 1 种消费。适配结果资格错误见 2.1。 |
| W1.3 · **S13** | [通用 DUT 场景绑定与正式 TB 集成](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/core/generic_scenario.cpp) | `generic_scenario_contract` ✓<br>`generic_scenario_formal` ✓<br>`generic_scenario_editor` 待<br>`generic_scenario_tagged_replay` 待 | 五类 DUT 的绑定、布局和向量检查已跑。formal 本次为静态 L0，需逐例补正式动态回放和 GUI/CLI 字节对照。 |
| W1.3 · **D08** | [回归聚类与历史差异接入 Studio](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/triage.cpp) | `triage_contract` ✓<br>`triage_history` ✓<br>`triage_studio_large` 待<br>`triage_studio_sparse` 待 | 历史可比与缺测分列。Studio 复核重点为 2011 项分 6 组、2010 个重试键、2005 成员组，以及稀疏调度不扩成笛卡尔积。 |

### Wave 2

| 批次 · ID | 需求与实现 | 测试取证 | 对照结论与复核重点 |
|---|---|---|---|
| W2.1 · **D03** | [值和差异位查看](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/event_values.cpp) | `event_values_contract` ✓<br>`event_values_ui` 待 | 多位宽、混合 X/Z、掩码和 Q 格式有组件对照。核对最高差异位和未知值不显示误导十进制。 |
| W2.1 · **D04** | [事务时间轴](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/event_timeline.cpp) | `event_timeline_contract` ✓<br>`event_timeline_ui` 待<br>`event_timeline_paths` 待 | V2 事务索引区分复位代次、通道与 beat，计划和实测分列。界面须由缺采样状态正确返回首错。 |
| W2.1 · **U04** | [全局可信度与运行来源 HUD](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/gui/trust_hud.cpp) | `trust_hud` 待 | 验证改参数或 RTL 后旧 PASS 标明历史、差异原因可读，重跑另绑新修订。与 2.1 的资格传播联测。 |
| W2.2 · **D09** | [Packed Struct 与自定义位域解码](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/bitfield.cpp) | `bitfield_contract` ✓<br>`bitfield_ui` 待 | 64/128 位嵌套 CRC、跨字节及四态解析有对照。界面检查位域、总线、掩码三处联动和参数变化后的规则失效。 |
| W2.2 · **D10** | [Studio 内置轻量微波形视图](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/mini_wave_vcd.cpp) | `mini_wave_contract` ✓<br>`mini_wave_actual_vcd` ✓<br>`mini_wave_ui` 待 | VCD、连续采样、事务降级和游标有覆盖。性能拆分见第 3 节，格式与大小限制见 2.5。 |
| W2.2 · **E04** | [仿真后端能力声明与开源快跑闭环](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/backend.cpp) | `backend_quick_contract` ✓<br>`backend_quick_studio_parity` 待<br>`backend_quick_ui` 待 | Icarus ALU/RV 实跑及翻转、漏检、协议错和拒绝 L3 均有对照。日志再审出现越权，见 2.1–2.2。 |
| W2.3 · **D05** | [波形跳时与降级](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/wave_jump.cpp) | `wave_jump_contract` ✓<br>`wave_jump_tcl` ✓<br>`wave_jump_ui` 待 | 校验原始指纹、换算、手工降级与受控查看器参数。Tcl 协议验证不能证明现场 UVD、Verdi、GTKWave 真实跳时和信号载入。 |
| W2.3 · **U01** | [任务工作区和选择保持](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/gui/task_workspace.cpp) | `task_workspace_ui` 待<br>`view_state` 待 | 检查六阶段工作区跨页保留所选事务、切工程清空与全键盘操作。不得复用上一工程的定位。 |
| W2.3 · **E02** | [编译缓存解释](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/cache.cpp) | `cache_explain_contract` ✓<br>`icarus_cache_contract` ✓ | 实际编译、工具变化、运行向量复用、二进制不新鲜与并发均有检查。扩展到现场工具版本及编译开关后重核首因。 |
| W2.4 · **E08** | [RTL 修改感知与秒级热复测](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/gui/hot_reverify.cpp) | `hot_reverify` 待 | 核对原地写和原子替换、连续保存、接口变化分流、失败到完成的父子记录。夹具用 Icarus 受控适配，现场另测 1 秒与 10 秒界限。 |

### Wave 3

| 批次 · ID | 需求与实现 | 测试取证 | 对照结论与复核重点 |
|---|---|---|---|
| W3.1 · **F07** | [定点黄金计算](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/core/fixed_point.cpp) | `fixed_point_contract` ✓<br>`fixed_point_golden_binding` ✓ | 独立 Fraction 参考与生成 SV 对照。复核半 LSB、溢出、容差相等、未知输入及未声明截断的拒绝。 |
| W3.1 · **F08** | [离线黄金向量](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/golden_vectors.cpp) | `golden_vectors_contract` ✓<br>`golden_vectors_actual` 待<br>`golden_vectors_fixed_actual` 待<br>`golden_vectors_multibeat_actual` 待 | 区分键验证与动态消费。固定、弹性、多 beat 各跑乱序、缺键、重复、跨复位和剩余行，任一残留都须阻断。 |
| W3.1 · **F10** | [IR 驱动的内置协议与复位 SVA 库](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/core/sva_rules.cpp) | `sva_receipt_audit` ✓<br>`sva_rules_contract` 待 | 审计回执与实际触发分开。9 条规则分别列使能、禁用、正例、变异、无效拍及复位，二态执行不能替代四态或 Reactive。 |
| W3.2 · **P09** | [控制面 CSR 与数据面双通道协同](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/core/csr_protocol.cpp) | `csr_control_pure_actual` ✓<br>`csr_control_classes_actual` 待 | APB4 与 AXI4-Lite 物理正反例已跑。类环境另查 AW/W 顺序、部分写、失败写中止和 RM 生效后才发数据。 |
| W3.2 · **P10** | [常用外设行为级响应桩库](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/core/peripheral_responder.cpp) | `peripheral_responders_pure` ✓<br>`peripheral_responders_actual` 待 | Icarus 独立外设 36 例通过。自动连线后的 SRAM 冲突、字节掩码、越界、Req/Ack 与独立背压 seed 还需集成对照。 |
| W3.2 · **F11** | [外部脚本黄金模型桥接](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/script_golden.cpp) | `script_golden_process` ✓<br>`script_golden_actual` 待<br>`script_golden_ui_actual` 待 | 进程边界与采后比对分开验。审批须逐次绑定脚本、解释器及实参，超时、过期或缺行时不得先给正式 PASS。 |
| W3.3 · **S05** | [握手场景事件](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/core/scenario_events.cpp) | `scenario_event_audit` ✓<br>`scenario_events_actual` 待<br>`scenario_events_ui` 待 | 回执 17 组限制检查。动态复核阻塞 3 拍后第 5 笔覆盖、驱动/接受/完成计数、超时原因与可重放前缀。 |
| W3.3 · **S07** | [并行场景调度](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/core/scenario_events.cpp) | `scenario_parallel_actual` 待 | 核对两路汇合、资源冲突的行列、死锁与预算停止。用实际调度记录证明冲突在驱动前被拒绝。 |
| W3.3 · **P02** | [拖动输出延迟](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/core/output_beats.cpp) | `timing_drag_contract` ✓<br>`timing_drag_ui` 待<br>`timing_drag_runtime` 待 | 源码与 IR 预览、身份及只读边界已查。拖动第 2 输出时联查重复/非升序延迟、撤销、重载与第 1 输出义务。 |
| W3.3 · **U03** | [表格批量编辑](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/gui/bulk_table.cpp) | `bulk_table_ui` 待 | 核对矩形粘贴、尾制表符、冻结列、只读列和 100 行一次撤销。任一越界须整批无残留。 |
| W3.4 · **S14** | [手绘波形双向激励编辑](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/gui/scenario_wave.cpp) | `scenario_wave_ui` 待<br>`scenario_wave_actual` 待 | 覆盖目标为三视图同源、输出只读、20 拍拖动一次撤销、65536 拍分块、非法草稿禁导旧向量。 |
| W3.4 · **U05** | [五大经典芯片模块 Blueprint 引导](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/blueprint.cpp) | `blueprint_early_contract` ✓<br>`blueprint_full_contract` ✓<br>`blueprint_early_ui` 待 | 五个样例均有正常与故障路径，CLI 生成、预览和 L1 实跑有证据。新用户三步完成率和移交用时留给 V02。 |

### Wave 4

| 批次 · ID | 需求与实现 | 测试取证 | 对照结论与复核重点 |
|---|---|---|---|
| W4.1 · **E07** | [参数化配置矩阵扫描](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/parameter_sweep.cpp) | `parameter_variant_contract` ✓<br>`parameter_sweep_contract` ✓<br>`parameter_sweep_ui` 待 | 实跑 3×2×2，覆盖 W8/33、DEPTH=1、PIPE=0、分组失败隔离、预算、取消与恢复。另核过滤项不进入成功分母。 |
| W4.1 · **R04** | [失败序列缩减](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/sequence_shrink.cpp) | `scenario_shrink_actual` 待<br>`sequence_shrink_ui` 待 | 对 50 拍实错验证保留初始化、复位和相对签名。记录异因拒绝、剩余预算、局部最小与原序列可恢复性。 |
| W4.1 · **E05** | [团队失败证据包](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/evidence_bundle.cpp) | `evidence_bundle_actual` 待<br>`evidence_bundle_panel` 待 | 三档包须异地解包核验；扫描日志、宏、绝对路径与凭据，缺附件时保留历史原判并降低复现资格。 |
| W4.2 · **C01** | [激励分布漏斗](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/coverage_capture.cpp) | `coverage_raw_scan_contract` ✓<br>`coverage_funnel_actual` 待<br>`coverage_funnel_fixed_actual` 待 | 原始字节变动与上限已有检查。核对 100/70/60 分段、取消、多输出同单位及零分母不显示满覆盖。 |
| W4.2 · **C02** | [场景覆盖点](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/core/scenario_coverage.cpp) | `coverage_raw_scan_contract` ✓<br>`coverage_funnel_actual` 待<br>`coverage_funnel_extensions_actual` 待<br>`scenario_coverage_panel` 待 | 按输入激励和实际完成比较分列；检查交叉、序列、非法、忽略、豁免及点击首个命中事务。 |
| W4.2 · **C05** | [RTL 代码覆盖率源码反标视图](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/code_coverage.cpp) | `code_coverage_actual` ✓<br>`code_coverage_ui` 待 | 已实跑 Verilator 双实例行、分支和翻转，另有 LCOV、文本、过期与混版检查。FSM 文本适配不等同于 UVS 实导。 |
| W4.3 · **C03** | [缺口定向用例](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/coverage_gap.cpp) | `coverage_gap_actual` 待<br>`coverage_gap_code_actual` 待<br>`coverage_gap_panel` 待 | 分开功能缺口和代码缺口；预览前后原 SV 不变，冲突/不可满足和未实跑建议不得关闭缺口。 |
| W4.3 · **C04** | [可合并回归摘要](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/coverage_merge.cpp) | `coverage_merge_actual` 待<br>`coverage_merge_adapters` 待<br>`coverage_merge_ui` 待 | 核对可比身份、同 run 去重、混版并列与缺测分母。跨清单原始 seed 和身份贯通另见 2.5。 |
| W4.3 · **U02** | [窄屏与缩放](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/gui/window.cpp) | `layout_responsive` 待<br>`u02_matrix_actual` 待 | [矩阵脚本](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/tests/u02_matrix.py#L1-L44) 定义 12 个逻辑尺寸组合、4 个物理 4K 配置、1 个混合屏组合。需核重跑与定位，虚拟屏测量应与实机分列。 |

### Wave 5

| 批次 · ID | 需求与实现 | 测试取证 | 对照结论与复核重点 |
|---|---|---|---|
| W5.1 · **P06** | [按 ID 乱序匹配](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/id_order_evidence.cpp) | `p06_id_order_actual` ✓<br>`p06_form_ui` 待 | 实测按 ID 匹配。关注 B1/A1/A2 合法返回，对同 ID 越序、未知、深度与重用违规分别报因。 |
| W5.1 · **P07** | [多时钟观察](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/multiclock.cpp) | `p07_multiclock_actual` ✓<br>`multiclock_ui` 待 | 核对非整数频比、相位偏移、独立复位代次与全局时间的样本关联。观察结果不可用作 CDC 签核。 |
| W5.1 · **S11** | [寄存器行为模板](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/core/csr_generator.cpp) | `csr_behavior_pure_actual` ✓<br>`csr_behavior_classes_actual` 待 | APB4、AXI4-Lite 分别有 16、17 组物理检查。联查共享字段定义、W1C、读清零、保留位、非法访问及字节选通。 |
| W5.1 · **S12** | [突发边界模板](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/core/burst_protocol.cpp) | `s12_burst_actual` ✓<br>`s12_studio_ui` 待 | 核对 AXI 子集的最短与最长 burst、4 KiB 边界、WSTRB、独立停顿、早发/缺失 LAST 的 beat 与 ID 定位。 |
| W5.1 · **F09** | [C++ 模型适配](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/core/dpi_model.cpp) | `dpi_model_actual` 待<br>`dpi_model_proof` 待<br>`dpi_model_panel_ui` 待 | 需用独立 SV 对照宽总线、四态、跨复位与多实例，并验证 ABI 版本、缺库、异常隔离及复现清单。 |
| W5.2 · **M01** | [离线隐私配置](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/ai_privacy.cpp) | `ai_privacy_actual` 脚本<br>`ai_privacy_tls_actual` 脚本 | 核对白名单、默认断网、预览取消与实际发送字节、重定向和代理。仅用本地回环服务，不外发工程。 |
| W5.2 · **M02** | [引用式诊断](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/ai_diagnosis.cpp) | `ai_diagnosis_actual` 待<br>`ai_diagnosis_panel` 待 | 从真实 run、原始事件、文件行号反查引用。删证据时不得编造周期、确认根因或改判。 |
| W5.2 · **M03** | [测试与断言草稿](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/ai_draft.cpp) | `ai_draft_actual` 脚本<br>`ai_draft_panel` 待 | 以故意错误的 DUT 和独立规格检查草稿。拒绝纯正例、语法错、无确认写入及 DUT 自证。 |
| W5.2 · **M04** | [覆盖缺口建议](https://github.com/MingleChan/gen_sv_ut/blob/41ff290ce9641299b87651e1317af728a600f7a1/native/sim/coverage_suggestions.cpp) | `ai_coverage_suggestions_actual` 待<br>`ai_coverage_suggestions_ui` 待 | 对照 RTL 变更与未覆盖点，验证候选去重、执行、命中、无法验证四类状态；建议本身不得增加分子。 |

## 5. 现场验收与重新提审条件

| 现场项 | 现状 | 必须补齐的记录 |
|---|---|---|
| V01 · P0 | 待现场。未获得授权 UVS/UVD 双轮数据 | 首轮以 demo_alu 跑正常、漏检、同 X/单侧 Z、多发/漏发、迟发、末拍、复位、静默 RM、掩码、未触达、旁路、超时。二轮叠加 IR、P08、S13、F10、SVA Reactive 和跳时。逐例保留版本与参数、输入摘要、日志、波形、JSON/JUnit、桌面对照和任务身份。正常误报、故障漏报、损坏放行、越权签核四列均须为 0 |
| V02 · P1 | 待现场。没有五位设计师的原始试点记录 | 至少五人平衡新旧版顺序，分别用样例与自有 DUT。记录人工时间、工具时间、求助、成败、独立完成率、中位与最慢值。目标为 Blueprint ≤3 分钟、自有 DUT ≤5 分钟、首错 ≤30 秒、移交 ≤2 分钟、感知 ≤1 秒、预热复测 ≤10 秒。第二阶段补 CSR、模型、扫参、覆盖和证据包 |

**建议复核顺序**

1. 先处理 2.1–2.3。给判定库增加来源缺失、损坏和等级不匹配的反例。用同一对输入核对 JSON、HTML、Studio、回归尾行和退出码。保留旧版 117 组字段判据。
2. 补齐 2.4 的测试清单差集和实跑分层，单独复核无优化超时与发布配置的性能。完成尚未取证的 UI、动态类环境、脚本模型和覆盖闭环，记录每个包的代码版本、环境、命令、预期、实测及失败重试。
3. 按 49 行排期回填开发侧证据索引，分别标明组件、集成、现场及主审状态。已核验的包可以单独提审。V01/V02 在取得现场证据前维持待验，不作为已完成数上报。
