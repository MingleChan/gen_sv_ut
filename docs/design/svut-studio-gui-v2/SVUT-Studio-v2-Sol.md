# SVUT Studio 原生工作台 V2 ｜ GPT‑6.2 Sol 编码与验收计划

**评审版 · 未实施**　审阅分支 `refactor/native`，HEAD `4221dda7735e74c1e668211b5b8d311a7247d2ce`。下表是实施索引。P 为随附 PDF 和 HTML 评审稿页号，C 为第 8 节提交编号。代码定位均相对本次 HEAD，第 8 节中新增的文件和类型属拟议路径。表内验收均为将来动作。

## 1　需求与证据对照

|需求及稿页|旧 Python 与原生现状，含证据|目标交互|影响文件、类和入口|自动化与实机验收|
|---|---|---|---|---|
|1 · 开工程 P01、23|`gui/desk.py:build` 组合摘要。`native/gui/window.cpp:18,594` 先 Ports，`native/gui/project_io.cpp:perform` 换工程再选 Ports|首项概览，第一屏暴露上次失败、配置状态、下一步。保留参数与同步提示|`native/gui/editor.hpp:Page`、`native/gui/window.cpp:navigationOrder, Window::selectPage/showPage`，`native/gui/project_io.cpp`，拟 `OverviewPage`|C01–02，启动、换项目、刷新不同断言。真实桌面只用鼠标打开失败行|
|1 · 工程命令 P01–03|`gui/desk.py:build` 有工作台快捷操作。`native/gui/projects.cpp:217–289 initProjectMenu` 同时建菜单与侧栏快捷按钮。`native/gui/window.cpp:initEditing` 工具过密|顶部文件、编辑、工程、验证、视图、帮助。源文件操作只有一套 QAction，左下不重复|`native/gui/projects.cpp:editSource/searchSource`、`native/gui/workspace.cpp:updateLayout`、`native/gui/window.cpp:Window`|C02，`native/tests/project_tools.cpp` 验三源文件、最近工程、恢复、剪贴板及快捷键|
|1 · 方向、用途、长名称 P02–03、24|`gui/workbench.py:role,ports` 用命名启发及列筛选。`native/gui/window.cpp:438–439,showPage` 搜索宽 125–215，角色仅时钟、复位、信号，声明常驻|搜索伸展，分列方向、位宽、用途、依据，完整声明到详情。推断不落工程|`native/gui/window.cpp:Rows,Search,Grid`、`native/gui/editor.cpp:portNames`、`native/gui/quick_values.hpp:packedWidth`，拟 `PortCatalog`|C03–04，长输入、输出 valid、inout、无参数值，刷新后配置哈希不变。800×560 手查|
|2 · 两个作用域 P04–06|`gui/conditions.py:ConditionEditor` 页内重绑。`native/gui/workspace.cpp:115 signalsMenu` 为对话框。`native/gui/window.cpp:showPage` 已是“指令／输入拍数／输出延迟／首拍条件”，没有边沿列|首拍与全局采样各有编辑框，共用符号条、候选和独立撤销。时序图可切回|`native/gui/window.cpp:initEditing/change`、`native/gui/studio.cpp:TimingView`、`native/core/workbench/protocol.cpp:patch_protocol`|C05，`native/tests/quick_config.cpp`、`tests/test_quick_edit.py:test_instruction_click_merge_generation`，回读 beat 与 vif 作用域|
|2 · 只读候选 P04|`gui/conditions.py:open,click` 首拍用 in_sigs，采样用 all_sigs，点击插入。Qt 用 QStringListModel 和 activated，采样初始为所有非主时复位信号，排序还混入 opcode、ready。`native/gui/project_io.cpp` 补全传 false|两处候选与补全统一输入白名单，只有 vld 类提到前面，双击名称或按钮只插一次。保留手写历史表达式|`native/gui/workspace.cpp:sampleSelection/signalsMenu`、`native/gui/editor.cpp:completeExpression`、拟 `ConditionPanel`|C04–05，实际鼠标双击、F2、Del、粘贴、拖放、光标失焦、重复刷新、输入法|
|2 · 显式生成 P05–06|`gui/conditions.py:sampling_expr,combine,SamplingDialog` 与 `native/gui/workspace.cpp:asSampling,combine` 都有组内 OR/AND、连接旧值、默认替换|选择明确范围，默认保留，预览后才写采样；无法安全转换则整组拒绝|`native/core/workbench/protocol.cpp:signals_in,models,patch_protocol`，拟 `native/core/workbench/conditions.cpp`|C05，矩阵覆盖空、重复、混合优先级、互斥、未知信号及一次撤销|
|3 · 合法下拉、可改 P07–08|`gui/app.py:_build_tables` 与 `gui/helpers.py:stim_buttons` 有快捷值。`native/gui/editor.cpp:Delegate::createEditor` 是 QLineEdit + QCompleter，不能保证从合法值选择。`native/gui/window.cpp:initEditing` 批量用 QDialog|可搜索下拉、已配置原位编辑、批量全有或全无，范围和概率各一按钮|`native/gui/quick_values.hpp:stimulusPresets,portValue`、`native/core/workbench/stim.cpp:constraints,preview_stimulus,write_stim`|C06，8/16/宽向量、未知宽、区间合并、补零、概率权重、预览和 SV 一致|
|4 · 页内新增与继承 P09、31|`gui/app.py:445–472` 自定义信号对应 `gui/popups.py:edit_custom`。`native/gui/editor.cpp:209–227,432–450` 的“信号覆盖”同读写 `custom`。`native/gui/window.cpp:alterRows,caseEditor` 先插空行再弹窗|统一为自定义信号，显示来源、局部设置、恢复继承。未提交新增不进模型|`native/core/workbench/resolve.cpp:custom_values`、`native/core/workbench/patch.cpp:assignments,patch_custom`、拟 `CaseForm`|C07，`tests/test_live_sync.py:test_inherited`，父类变化、复杂代码、重名与取消|
|4 · 运行当前与多选 P13–16、25、29|`gui/workbench.py:results.run` 的 `names or available` 可回退全部，jobs 默认 1，1–64，并检查旧 Makefile。Qt `native/gui/simulation.cpp:simulate` 主要靠输入列表|单项看当前行，多选看明确集合，空选不默认全跑。显示乘积，保留连续种子，排队取消|`native/gui/window.cpp:openRun` 局部回调、`native/gui/simulation.cpp:Session`、`native/sim/regress.cpp:uniqueWords,regress`|C12–14，含跨过滤、隐藏选择、重复种子、取消及许可证释放|
|5 · 模型归属 P10–12|`gui/popups.py` 按 case_row 编辑 rm_code。`native/gui/editor.cpp:editCase`、`native/gui/window.cpp:refreshDetails` 归用例。`native/gui/rm_completion.cpp:RmCompletion` 已有 150 ms、Tab/Enter 和 IME 防护|只有指令有编辑器，用例只读同一文本，双向返回。来源细化到文件与定义类|`native/gui/studio.cpp:highlightSv`、`native/gui/editor.cpp:completeRm`、`native/core/workbench/defaults.cpp:default_code,rm_template`，拟 `RmCodeView`|C08、C11，`native/tests/rm_completion.cpp` 与 `rm_identity` 保持，预览无修改路径|
|5 · 分组与换绑 P20–22、26–28、32|`gui/patcher.py:apply_all` 与 `native/core/workbench/patch.cpp:generate,patch_cases` 按 TC 输出。`native/core/workbench/code.cpp:191–198` 仅一个注册且同名路径带标记才属 GUI。`native/core/workbench/resolve.cpp:cases` 还解析外部共享类|一指令一稳定文件、一份模型定义，各 TC 分别注册。旧项目只读分析，先验证隔离副本|`native/core/workbench/detail.hpp,code.cpp,resolve.cpp,sync.cpp,patch.cpp,stim.cpp:patch_includes`，`native/core/update.cpp:plan_generation`|C08–11、C16，新增 v5 夹具，保留 `native/tests/workbench.py:roundtrip,external,ordering,builtin`。真实 UVS/UVD 为切换前置|
|6 · 版本与确认 P14、20–23|`gui/app.py:prepare,run_make` 有生成路径。`native/gui/project_io.cpp:process,perform` 区分 Draft/Preview/Apply。`native/gui/review.cpp:Pending::prepare/restore/review` 有共享确认和恢复|已同步可信工程一键启动；脏、草稿、磁盘变化分别提示，审阅提交固定字节，取消零写|`native/gui/workspace.cpp:updateVersion`、`native/gui/simulation.cpp:diskNotice`、`native/core/transaction.cpp:ProjectTree::commit`|C10、C12，`native/tests/review.cpp,transactions.cpp`，同大小替换、备份变化、取消后字节与时间戳不变|
|6 · 编译与重放 P15–19、25|`gui/workbench.py:rerun,retry`；Qt `native/gui/simulation.cpp:inspectBuild,enqueue,runNext` 已核验普通构建并逐对 debug。旧审查 `docs/NATIVE_RELEASE_REVIEW.md` 针对 8123b52|抽离模态生命周期，普通复用必须有证据。失败调试保留精确对及原证据|`native/sim/inputs.cpp:fingerprint,executable_id`、`native/sim/cache.cpp:compile`、`cmake/embed.cmake`、`templates/sim/Makefile.tpl`|C12–15，`native/tests/simulation_reuse.cpp,simulation_replay.cpp` 和真实工具分开签字|
|6 · 真实失败拍 P17–18、30|`gui/diagnostics.py:issues,Diagnostics.jump` 支持日志定位。`native/gui/diagnostics.cpp:RunRecord::parse,Diagnostics::failureContext` 写明未采集；`templates/tb/env/dut_scb.sv.tpl:150–155` 只给事务号、输出序号和时间|无可信字段显示“未采集”。有证据才定位输出采样轴，保留日志原行|`native/gui/diagnostics.hpp:Issue,RunRecord`、`native/gui/studio.hpp:TimingView`、拟模板采集协议|C15，`native/tests/simulation_replay.cpp` 的 failure_diagnosis 和异常日志；真波形复核|
|6 · 当次与历史 P17–19|`gui/workbench.py:results.refresh` 持有 last/previous_regression。Qt `native/gui/diagnostics.hpp:RunRecord` 内存历史，`native/gui/project_io.cpp` 换根清 lastRun。现有回归可覆写同名日志|运行页管进程；历史只读、跨重启，按快照比较，原证据失效时禁止误链|`native/gui/diagnostics.cpp:selectLog,rememberSelection`、拟 `RunStore,HistoryPage`|C14，重复运行、缺失文件、名称复用、>2000 行和前导零 seed|
|7 · 每表菜单和偏好 P02–04、23–24、29|`gui/workbench.py:ports.context` 有行菜单，`gui/table_controls.py:CellControls` 有可见操作。`native/gui/window.cpp:638,744` 清筛选、列设 128，`Grid::fit` 再调最后列|按行能力生成菜单，按表和稳定列 ID 保存，缩放不污染宽屏布局|`native/gui/window.cpp:Grid,Rows,Search`、`native/gui/diagnostics.cpp:grid`、`native/gui/review.cpp:DiffView`、拟 `ViewStateStore`|C03、C16，`native/tests/layout.cpp,desktop.cpp`，刷新、切页、换项目、重启逐项验|
|7 · 主题与响应 P03、17、18|`gui/desk.py:theme,adjust_fonts`；`native/gui/workspace.cpp:updateLayout` 在宽 <1050 时隐藏详情，`native/gui/studio.cpp:styleStudio` 负责样式|窄窗保留搜索与主操作，详情下移，主题共用布局|`native/gui/studio.hpp:sizeForScreen`、`native/gui/workspace.cpp:Window::resizeEvent`，拟 `StudioPalette`|C02、C16，800×560、125/150/200% DPI、中文输入法、真实 Windows 与 EL7|
|发布边界|`tools/package_native.py:EL7_SYSTEM,linux` 当前将多种 xcb/xkb 列为系统，显式带 cursor。`tools/check-el7-abi.sh` 查符号版本。xcbfix1 属于现场包|同一源码提交的两平台候选，EL7 包内补齐闭包，保留 EDA 环境|`tools/verify-el7.sh,verify_native_archives.py`、`native/tests/package_smoke.py,el7_runtime.sh`|C17 与末节。无现场证据不判通过|

## 2　基线与设计依据

- 工作区原检出 `/workspace/gen_sv_ut` 是 `work`，指向 `origin/main` 的 `ddfe5d4935e547e8c320a8f41a4ef40aad4f036f`。未切换它。在独立目录 `/workspace/scratch/native` 核对 `git ls-remote origin refs/heads/refactor/native`、`git rev-parse HEAD`、`git log 57e048c..HEAD`、`git diff --stat 57e048c HEAD`。仅多 `4221dda docs: archive first native GUI review draft`，只新增 `docs/design/svut-studio-gui-v1-review.pdf`，569832 字节。应用源码等同 `57e048cf5815142d351a3f81f203b1c89cb5be88`。
- 本次只读代码、示例、测试与设计材料，未构建或运行应用，未执行仓库测试、未改源、提交、推送、打包。用户提供的现场事实是 CentOS 7 xcbfix1 已打开 GUI 并调用真实 UVS/UVD。未取得该包、补丁清单、校验和、具体目标机库清单、商用工具与许可证、真实项目或 Windows 桌面。无法由旧包证明新生成规则或仓库打包脚本已通过。历史文档的早期缺陷以本 HEAD 代码和测试为准。
- P01–32 为同一合成工程的任务状态，非程序截图，也非按页码连续写入。公开 `examples/demo_alu.sv` 为两周期、W=16、opcode 0 加法和 1 异或。合成 `alu_lab` 额外加 8 位 `issue_queue_request_trace_tag_i`，7 入 3 出。三个业务用例之外另保留 `tc_sanity`。`examples/increment.sv`、`examples/build.py:build` 是独立回归参考，后者改写示例输出的 `tb/env/dut_rm.sv` 中 rm0 区域，不可当分组实现。
- 阅读路径建议：开工程 P01 → P25 或 P13 → P15–16 看停止分支；P01 → P18 → P30 看有记录的定位，P19 → P17 看无记录的定位；P09 → P10 → P11–12 → P14 → P21–22 看共享模型；P20、32 是旧组织与冲突分支；P26–28、31 是独立编辑副本。R016 中止，R017、R018 各 3 通过 1 失败，R018 才有合成采集字段。演示故障按 seed 102 注入，未断言公开 ALU 存在该故障。
- 离线 HTML 单文件用页码、方向键和“标出可点击处”评审指定路径。P04 可试光标插入，P05 可切换合并方式，P07–08 可点预设看 SV，P13 右击第二行。其余示意控件没有完整编辑器后端，页面之间只演示指定状态，不提交、执行或保存真实数据。

### 2.1　原稿逐页处理记录

|旧页|实际所见|本稿决策|
|---|---|---|
|1|概览四步卡、下一步横幅、最近操作重复|P01 以“上次失败”或最先阻塞的任务为主入口，任务表保留深链|
|2|搜索挤成两行；声明与右键混在右栏|P02–03 伸展搜索、独立来源列、右键锚定选行，窄屏详情下置|
|3|列名“指令/事务”、采样边沿，候选出现 clk、rst_n、输出 ready，只见首拍|P04–06 保留现有拍数与延迟，分开写两种条件；候选按输入过滤|
|4|“更多策略”、范围权重混用，示意 dist 区间看不出概率含义|P07–08 单独的范围集合与 1 位概率，写入方式和实际 SV 同屏|
|5|用例页有 RM 编辑和保存；恢复默认与自定义的边界不清|P09–12、31 用例仅预览，指令拥有算法，来源与恢复继承独立显示|
|6|12 项总数只列四行，详情出现“第 3 拍”，未展示证据链|P13–19、30 用可核对的 2×2 数据，缺证据时不开放拍定位|
|7|深色运行稿沿用推断拍，缺窄窗样例|P17 深色缺证据，P18 浅色有证据。P03 另画真实 800×560 逻辑窗口|

## 3　工作台、表格和偏好

### 3.1　窗口与状态所有权

实施目标仍为 C++20、Qt 6.2+ Widgets、Concurrent、Test。继续让 `svut_core` 不依赖 Qt。`CMakeLists.txt` 中核心文件进 `svut_core`，桌面文件进 `svut_desktop`。下文无对应现有文件的新组件都是**拟新增**，不代表已存在。首选渐进替换 `Window` 内部共享单表，导航先保留 `Page` 旧数值并追加 Review、History，Issues 从概览同步提示和审阅页访问，旧 Regression 映射至 Run。用稳定 pageKey 映射，消除 `page>=Instructions && page<=Cases` 等区间假定。不要用导航行号当枚举。

|拟议对象和位置|持有状态|改变、读取与释放|
|---|---|---|
|`native/gui/project_session.hpp ProjectSession`，由 Window 持有|root、epoch、已读 document、caseIdentities、工作图、QUndoStack、stale、dirty、draft、pending|Open 成功后原子换根；失败保留旧图。Poll 带 root/epoch/revision/编辑代次，迟到结果丢弃。Draft 成功才置 clean，仍显示待回写。Apply 回读后更新基线|
|`native/gui/pages/` 各页 QWidget + `QStackedWidget`|输入焦点、草拟表单、选中 ID、QSplitter、独立代理。指令和 TC 使用不同模型|切页只切控件和选择，不销毁未提交输入。离开表单可暂存工作区，错误显示在原字段。换根前页内选择保存草稿、导出、放弃或取消|
|`native/gui/view_state.cpp ViewStateStore`|表和分栏状态，按页、表、布局档、项目分层|仅显式用户操作写入，短防抖 250 ms，离页、刷新前和退出强制 flush。应用布局时阻断保存信号|
|`native/gui/run_controller.cpp RunController`，生命周期长于页面|唯一活动请求、QProcess、核验任务、进程组、normalBuild、停止标记、replay 队列|运行中切页继续收输出；禁止同根并发写入与二次启动。运行中换工程或退出给“回到任务／停止并等待”，不得析构仍在运行的进程|
|`native/gui/run_store.cpp RunStore`|本地只读运行快照和证据索引，当前请求另存|开始先保全会被覆盖的历史，结束或中止封存。切根仅卸载视图，不删记录；数据目录不可写时给出降级提示和导出|
|`native/core/workbench/graph.hpp` 领域图、适配器|分组定义、TC 引用、磁盘来源、保护原因|同步解析只读，编辑形成变更集，交给原 `plan_edit` 和 `ProjectTree`。能力检查由核心再做一次，不能信 UI 传来的路径与权限|

**主线。** 左上角仅显示工程名和顶层模块名，不显示 W=16 等参数信息。参数值在参数页和相关配置详情中查看。启动无工程时显示“打开工程”“从 DUT 新建”“最近工程”，无项目操作禁用并给原因。打开成功首屏按冲突 → 未回写 → 有失败 → 未完成配置 → 已就绪选一项主动作。工程菜单保留最近、当前窗/新窗、复制工程路径/生成命令、检查配置、备份恢复、源文件搜索；编辑菜单含撤销、重做、复制、复制配置、粘贴、编辑 `rtl/rtl.f`、`sim/Makefile`、`tb/env/dut_rm.sv`。文件菜单含新建、打开、保存草稿、审阅回写。验证菜单含批量约束、从端口设置采样、编译、运行、回归、停止、报告、波形、覆盖率。视图菜单有列、重置、主题、字号、密度、详情。绑定同一 QAction，不重复注册。保留 Ctrl+O、Ctrl+S、Ctrl+Enter、Ctrl+F、F5 刷新、Ctrl+J 运行页，避免沿用 Tk F5 运行造成误触。保留现有 Ctrl+Z/重做，文本框焦点内先按文本编辑语义处理。

源文件编辑继续走 `native/gui/projects.cpp:editSource` 的显式编辑路径，和指令 RM 的草稿分层。对已纳入分组的文件优先定位定义且只读，另行外改后必须作冲突处理。上次成功图始终可看。刷新时带进度禁用冲突动作，无结果可清筛选，读取错误显示路径、原因、重试、导出草稿。QFileSystemWatcher 外部变化时，扩展 `native/gui/project_io.cpp:141` 原先只看表格行编辑与 sample 的条件，覆盖所有面板、IME、未应用表单和运行核验。即便 QUndoStack clean，若已有草稿且两侧均变，需展示草稿与磁盘差异。切换或取消不隐式调用 accept_disk。

### 3.2　菜单逐表契约

统一指针规则：右击未选中行先单选它；右击已选项保留选区，用“此行”区分作用域。空白只给该表的空白动作，不能借上次 current 执行业务操作。键盘菜单键以焦点行为锚点。选区跨不可操作类型时禁用并解释数量与原因，不静默跳过。表头只管列与布局，主键列不可隐藏。只读表禁止 F2、Del、拖放重写。所有跳转使用模型 ID，代理经 mapToSource 后解析。以下也覆盖拟从弹窗移入的子表和列表。

|表或列表|单行、行类型与默认动作|多选时|空白或无可用项|
|---|---|---|---|
|概览验证准备／同步提示|端口→检查，配置→编辑，失败→对应 run，警告→核对来源|仅提示表可复制所选说明、按来源筛选|重新检查配置；无警告显示检查时间|
|DUT 端口|数据输入→配置激励、插入首拍、设置采样；输出／双向→查使用与声明；时复位→核对绑定。通用有复制名称、改用户标注|全可用输入才有批量设置、组装采样；混选仅复制名称、列出声明|清筛选、选择列、重读 RTL 元数据；重解析先预览差异|
|DUT 参数|跳到声明、查引用、复制默认表达式；未解值给出原文|复制参数表、聚合受影响端口|重置参数筛选|
|指令表|编辑首拍／时序、前往 RM、看引用 TC、重命名。有关联时禁直接删|从所选生成采样、复制配置、检查冲突；只有无引用、可修改的项可批删并预览|新增指令、粘贴并校验|
|输入候选|插入名称、比较 0/1、全一、指定值、复制名称；双击名称只插入|单选模式；无批量写入、编辑或删除|清候选搜索，解释排除规则|
|采样生成预览的条件来源|定位指令、查看转换结果、无效原因|回指已选来源，不允许改候选数据|提示先选指令|
|激励配置|编辑、重选信号、按位宽给范围或概率、看最终 SV、移除约束；复杂手写仅定位|批量固定／随机／移除、同宽预设、复制配置，任一无效禁用提交|新增信号配置、粘贴预检|
|区间／分布条目|编辑上下界或权重，拆除选中区间；概率对作为整体修改|合并合法区间、移除所选，禁止删到空后自动转随机|新增区间或权重项，显示可用域|
|TC 表|运行此行、切到模型、复制为新用例、改名、换指令、删前预览；手写只给安全字段与源定位；tc_sanity 只读可运行|第一项“仅运行 <命中名>”，另列“回归所选 N 项”、复制注册名、批查依赖。混合来源禁结构操作|新增用例、全选可运行项，明确数量；无运行命令|
|自定义信号|继承行→设置本用例值；局部行→编辑、恢复继承；复杂行→原文件与父类|批量恢复只对本地简单赋值，预览 N 项变化；纯继承禁移除|添加合法输入、只看已修改|
|RM 引用用例与补全列表|引用→返回对应用例，补全→接受当前候选；无选择不插入|引用可复制注册名，补全单选|查看绑定说明／关闭提示，不提供模型删除|
|回写文件／迁移映射|修改→逐行差异，删除→看旧文，新增→看新文，冲突→实际来源与依赖|导出所选差异，不拆分一次事务，不给逐个覆盖|返回编辑、重新计划或取消|
|源码搜索命中|打开实际文件行、复制路径与行号；失效项重新扫描|复制引用清单|更换检索范围|
|运行默认参数／任务队列|参数已移为表单；等待项查看命令，活动项查看日志，已结束项进入结果|复制任务对；停止是整次回归，禁止伪装单项取消|回到运行设置|
|当次结果|PASS 看日志/波形；非 PASS 加原 seed 调试、定位用例与模型；有可信拍才显示定位；ERROR/TIMEOUT 查进程证据|按所选精确对调试、复制失败对；跳过失效项须列清单|切换全部／未通过、查看汇总日志|
|诊断／字段差异／采集拍|语法错误→校验后开文件行；字段→复制期望与实际；有采集→定位证据行|复制差异、按通道筛选，禁批量打开波形|清筛选、查看原日志|
|历史批次|查看只读快照、导出摘要、送至运行页|恰好两条才可比较，多个可导出，禁直接执行|导入现有汇总、刷新记录|
|历史明细与比较|打开原日志、复制 seed、定位当时定义；失效项仅显示快照|精确对送到运行页，需重新核验；比较结果仅导出差异|清过滤、切回批次|

### 3.3　偏好和视觉参数

- `QSettings("SVUT","Studio")` 延用 theme/font/compact。新增 `views/v2/<layout>/<tableId>/<columnId>`，存逻辑像素宽度、顺序、可见性、排序列/方向、分栏比例。用户级按 normal/narrow 分档，跨刷新、页、工程、重启。优先显式当前工程覆盖，其次用户布局，再是程序默认。用户拖列后禁止 `Grid::fit` 重置末列。自动伸展的多余宽度不写回。拒绝旧 schema 或越界比例，缺列取默认。重置当前表只清该表。用 `QHeaderView::Interactive`、拖动信号、`QSplitter::splitterMoved`，不直接按旧索引灌 restoreState。
- 筛选词、方向、角色、仅失败、搜索范围按规范化工程根摘要 + 表 ID 保存，**同项目**刷新、换页、重开和重启恢复，换项目隔离，显示生效筛选与一键清空。无工程时只存会话。回归 seed、jobs、目标模式只作为本项目运行偏好，优先有效的显式默认；取消的作业不自动重建。选中 ID、展开行、顶部可见 ID/像素偏移、草稿光标仅在当前工程本会话恢复；跨项目/重启清空选择、运行授权、复用凭据。显式选择可能被筛选隐藏时显示“另有 N 项被隐藏”，启动前要求清除隐藏选择或明确包含。
- 重置前保存状态 → QSignalBlocker → 换模型和代理 → 按 ID 恢复列和分栏 → 筛选与排序 → 恢复仍存在的选择与滚动 → 下一事件循环限幅 → 解除保存抑制。定位链接若被筛选遮挡，临时揭示一行，保留恢复筛选入口。空列表不选第 0 行。Qt 中表格鼠标多选另给勾选列，无键盘也能完成。
- 1320×780 基准，菜单栏 51、底栏 32、左栏 192，内容边距 24/20，卡内 16–18，区块间 16，行内 8，普通行 44–45，紧凑行 34，主按钮高 35，圆角 6–9。页面标题 24/粗，分区 17/粗，正文 14–15，辅助 13。中文优先微软雅黑或 Noto Sans CJK SC，再取系统可显示字形的字体。代码 Consolas / DejaVu Sans Mono 14，行高 26，Tab 4 个空格的 advance，编辑和预览同一 gutter，焦点轮廓 2 px。
- <1050 折叠导航为菜单，检查器转到下方或页内切换，<900 搜索独占伸展区，次操作折入有名菜单。800×560 时顶栏 43，底栏 28，左右 16，标题 20，搜索可用宽约 420，主操作仍在右上。高 <610 缩垂直留白，条件页两输入常驻，上表限高、候选和时序可展开，表与代码独立滚动。高 DPI 不把所有字缩小，逻辑空间更小时给 QScrollArea 和焦点自动滚入。
- 浅色背景/面板/正文/次文 `#F5F7FB / #FFFFFF / #172B45 / #536981`，操作 `#244FC2`，成功/警告/失败字色 `#06705B / #905200 / #B3273E`，底色 `#E4F6EF / #FFF3D9 / #FFEAED`。深色对应 `#101B2B / #192940 / #EBF2FF / #B1C2DA`，主按钮 `#315BD1` 白字，链接 `#9DBDFF`，状态 `#76E0C3 / #FFCF80 / #FFACB7` 配 `#143F40 / #503A1B / #502739`。正文对比度目标 ≥4.5:1，状态另用图标与文字，选中行有侧条，禁用控件提供原因。表头、滚动条、悬停和选中态一起测。

## 4　领域交互与转换规则

### 4.1　端口与采样

1. 方向只读取 `dut.ports[].direction`，保留原始顺序与声明；主要时复位取 `has_clk_port/clk_name, has_rst_port/rst_name`，额外绑定需用户显式确认。有效电平仅在有元数据或明确配置时展示，`_n` 单独只标“推断低有效”。角色建议有时钟、复位、握手有效／就绪、请求／应答、操作码、使能、地址、数据、掩码、状态、其他。显式标签优先于名称猜测，不能覆盖结构方向或偷偷更改生成参数。当前没有通用角色字段，建议仅在用户点击“保存标注”时写本机工程偏好，按模块、端口、声明摘要绑定；若团队要共享，再经明确评审进入 v5。未确认的附加时复位疑似项单列待核，提供“确认普通输入”以解决误判。
2. 一个 `eligibleInputs` 来源供首拍候选、采样候选、两处补全、DUT 批选、激励、自定义信号使用。严格 `direction == input`，去实际时钟、复位及明确标注的额外时复位。对附加时复位名仅以独立 token `clk/clock/rst/reset` 提示核对，未决不参与一键生成。不要以排除列表放行 unknown/inout。候选分词先拆驼峰边界（含连续大写后转首字母），再按非字母数字切分，小写化。完整词匹配 `^(vld|valid)[0-9]*$`，如 `req_vld_i`、`VALID0`、`inValid`、`vld2_i` 优先。`invalid_i`、`vldReadyFlag` 中后者因 vld 独立词优先，前者不优先；`myvldx`、`ready_i`、`opcode_i` 普通。仅 stable_partition 一次，分组内保留声明顺序，过滤不二次按字母排序。既有信号读写权限不因名称猜测而自动改变。
3. `QAbstractTableModel::flags` 只有 selectable/enabled，setData 返回 false，设置 `QAbstractItemView::NoEditTriggers`，禁拖放、插入与删行。只接名称列 doubleClicked 和插入按钮，不叠加 activated，不让单击插入。`QPointer<QLineEdit>` 记最后聚焦的合法目标、光标、选区、对象 ID 与版本；焦点进入表中不丢选区。以 `QLineEdit::insert` 替换选区，光标回到新串尾；对象变更则要求重选目标。无目标或候选禁用。`&&` 在 QPushButton 文本源用 `&&&&` 防助记符吞字符，插入原串。符号仅 `&&  ||  !  (  )  ==  ===  !=  !==`，比较快捷操作沿用单位宽 case equality、多位普通 equality。首拍候选限制不抹掉可手写的全局输出握手表达式。
4. `gui.instrs[].cond` 属当前指令，`gui.in_cond` 属全工程。`native/core/workbench/protocol.cpp:215–245` 将前者写 `is_kind_head(kind,beat)`，空时返回 `beat.beat_valid`；后者写 `is_in_handshake(vif)`，空时仍有 `vif.mon_cb.ut_slot_active === 1'b1`。`templates/tb/env/dut_monitor.sv.tpl:87–105` 每拍取输入，设置 beat_valid 后按各 head 判断，不能把两个框绑定到同一字段，也不能自动给自定义首拍加采样门。现有 v4 表未找到每指令 edge 字段，`templates/tb/env/dut_if.sv.tpl:49–57` 为 posedge 的 drv_cb/mon_cb 和 skew。原样保留模板、自改文件、时钟绑定与未知配置；无法识别的边沿显示“请在接口源文件核对”。不发明每行边沿值。
5. “从首拍条件生成”只读**明确勾选**的指令，单击行等价单选；无选择禁用，可显式全选。按图中原始指令顺序取最新有效草稿，不按代理排序。先 trim，空跳过并计数，全部空禁应用，不能把空默认的 beat_valid 转到全局。沿用 `sampling_expr/asSampling` 安全子集，按 SV token 识别字面量和括号，合法 `beat.data_a_i` 转 `data_a_i`。拒绝未知名、beat.beat_valid、其他事务字段、非输入、层次引用、宏、注释、调用、分号、未配对括号；任一失败指出行并整次中断，不漏掉失败项继续合并。原手写采样可保留，超出自动子集时只允许手动处理或显式替换并审查。
6. 转换后只按去首尾空白的精确文本去重，第一次保留。不交换、化简或跨组分配。一个有效项 G 就是该项；多项 G 为逐项加括号，用 OR `||`（默认）或 AND `&&` 连接。旧值 O 非空时默认“保留原值”，展示 G 但禁应用；显式替换得 G，选择“与原值 OR/AND”得 `(O) op (G)`。O 为空直接给 G，O 与 G 完全相同视为无变化。例 O=`valid_i`，G=`(valid_i && !opcode_i) || (valid_i && opcode_i)`，外层 AND 为 `(valid_i) && ((valid_i && !opcode_i) || (valid_i && opcode_i))`。互斥指令组内 AND 有空采样风险，警示但不偷偷改 OR。避免旧版默认替换的误操作，同时保留显式替换作为等价路径。预览后源版本变更应作废；应用只产生一次 `in_cond` 撤销，取消对两个框均无副作用。

### 4.2　随机激励与数值边界

- 用 `QComboBox + QSortFilterProxyModel` 做可过滤下拉，NoInsert。候选由 `eligibleInputs` 减去其他行占用的信号，保留当前行；已占用可“转到已有配置”，不能创建同名行。修改目标后重算位宽和预览，保留原行直至应用。直接快捷值为 0、1、随机、边界、位模式（全零、全一、交替 10/01）。常见范围与常见概率各自打开具名区，不做无动作“更多”。一位值给 {0,1} 范围；多位概率默认禁用并显示“仅适用于 1 位输入，可手填 dist”。P07 和 P08 的另一按钮是评审状态切换，实际软件切换信号须用户选定，不能自动换成另一端口。
- 已知无符号宽 W，0 ≤ lo ≤ hi ≤ 2^W−1，两端包含，单值也可。常见范围候选为 0–15、0–255、下半域、上半域、全域，按域过滤并去重，不静默截断。边界为 0、1、最大值去重。8 位 255 合法，256、负数及反向区间拒绝。16 位最大 65535，9 位最大 `9'h1ff`。大数采用 `unsignedDecimalLimit` 同类十进制字符串比较，不经 int/double 溢出。当前 `packedWidth` 仅能解简单上下界、参数字面值，累计上限 4096。须区分 packed/unpacked 和 signed。已确认 signed 按 −2^(W−1) 到 2^(W−1)−1 做正确带符号格式与回读测试；做不到先停用该预设。未知宽、未解参数、多维歧义、X/Z、宏或含副作用的表达式不强制求值，原值可查看，提供高级原文与明确“未验证”，不得自动截断、覆盖。批量不同宽仅给各行均可证明合法的选项。
- “取 1 概率 p%”是单比特在单独这条分布下的相对权重，p 为整数 0…100，预设 10、50、90。0 和 100 建议分别生成固定 0 和 1，预览明示类型变化。其余写 `0:100-p, 1:p` 两个已计算的十进制权重。`:=` 给范围中**每个值**同样权重，不等于范围总概率，禁止给多位范围套二值百分比。高级 dist 支持原有语法可回读的项，整数权重 ≥0、总和 >0、无重复或重叠值；不懂的 `:/` 或复杂 SV 不纳入快捷编辑。其他约束、randomize 后的协议和 TC 赋值会改变实测分布。
- “追加”限同一信号、同类型且可解析的集合，inside 做并集，数值排序并合并相邻或重叠闭区间，精确重复为无变更。dist 仅准追加不相交的项，已存在同值不同权重提示改权重，二值概率只能成对替换。fixed/rand 跨类型转换必须点“替换”，原是复杂或所有权不明的块则只读。先呈现旧值→新值、影响范围和 SV，再应用到工作图，一次撤销。取消不动原行。现有 `native/core/workbench/stim.cpp:Stim` 可识别管理区以外的简单约束，写回会移动部分文本；预检必须列出被移除的原行，非己方块默认禁止接管。
- 预览调用 `svut::preview_stimulus`，应用与 patch 使用同一个核心校验器，每行经 `constraints` 格式化。以下为目标快照，不能只测界面文本。

|操作|gui.stim 中 typ 与 val|预期写入 `tb/env/dut_txn.sv` 的 c_user_custom|
|---|---|---|
|0–127 追加 128–255 或替换成 0–255|`inside`、`[0:255]`|`data_a_i inside {[0:255]};`|
|16 位边界|`inside`、`0, 1, 16'hffff`|`data_a_i inside {0, 1, 16'hffff};`|
|取 1 概率 90%|`dist`、`0:10, 1:90`|`valid_i dist { 0 := 10, 1 := 90 };`|
|1 位固定 1|`fixed`、`1'b1`|`opcode_i == 1'b1;`|
|随机|`rand`、空串|`// data_b_i: rand (不加约束, 完全随机)`|

回读时 `simple` 可能补外层括号或规范空白。用语义比较及第二次 patch 零差异双验，不允许格式来回抖动。

### 4.3　测试用例和共享编辑器

- 新增开启页内暂存表单，名称、必选指令、可选自定义信号、来源预览和“添加到草稿”。已有旧项目 kind 空值保留兼容，不强行分派给第一条指令。`tc_name` 规范化 trim、小写、去一次 tc_，新业务名主体用 `^[a-z][a-z0-9_]*$`。输入 `ADD_CARRY` 与 `tc_add_carry` 视为冲突。外部注册名保持原大小写。检查所有 GUI／外部注册、SV 类、保留名 tc_sanity、关键字、重复路径和大小写折叠。取消新增不留下空行。粘贴配置解析为暂存表单，丢弃来源元数据、路径、身份与写权限，生成新 ID，禁止粘贴另一份 RM。
- `templates/tb/env/dut_stim_lib.sv.tpl:create_txn` 先 randomize，再 `apply_txn_customization`；`templates/tb/tests/base_test.sv.tpl:customize_txn` 调 `apply_ctrl_defaults`。显示“继承值或来源”“本用例设置”“实际生效说明”。项目随机范围/分布仅表示先前策略；不可求值的协议函数写“由协议计算，查看源码”。`native/core/workbench/resolve.cpp:custom_values` 在实际 super 调用位置计算，`inherited_values/inherited_custom_sigs/custom_sources/parent_has_custom/complex_custom` 必须保留。局部值是最后的简单赋值，不得把父值复制成新覆盖。
- 恢复继承删除图中 localOverride。旧 external 行需要投影为 `custom` 的有效集合，有父值时恢复该键原值，让 `assignments` 跳过相同值，不能直接从数组删掉父项。无父项则删除本地键。不得为复杂 super 顺序、条件分支或不明父类生成简化函数。父值改动后重新读取子类，显式固定值恰等于父值时提示 v4 不能区分“固定相等”与继承，避免静默改变意图。新增 / 换指令后检查 opcode 与首拍，不自动写 opcode。P26 的附加修改必须单独勾选。
- 指令页用 `RmCodeView` 的 Edit 和 Preview，TC 用同组件 ReadOnly。共享文本来源 `ModelDocument(instructionId,rev,text,source,editableReason)`；同一文本快照可由独立 QPlainTextEdit 视图呈现，避免两个 view 同时持有可写的 QTextDocument。统一 `highlightSv`、行号 gutter、滚动、tabStopDistance、缩进、选区与相同行高，切换保留首可见行和光标。只读只允许选择、搜索、复制，关闭粘贴、剪切、拖入、输入法提交、撤销和补全，不装可写的 event filter。编辑器保留 `completeRm` 的 150 ms 单次精确定时、IME/注释/字符串抑制、焦点和前缀验证、262144 字符保护、Tab/Return/Enter 接受、Esc 关闭、无候选时正常 Tab/换行。不要在每次 textChanged 重建编辑器或清空撤销链。
- 来源文案例：“ADD 共用模型 · 本工程生成 · 可在指令页编辑 · tb/tests/tc_i_a17c02e4.sv → rm_i_a17c02e4::calc_expected”，“继承自 shared_rm · 定义在 tb/env/shared.svh · 修改影响 2 个注册用例，需审阅”，“模板默认函数 · 还没有用户算法，未发现有效检查位”，“手写多模型绑定 · 只能在源文件修改”。优先显示真正定义函数的 `rm_def_class/rm_file` 和派生链，另列实例类与注册所在文件。`_case_identities` 是只读扫描辅助，不能代替稳定 ID 或权限。模板 TODO 和无 check 位给显眼警告，永不把 UNCHECKED 算 PASS。
- “前往编辑”压栈 `{projectEpoch, caseId, selectedIds, filter, topId, scroll, tab, cursor, revision}`，解析当前 owner，跳到 RM。返回按 caseId 解析，改名后跟随，用例已删则解释并选最近仍在的行，换绑定则提示新 owner，换工程后令旧栈失效。用例仅显示所引用的工作区或磁盘版，草稿必须有来源标记。外部模型不可编辑时改为“查看定义”。

## 5　持久化、文件组织和安全迁移

### 5.1　现有协议与建议协议

**当前 v4。** `native/core/workbench/detail.hpp` 定义 `ut_gui_config.json` 及 proto、txn、pkg 路径。`native/core/workbench/sync.cpp:edit` 拒绝 sync_version >4，读取 `.ut-state.json` 中的 dut，追踪源集合、file_hashes、file_stats、sync_meta、generated_tcs。`_revision` 由 config、state 和源摘要计算，`_case_identities` 仅返回，均不持久化。`reconcile` 对草稿和外部变化作三方处理，`cases_snapshot` 现有值按注册名辅助排序。`gui/config.py`、`gui/sync.py:SYNC_VERSION`、`gui/app.py` 的旧路径使用 v4。示意摘录省略非关键字段，不能当完整导入文件。

```json
{
  "sync_version": 4,
  "gui": {
    "in_cond": "valid_i",
    "instrs": [
      {"name":"ADD","beats":"1","lat":"2","cond":"valid_i && !opcode_i"},
      {"name":"XOR","beats":"1","lat":"2","cond":"valid_i && opcode_i"}
    ],
    "stim": [{"sig":"data_a_i","typ":"inside","val":"[0:255]"},{"sig":"valid_i","typ":"dist","val":"0:10, 1:90"}],
    "cases": [
      {"name":"add_smoke","kind":"ADD","custom":[{"sig":"opcode_i","val":"1'b0"}],"rm_code":"<ADD 函数>"},
      {"name":"add_carry","kind":"ADD","custom":[{"sig":"opcode_i","val":"1'b0"},{"sig":"data_a_i","val":"16'hffff"},{"sig":"data_b_i","val":"16'd1"}],"rm_code":"<ADD 函数>"},
      {"name":"xor_mask","kind":"XOR","custom":[{"sig":"opcode_i","val":"1'b1"}],"rm_code":"<XOR 函数>"}
    ],
    "run":{"case":"tc_add_carry","seed":"102","txn_num":"100"}
  }
}
```

**拟定 v5。** 新 schema 独立 decoder/encoder。只在通过实机门槛的新根或显式迁移副本上初始化。沿用 GUI protocol/stim/run 字段类型，图只存一份模型正文，TC 无 rm_code。下面以短 ID 代称完整 UUID，文件键是独立、分配后不变的可读短键。实现保留全部未知且不冲突的字段，核心保留字段冲突必须停下。

```json
{
  "sync_version": 5,
  "layout": "instruction-files-v1",
  "gui": {
    "in_cond": "valid_i",
    "instrs": [
      {"id":"I-A","name":"ADD","beats":"1","lat":"2","cond":"valid_i && !opcode_i","rm":{"source":"generated","fn":"calc_expected","code":"<ADD 函数>"}},
      {"id":"I-X","name":"XOR","beats":"1","lat":"2","cond":"valid_i && opcode_i","rm":{"source":"generated","fn":"calc_expected","code":"<XOR 函数>"}}
    ],
    "cases": [
      {"id":"C-1","name":"add_smoke","instructionId":"I-A","custom":[{"sig":"opcode_i","val":"1'b0"}]},
      {"id":"C-2","name":"add_carry","instructionId":"I-A","custom":[{"sig":"opcode_i","val":"1'b0"},{"sig":"data_a_i","val":"16'hffff"},{"sig":"data_b_i","val":"16'd1"}]},
      {"id":"C-3","name":"xor_mask","instructionId":"I-X","custom":[{"sig":"opcode_i","val":"1'b1"}]}
    ]
  },
  "ownership": {
    "I-A":{"key":"a17c02e4","path":"tb/tests/tc_i_a17c02e4.sv","rmClass":"rm_i_a17c02e4","members":["C-1","C-2"],"baseDigest":"<已回读字节摘要>"},
    "I-X":{"key":"b91f335a","path":"tb/tests/tc_i_b91f335a.sv","rmClass":"rm_i_b91f335a","members":["C-3"],"baseDigest":"<已回读字节摘要>"}
  }
}
```

- `InstructionId` 与 `CaseId` 由创建或显式导入时分配 UUID，重命名、排序、换绑均不重发。领域层接受注入 ID 工厂以做确定性测试，Qt 可用 QUuid，CLI 走无 Qt 工厂。预览计划内只分配一次，取消不持久化；只读 v4 载入可用基于根+来源定位的会话临时键，首次迁移映射要记录旧注册名、文件、签名和新 ID。不可每次按可变 name 或行号重新算。`fileKey` 用小写十六进制前 8 位作为初始候选并检查所有历史预留键、实存路径、类、guard 和大小写折叠冲突；冲突延长到 12/16/完整或拒绝。分配后永不自动改名复用，不能把 8 位短码当全局 ID。
- `ownership` 表示**已确认磁盘基线**。草稿新增与删除在 `gui` 的期望图及显式待分配键中保存，不能声称已生成。`sync_meta` 用 ID 快照、原函数区摘要、签名、所有权和外部依赖，避免在每个 TC 快照复制 RM。`generated_tcs` 若为兼容查询保留，只是派生注册名清单，不再反推路径。`_revision` 继续覆盖原文件、配置、状态、源集合和分组清单，提交时用 `ProjectTree::bytes` 逐字节再验，包括 BOM/CRLF。`file_stats` 只能加速，禁止用 mtime 代替版本。原始来源、路径、权限均来自磁盘核验，不信任剪贴板或请求中的 meta。
- 旧 native 对 v5 会拒绝，旧 Python 的 `schema_current` 仅判是否等于 4，不能假设其拒绝新版。**不要让旧客户端和 v5 共用可写根**。先在新版本 Python 的 load、save、sync、patch 和旧命令入口加识别新格式即拒写的保护，旧二进制无法追溯修补，故 v5 使用单独目录并明确标示最低读写版本。仍需 Tk 双向写入时，保持 v4，不伪造带副本的“兼容 v5”。v4 由原适配器独立读写，保持既有受限补丁与共享确认；若需要新分组编辑，要求迁移副本。未迁移时不可新增“每 TC 一份模型”的分组用例，也不可暗中把多份旧模型当成同一份。未知更高版本只读诊断，无法证明兼容时拒写。

### 5.2　文件清单和生成契约

```text
v4 旧根（保留）
  tb/env/dut_pkg.sv      既有 include + GUI 区按 TC 包含三份文件
  tb/tests/tc_add_smoke.sv    add_smoke_dut_rm_pipe + tc_add_smoke
  tb/tests/tc_add_carry.sv    add_carry_dut_rm_pipe + tc_add_carry
  tb/tests/tc_xor_mask.sv     xor_mask_dut_rm_pipe  + tc_xor_mask
  tb/tests/tc_sanity.sv | tb/env/dut_rm.sv | 其他手写 .sv/.svh

v5 隔离目标根（拟议）
  tb/env/dut_pkg.sv      保留手写及示例 include，GUI 区仅下列两条，各一次
    `include "tc_i_a17c02e4.sv"
    `include "tc_i_b91f335a.sv"
  tb/tests/tc_i_a17c02e4.sv   rm_i_a17c02e4 + tc_add_smoke + tc_add_carry
  tb/tests/tc_i_b91f335a.sv   rm_i_b91f335a + tc_xor_mask
  tb/tests/tc_sanity.sv | tb/env/dut_rm.sv | 其他手写 .sv/.svh  保持原字节
  ut_gui_config.json     sync_version=5，已确认 owner 与工作图
```

拟议代码顺序：文件级唯一 include guard、版本化 owner 注释（完整 instructionId）、模型类及构造器、一个算法函数，然后按稳定顺序生成各测试类。每个测试类前有 caseId 注释，各有 `DUT_REGISTER_TEST(tc_…)`、自己的构造器、`super.build()`、本次专用模型实例、`env.add_rm(rm_inst, '{"ADD"})`、`run_stim` 和可选 `customize_txn`。**共用一份定义，每次运行新建实例**，不能跨 TC 或 worker 复用可变状态。保留 `random_stim`、`txn_num`、协议默认调用和检查位。ADD 使用 `dut_rm_pipe #(2)`、`super.new(name,2)` 与 `calc_expected`，将两个 16 位输入各零扩展一位再相加，检查 result_o 和 carry_o；XOR 的 carry_o 为 0。P11–12 的代码只示函数体。期望同时验证输入命中、实际检查次数和 SCB 结果，不能依靠进程返回码。

`native/core/workbench/protocol.cpp:models` 的分派须原样复用。beats >1 对应 multicycle / calc_multicycle，参数窗口拍数；否则多个输出延迟对应 pipe / calc_pipe_expected，参数最大延迟；单个非零延迟为 pipe / calc_expected；零延迟按现有默认 comb。保留 beats=0 的旧约定，先用原测试校验。签名或基类变化时先展示依赖和旧代码，未人工适配不写新模板覆盖旧函数。事务中同时更新 `dut_protocol.sv` 表与 `is_kind_head`，全局采样不随改名重算。

|用户动作|落盘计划，限已授权的 v5 根|必须不变或阻断的部分|
|---|---|---|
|新增同指令 TC|新 caseId，加一段类与注册；若首次有成员才创建文件和 include|既有模型定义与兄弟 TC 字节不应无故漂移，不新增第二个 RM|
|改 TC 名|同 caseId，更新类、注册、构造、内部引用与显式运行默认，确认差异|文件名与 RM 类不变。旧历史保留原名，未知外部引用先阻断|
|改指令名|同 instructionId、fileKey、模型类；更新协议表、条件分支和所有绑定中的 kind 字符串|不基于新名重建路径。用 token 检查外部依赖，复杂手写引用须人工核对|
|C-2 改到 XOR|同一事务同时重算 I-A 与 I-X。源留 C-1，目标含 C-2、C-3。选择是否更改 opcode，保留其余 custom|不复制或移动 ADD 算法，不按源文件整删。任一失败两边回滚，旧运行默认作失效检查|
|删除一个 TC|列出引用、影响、删除类与注册，未删最后一个时保留 include|不改兄弟与模型；外部、sanity、占用中不可删除|
|删最后一个 TC 或最后成员换出|指令与模型仍存在。优先保留有 0 个注册的模型文件及 include，索引必须能识别；新建从未落盘的空指令可仅存草稿|若工具不支持空组，退为显式归档模型和解除 include 的独立审阅，验证前禁止自动清理。只有另行删除无引用指令才可评审删除完全匹配的生成文件|
|重排、重复同步和未修改重跑|按已保存组序与成员序生成。仅视图排序、筛选、运行不重写配置和源码|第二次 patch 为零，mtime 不变，不能按文件名扫描顺序改序|

### 5.3　读写、迁移及故障算法

1. **只读发现。** 进入 `edit_project(write=false)` 读原始 state/config 和全部受跟踪源，保留原字节、路径集合、权限和换行。缺元数据、重复键、非法路径、悬空链接、重复类/注册和无法解析的包，展示诊断，停止写。按实际 `Index`、`cases`、继承链、add_rm、真实定义文件、USER_CODE、include 图和外部 filelist 建图。检查绝对引用、相对出根、大小写重叠、手写 include、脚本按 tc_*.sv 或 basename 枚举的依赖，后者在目标工程中待核查。只读扫描不能写配置、标记、备份或自动升级。
2. **分类。** v4 原扫描保留。新增 `scanGrouped` 允许每文件 0..N 个注册，不能只把 `local.size()==1` 放宽。必须同时验证版本、owner ID、分组清单、路径与键派生、guard、类/注册/绑定、文件集合、上次确认摘要和可逆结构。脱离配置的标记、手写多类文件、额外函数/注释、原文有改动均不能当可整文件覆盖。v4 生成标记只作线索，与上次可信快照和可重建完整内容比对。缺证据则按手写保护。保留 tc_sanity、外部类、继承、多 kind、多 RM、混合所有权和复杂赋值。可证明的手写局部补丁沿用 `patch_kind/patch_custom/patch_model` 范围和签名保护，单独给出差异与确认；分组迁移默认不动这些文件，也不复制它们的算法。若某目标指令还有无法纳入的同指令手写 TC，整组停留兼容模式并列未解决依赖。
3. **分组比对。** 按协议中唯一指令名做一次旧→新关联，记录完整映射，禁止按相似名或列表下标猜测。无 kind、引用不存在、外部绑定不唯一时标“待指定”。比对 RM 基类、参数、函数签名、算法原字节、检查位、辅助成员、依赖与可编辑区域。只允许在完整识别的旧生成骨架中去除确知的生成类名与构造器差异；不忽略用户注释和宏，不凭相同函数名判等。空模板与自改算法是冲突。两份内容不一致时并排显示来源和差异，导出两份原文，人工合并并复核后才继续；备选为保留旧根，必要时经设计批准拆为语义不同的指令。不自动采用第一份。
4. **先做隔离试验。** 正式迁移开关默认关闭，另设只用于受控实验的“生成隔离验证副本”，必须指定不存在的新目标目录，源/目标不得相互包含。清单列出所有拟复制、生成、旧文件不纳入、未识别和跨根依赖。原根不搬、不删、不改 include。只复制已核对的工程输入和必要手写文件，原样保留外部文件，不带旧日志、仿真产物、锁、缓存、备份或重复注册；外部依赖必须列明并核对可解析性，禁止靠原根的旧 `tb` 偷偷编译成功。旧 TC 原文存源根和独立不可参与编译的审计存档，不能改扩展名后留在 tb 扫描区。目标中若必须覆盖已有同名文件，拒绝，改选新根。
5. **生成和回读。** 在内存构建替换后的 Files、包 include 和 v5 配置，旧 `patch_cases` 及 `patch_includes` 的按 tc 删除逻辑不能用于 v5。v5 按文件键差异重算受影响集合，只有管理区内的精确 include 可替换；手写 include 冲突中止。重新构造 Index、解析所有注册、模型与依赖，逐 ID 比较目标和回读图，验证 3 个注册唯一、2 个模型、2 个 include、外部字节不变、未知字段保留。`sync → draft → preview → apply → sync → patch` 循环最后一步零改动。现有 `native/core/migrate.cpp:plan_migration` 为原有迁移功能，不能以它代替分组转换。增设专门的图转换入口；`--update`、原 migrate、`--force`、CLI sync/draft/patch 都必须识别 v5 或在写前拒绝，不能沿用 v4 擦写。
6. **审批与提交。** 用 `Pending::prepare/describe` 固化计划、原始摘要、精确字节、删除/新增列表和共享影响；触及共享 RM、删除、换绑、解冲突、恢复分别确认。普通草稿保存只更新配置，不得触发 SV。GUI 取消丢弃 Pending、保留原草稿和选择，文件内容、mtime、目录集合及备份数都不变。确认时检查 root、epoch、revision、编辑代次和所有源集合，重新 `tree.verify`，仅提交审过的同一个 `ProjectTree`；CLI 需要可复核的计划摘要和共享许可，不能只按名称重算。发现新文件、过期、权限变化或符号链接时整次失效。禁止把自动接受磁盘或 `--allow-shared-rm` 设为默认。
7. **异常与恢复。** 复用 `native/core/transaction.cpp:329–398` 的写锁、暂存、备份与异常回滚，保留 `.ut-backup-*`，不宣称多个文件同时原子可见。新增持久恢复清单，记录操作 ID、旧/新摘要、原本不存在的项、备份路径、阶段和是否完整提交，放受保护的本机数据区并核对根身份。中断后检测 `.ut-write-lock` 与残留，拒绝盲目清锁或续写，先展示取证路径和恢复预览。`Pending::restore` 先验证 current 与 expected 及 originals，新增项恢复为不存在，已外改或备份损坏拒绝自动恢复并导出差异。恢复也是新交易，完成后重读。迁移副本失败保留证据，重新打开原根即可回滚，不能用旧二进制直接打开新根。
8. **启用门槛。** 只有第 9 节真实 UVS/UVD 分组、空组、两 TC 共用、重跑、并行、日志及 UVD 均有记录，才允许同一已验证版本的正式“另存为分组工程”。生产原位搬文件不在首版范围。若验证失败，继续保留 v4 及只读分组预览，单列发布阻断；可单独研究按指令定义模型、通过薄入口引用的兼容实验，但若不能满足共文件，不能标需求 5 完成。

## 6　运行、证据与历史

### 6.1　单一入口与参数

拟 `RunRequest{rootId,projectEpoch,runId,action,mode,caseIds,registeredNames,seedTokens,exactPairs,txnNum,jobs,wave,cov,diskRevision,sourceSet,ackToken}`。由运行控制器冻结请求，不从可编辑组合框推断旧 TC 是否仍存在。`native/gui/simulation.cpp` 现在将局部对象和回调绑定到 `Session : QDialog`，迁出时把所有捕获引用改为控制器成员、值捕获或 QPointer，保证关闭页面、换根、进程迟到回调不会悬空。复用 `Diagnostics`，保留终端、筛选、查看代码、原日志与调试日志切换、命令复制、报告、覆盖率。

|触发|零选中|单选|多选|
|---|---|---|---|
|TC 工具条“运行当前用例”|禁用，说明需选择已回写 TC|已在磁盘注册则按当前 seed 启动|禁用，使用右键指定一行，避免猜 currentIndex|
|右击 TC 行|右击行使其成为单选，空白无运行|“仅运行 <注册名>”|命中选内保留集合，同时列“仅运行 <行>”与“回归所选 N 项”|
|“回归所选”|禁用，另给“选择全部可运行项”，不自动展开|一个 TC × 种子列表|冻结明确 TC 集 × 明确 seed 集，显示总数与并行数|
|运行页“启动仿真”|独立表单已明确指定并刷新校验的 TC 才能运行，不借 TC 页选区|使用表单实名与 seed|同左，标题显示实际单项|
|历史与失败重跑|无可用对时禁用|保留原始注册名、seed、事务数，送运行页|仅逐对执行，绝不取两列笛卡尔积|

- TC 工具条和概览的快捷启动共用同一 `dispatch`，可信、已同步且参数有效时点击即进入运行页开始。仅打开运行页不会自动执行。主按钮从启动变停止，位置稳定。风险核对、错误、重试都在原页。只有文件选择、系统外部工具等必要交互离开页内。
- 单次种子接受十进制数字，空值不传 SEED，页面明示标准模板默认 123456，自定义工程显示“由 Makefile 决定”。`TXN_NUM` 留空同理（标准 100），否则正整数。修补 `native/gui/editor.cpp:validate` 接受 0 与 `simulate` 拒绝 0 的差异，旧存值原样显示并在启动前纠正。回归种子初次建议沿用 101 102 103 104 105，支持连续生成起点 ≥0、数量 1…1000。P13 的 101 102 是显式选择。按空白分词，非空，仅 ASCII 十进制，按原字符串稳定去重，保留 00001；可能数值等价的 01 和 1 警告并核对工具命名，不能悄悄改写。按注册名稳定去重。乘积与进程参数长度做溢出/系统限制检查，超过能力给出缩小范围和拆批预览，不静默截断。
- 并行默认 1，允许 1…64 的十进制整数，QSpinBox 不可自动把 0/65 修成有效值后执行。验证原输入，拒绝空、符号、小数、超限和前导零，明确实际 worker 数 min(jobs,任务数)，提示许可及内存，无自动超配。保留本项目上次合法设置。旧工程须检查实际 Makefile 和工具是否实现 REGRESS_JOBS、名单与 seed 透传，未知则禁止并行并建议核验串行路径；未知名单语义也不能回退到 all。`REGRESS_WAVE`、`REGRESS_COV` 默认尊重已有设置，原模板为 0、1，P13 显式选择 1、0。普通启动校验所有注册，混有新建、失效或改名未落盘者整次阻断并列明，允许用户明确移除后重发。
- 单项示例从 `alu_lab/sim` 发 `make all MODE=normal TC=tc_add_carry SEED=102 TXN_NUM=100`，按核验可分成 comp → sim。回归用下列**参数列表**，每个赋值是单独的 argv，禁止拼 shell 字符串。`templates/sim/Makefile.tpl` 经 `cmake/embed.cmake` 嵌入时跳过 `uvs_tools.py.tpl`，将 compile/regress/report 改为 `"$(SVUT)" uvs …`，运行环境指向同目录原生 CLI。Python/外部模板可继续走 `uvs_tools.py`。两类既有工程均要测，不能默认旧项目已有最新规则。

```text
program = make
cwd     = <root>/sim
args    = ["regress", "MODE=normal",
           "REGRESS_TCS=tc_add_smoke tc_add_carry", "REGRESS_SEEDS=101 102",
           "REGRESS_JOBS=2", "REGRESS_WAVE=1", "REGRESS_COV=0", "TXN_NUM=100"]
```

### 6.2　状态机、复用和取消

1. Idle → Validate → AwaitDiskAck（有风险才进入）→ InspectBuild → Compiling / Running → Collecting → Finished、Failed 或 Stopped。每个回调携带 requestId、epoch、stopGeneration，只接受当前任务的事件。新请求在前一组进程和输出管道完全结束前禁用。切页保留状态，底栏提供回到运行任务的入口；允许编辑内存草稿，禁止应用会改变当前编译输入的写入。
2. 读盘核对区分别列“未保存编辑”“已保存草稿，待回写”“磁盘有外部修改”和“运行只使用磁盘 SV”。先重扫磁盘注册、真实文件与编译输入，版本不明禁止跳过。选“审阅回写”时先走第 5 节，再重新验证请求；选“只用磁盘版本”要明确勾选并展示差异。授权仅绑定 root、输入摘要、revision、选区和请求，一有变化失效。已失效的旧名不可凭勾选复活。首次未知工程提示 Makefile 会执行工程命令，保留可信工程核对。取消不运行 make，不回写。与 `gui/app.py:prepare` 的运行前生成分开，避免自动回写。
3. 保留 `inspectBuild` 对内置 Makefile、.ut-state.json、替代 Makefile 名和环境变量的核验。普通 all/sim 仅在本会话 proof、输入指纹和可执行文件身份完全匹配时可直达 sim。没有匹配先 comp，成功后再核验，变化或编译失败不得启动旧 sim。显式 comp 仍编译。未知规则、环境覆盖、指纹为空或不能证明复用时交 make all；自定义 Makefile 只能声称“交给工程规则”，不可误报完成重编。fast 走原生 cache，只有无波形、无覆盖率、无 DPI 等条件满足且校验成功才复用；debug/coverage 不借普通产物，regress 遵工程规则，标准先 comp。保留 `report,gui,cov_gui`。显示实际执行命令、编译原因、耗时、返回码、运行时源码摘要。改变 RTL、嵌套 include、文件列表、工具、生成组文件、宏或产物后核验必须失败；同大小同时间替换也要检出。历史结果和程序退出码不是构建凭据。
4. 保持 `native/gui/simulation.cpp:environment` 仅移除自身私有 Qt 路径，保留 EDA PATH、许可证变量和调用者 LD_LIBRARY_PATH。保留 UNIX 独立进程组和 Windows 暂停创建、Job Object 收拢后恢复的语义。停止时首先冻结新派发、清未发 replay、作废异步核验；UNIX 发组 SIGTERM，约 1200 ms 后检查原组存活并清理，Windows 终止整个 Job，核对无残余后才解除忙态。处理 make 先退出、子进程滞留、进程号复用、双击取消、FailedToStart 与 late finished。用户取消不判仿真 FAIL；已完成项保留，已启动项标“已停止”，未启动项标“已取消”。不能证实时显示“状态未知”。`native/sim/regress.cpp` 目前 worker 原子取项、输出完成行，GUI 不能假冒知道每个启动时刻。拟增加带 runId 与 pair 的开始/结束事件及工作线程停止检查，保留旧 summary 格式。旧工具整组停止，缺开始事件的剩余项记“中止，启动状态未核实”，绝不自动续跑。
5. 单次和回归区分进程异常、FAIL、ERROR、TIMEOUT、UNCHECKED 与 PASS，未完结项不足时不得标整批成功。保留 `native/sim/regress.cpp:verdict` 的超时、FAIL_PATTERN、返回码、BYPASS_SCB UNCHECKED、唯一 PASS 标记判定；单次缺严格通过证据显示“进程结束，结果未确认”。真实工具的错误信息与许可证失败保留原文。对缺失 make、无法读目录、编译错误、无可执行文件、执行中源变化和无波形各给对应下一步。

### 6.3　归档、证据映射与失败拍

- `RunStore` 建议 `QStandardPaths::AppLocalDataLocation/runs/<rootDigest>/<runUUID>/`，`QSaveFile` 原子写索引。持久化时间、版本、模式、目标、实际命令（脱敏）、编译理由、请求与完成对、每对状态、caseId、instructionId、当时注册名、原始 seed 字符串、事务数、终端摘要、源版本、相对路径和证据摘要。历史默认同根跨重启，仅保存必要诊断，索引不可写时提示“仅本次会话”。原始日志可能含工程信息，只保存在用户本机，导出显式选择。既有 `sim/log/regress_summary.log` 可作为“导入记录”，缺字段显示未知，勿编造时间、运行 ID 关联或构建证据。
- `native/sim/regress.cpp` 新任务会删除同名日志与 bins，`templates/sim/Makefile.tpl` 可能覆盖波形。开始前确保上一份摘要和日志有独立字节副本，或给新任务经验证的独立 LOG_DIR/WAVE_DIR 并同步修正读取、report、gui 参数。波形/设计库可采用受控归档或原位置+摘要+失效检测；大文件无空间必须提示，未经确认不得覆盖孤本。父子记录分离。历史只按当时 runId 与 pair 取证，不能把重跑后的同名文件当作旧结果。View 的 2000 行上限和日志尾 512 KiB 是显示策略，不能截掉重跑集合或原始行号。完整结果在后台入索引并分页，保留 `laterFailures/retries` 语义。跨批比较按稳定用例与原始 seed，对缺稳定 ID 的旧记录标“仅按名称，待确认”。
- 示例 `(R018,C-2,tc_add_carry,"102")` → `sim/log/sim_tc_add_carry_102.log`、`sim/wave/wave_tc_add_carry_102.usdb`。点击失败行显示原 ID、通道、seed 可复制/原值调试、日志、波形、RM 和失败拍。只有路径位于核对过的允许根、文件存在且身份匹配才可打开，沿用 `native/gui/diagnostics.cpp:readSource` 对 tb/rtl、行号与大小的限制。缺日志显示“未找到原日志”，缺波形给“按原种子调试并采集”，多个 .db 且无法证明对应关系时拒绝任取第一个。`make gui TC=… SEED=… WAVE_DIR=…` 应关联同次编译数据库和 .usdb，`cov_gui` 另核 .cdb。UVD 可用定位 API 未核实，只承诺打开已验证波形并给复制时间，不宣称光标自动跳转。
- 非 PASS 批量重试复用 `runNext` 的串行 debug。例仅失败 (A,101) 和 (D,102) 必须只跑这两对，注册失效列出跳过原因。每对 `make all MODE=debug TC=… SEED=… TXN_NUM=100 WAVE=1 COV=0 LOG_DIR=log/replay-<uuid> WAVE_DIR=wave/replay-<uuid>`，保留原始 summary、日志、波形和多次 replay 目录，按新 ID 记录每次尝试。原编译输入已改变时写明“使用当前磁盘重跑”，不可声称完全复现。
- 现有 `[SCB MISMATCH]` 的 txn_id、out_seq、timestamp，`[DIFF]` 的 EXP/ACT、输入快照，配置的 +2 延迟和 `TimingView` 光标均**不能**作为实际失败拍。缺字段、截断、多个事件无法消歧、跨 seed、错误通道、复位不明或协议版本未知，一律“未采集”且无拍跳转。保留用例、日志、波形和查看配置时序入口，配置时序需明确标“理论延迟”。
- 建议另批验证可选协议 `[SVUT_FAIL_V1] tc=tc_add_carry seed=102 ch=ADD epoch=1 sample=37 out_seq=28`。拟在 `templates/tb/env/dut_monitor.sv.tpl:monitor_main_loop` 按每个复位段从 1 数第一个非复位且 enabled 的 mon_cb 边沿，含无有效输入的已使能拍；在输出实际 sample_outputs 时捕获，不依赖 due 的自增先后。通过 `dut_txn.sv.tpl` 明确传递 act 元数据到 `dut_scb.sv.tpl:format_mismatch_report`，附实际 time/unit、epoch、序号、通道和唯一事件关联，TC/seed 取可信运行上下文；无法取到时以验证过的独立 pair 日志关联，不能猜测。必须先核现有 ut_epoch 含义与异步复位，保留调度 tick 语义。解析到 `optional<FailurePoint>`，只在匹配 run/pair/epoch/通道/out_seq 及同一 mismatch 块时链接到单独的采集轴和原始行。多个错误按条列出，不自动挑最后一条。P30 只示 37 拍，周围无证据处留空。仅新模板或用户同意的受控更新启用，未知手写监视器继续缺省“未采集”。

## 7　可重复验证的夹具与操作脚本

### 7.1　准备条件

以下命令交给实施者，**本轮没有执行**。先核对 ref、现有差异和 `CMakeLists.txt`，对新 HEAD 重定位符号。用户批准实施后在专用输出根执行。Python 3.12+、Qt Test、offscreen、真实显示分别记录可用性；在 UNIX 上 CMake 才注册部分 simulation 测试。以 `ctest -N` 清单查漏，缺测试、跳过、模拟、Wine 均单列。保留旧 Tk 行为测试，不为界面改版删除断言。

```sh
git rev-parse HEAD
git diff --stat 57e048cf5815142d351a3f81f203b1c89cb5be88 HEAD
cmake --preset release -B .work/studio-v2 -DSVUT_GUI=ON -DBUILD_TESTING=ON
cmake --build .work/studio-v2 --config Release
ctest --test-dir .work/studio-v2 -C Release -N
ctest --test-dir .work/studio-v2 -C Release --output-on-failure
xvfb-run -a python3 -m unittest discover -s tests -p 'test_*.py'
```

开发分段可在相同 ctest 命令加 `-R 'quick_config|studio_layout|timing_focus|desktop|rm_identity|rm_completion|review|project_tools'`，或 `-R 'transactions|workbench_parity|update_parity|simulation_parity|simulation_gui|simulation_reuse|simulation_replay|failure_diagnosis'`。新增测试须 add_test 并加入相应筛选和 CI，最终无筛选全跑。`native/tests/quick_config.cpp` 现有测试借 activeModalWidget 找弹窗；新页按具名 widget 查找并反向断言无模态窗。`native/tests/layout.cpp` 等原来 findChild 首个 QTableView，要按每页 objectName 精确查找。保存旧测试覆盖语义并更新必要预期，不能让重复命名掩盖回归。

**新增夹具建议**放 `native/tests/fixtures/studio_v2/`，生成物均在 QTemporaryDir / tempfile 下，禁止从客户目录取材。

|夹具|构造与关键判据|
|---|---|
|F1 ports|以 `examples/demo_alu.sv` 为母本，加追踪端口。排序变体依次输入 clk、rst_n、ready_i、req_vld_i、invalid_i、inValid、opcode_i、VALID0、myvldx、vld2_i，另有输出 valid_o 和双向 pad_vld。期望 req_vld_i、inValid、VALID0、vld2_i、ready_i、invalid_i、opcode_i、myvldx。再加未知位宽和 signed 变体|
|F2 legacy|用 v4 生成 `alu_lab` 和 `examples/increment.sv`。覆盖无配置、纯草稿、含 BOM/CRLF、自改注释、缺 marker、重复 ID、同名大小写、父子 external、共享 RM、multi_kind、多 RM、.svh 定义和 tc_sanity。复用 `native/tests/workbench.py:external` 与 `tests/test_live_sync.py` 形状|
|F3 grouped|C-1、C-2、C-3 如 第 5.1 节，给 ID 工厂固定序列，分别有一致/分歧算法。另测两指令同短键、0 成员、有外部引用、复杂定制、手写 include、坏 ownership、新版 schema。主夹具与试验副本用不同路径|
|F4 process|临时 make、编译器、模拟器及查看器记录 cwd、argv、阶段、PID、任务峰值与时间，有阻塞、拒启动、子进程滞留和取消检查点。`native/tests/simulation_gui.cpp,simulation_reuse.cpp,simulation_replay.cpp,simulation.py` 为起点；`tests/regress.sh` 另验旧模板|
|F5 evidence|按 `[SCB MISMATCH]`、`[DIFF]`、summary 和 P30 合成带/不带采集的日志，加入错误 seed、错通道、复位、两处同名事件、缺尾、伪造路径、TIMEOUT、UNCHECKED、>2000 项和 512 KiB 以上日志。保存原 seed 00001|
|F6 desktop|小工程与一万行列表、长中文含空格目录、受限权限源、同大小替换、文件被占用、旧 QSettings 和两个根。用 `native/tests/bench_desktop.py,bench_workflow.py` 对照开页、过滤、回写时延及内存，报告相同数据、平台和分位数|

### 7.2　验收脚本与反例

|编号|操作|必须观察到的结果和禁止行为|
|---|---|---|
|T01|新配置启动 → 打开 F1 → 改用途标注 → F5 → 换项目|概览第一；左上角不展示参数，参数页仍可查看 W=16；端口列无默认声明，长名完整可见，推断不会变用户值或产生 SV diff；模板编辑仅顶部入口|
|T02|拖列到 312 逻辑像素，隐藏依据列，设置分栏约 60/40、排序和筛选 → 切页、模型 reset、F5、重开、换根、重启|按第 3 节恢复，不回到 128。不同根不显示上一个查询；窄到宽恢复原布局；无效状态安全降级|
|T03|F1 两框分别在中间设光标和选区，鼠标双击名称、双击位宽、单击“插入”，再试 F2/Del/粘贴/拖入候选|顺序符合 F1，只有目标框一次变化，另框逐字不变。名称双击一次、位宽零次，不能删改候选，刷新后仍然如此|
|T04|选 A、空、重复 A、B，A 含 `beat.data_a_i`，B 含 AND，交叉组内 OR/AND、原值空/非空和保留/替换/外层两种连接。再试宏、beat_valid、未知引用和清空|跳过、去重数精确，括号按 第 4.1 节，原条件保留默认不可写。无效项阻断整组，预览取消无变化，应用一次撤销。回读无 beat.beat. 或 vif.mon_cb.beat.|
|T05|下拉新建/修改，8 位输入 255、256、−1，16 位范围重叠追加，9 位边界，位宽未知，1 位 0、10、50、90、100、101%|合法值有精确 SV，其他不写，不重复信号或权重。确保原值取消还在，重载再 patch 零差异|
|T06|页内添加 C-2，试重名、未知指令、重复自定义信号；恢复 data_a_i；另用父类设 7，子类改 9 再恢复，父改 11|新增取消无空行。恢复后项目为 inside，父子例最终为 11，无多余局部固定值。复杂手写不可被重排|
|T07|从已筛选 C-2 跳 ADD，快速敲字段，按 Tab/Return/Enter；切预览、切 TC、尝试粘贴、拖入和 IME，再返回|前 80+85 ms 分段继续输入不早弹，停顿后候选正确，有候选时只补一次，无候选正常编辑。只读无写事件，同字体、行号、Tab 与滚动，精确返回 C-2|
|T08|F3 两 ADD、一 XOR 预演→独立根落盘→sync→再 patch；改 ADD 一次并检查两用例|3 个业务注册名各一次，2 个分组文件分别有 2/1 个 TC、各 1 份 RM，2 个 include，保留 sanity；两条 ADD 实际绑定同类。再次写入 0 文件，XOR 字节不变|
|T09|改 C-2 名再改回，原指令改名后恢复，C-2 改到 XOR，删 C-1 至空组，再尝试删带引用指令|caseId 不变，源 1 目标 2，C-2 只出现一次，custom 和两个模型都保留。删除只影响预期段，含引用指令不能删；历史旧名无误链|
|T10|F2 外改、算法分歧、未知 include、冲突大小写、旧项目预览后取消；F3 审阅后同长替换，提交流程逐点异常/强杀、恢复时修改备份|取消前后原根全文件枚举、摘要、mtime 和备份数一致。过期拒写；异常可回滚，中断残留锁和证据不被清掉，备份变更时不自动恢复|
|T11|无选点运行／回归，单选运行，多选 C-1/C-2 右击 C-2 后回归，seed 输入 101 102 101，并行 2；再试 0、01、65、2.5、空和 64|无选不跑，右键仅跑 C-2，回归恰好四对，绝无 XOR；阻塞夹具测在途峰值 2。无效并行不启动，64 有效且实际 ≤任务数|
|T12|在核验、编译、并行执行、第二个 replay 时取消，切页、快速再点启动，模拟迟到回调和顽固子进程|无幽灵启动，无下一条 replay，等待项不补跑，完成项和原始证据不变，锁只在整组退出后释放|
|T13|已有草稿时取消磁盘核对，选择磁盘运行，再改稿／改磁盘；同一会话连续普通运行，改头文件、组文件、模板、产物。另试 fast/debug/coverage|取消无进程与写入，授权不复用。第二次只有证据匹配才走 sim，变更后先编译，失败无旧产物启动；各模式的实际 argv 与解释一致|
|T14|导入 F5，先看 R017，后看 R018，点击第 37 拍；再错配 seed、epoch、通道、删波形、替换同名日志|R017 明写“未采集”，无假跳转。R018 仅匹配时显示复位段 1 的第 37 拍并指日志 84 行。无效证据禁链接，原始摘要不被新记录覆盖|
|T15|两不通过对 (tc_add_smoke,101)、(tc_add_carry,102) 逐对重跑，保留 00001；重复调试、切根、重启、对比快照|只启动两对，非 4 对；UID 不复用；可查原日志；>2000 行不漏失败；删除 TC 或改绑后不能自动冒名重放|
|T16|分别运行 v4 旧模板与 v5 隔离副本，含多 seed、两次回归、换绑后重跑、故障注入及 UVD|自动化核形状，现场核编译、真实注册、比对、数据库和波形。两套报告分开，现场缺失明记未测|

## 8　交给 GPT‑6.2 Sol 的提交顺序与逐项完成清单

**执行约定。** 收到实施授权后从 C01 起做。每个编号一个独立可回退的提交，测试与行为同提交，先记录失败复现再修正。不要提前打开 v5 默认写入，不要改动现有工程作为夹具。每步在报告记录输入 HEAD、变更路径、运行命令、结果、截图或日志、遗留问题、下一步。下表“停”指该能力不能合入或启用，独立任务可继续。回退先关闭对应功能或按依赖逆序撤销本步改动，数据回滚必须另按 第 5.3 节，代码回退无法还原已写工程。

|完成项 / 依赖|输入 → 实施与产物|最小验收、停止条件与回退点|
|---|---|---|
|☐ C01 基线 / 无|原分支 → 固化两种入口、F1–F6 和旧项目字节快照，记录测试清单。新增 `native/tests/fixtures/studio_v2/` 及测试辅助函数|跑 第 7.1 节，记录旧结果与跳过原因。源码已漂移先复核差异；不得把本轮审计当基线通过。回退只移测试辅助|
|☐ C02 壳与导航 / C01|Window → `native/gui/pages/overview.cpp`、QMenuBar、QAction、QStackedWidget 和主题参数。保留旧页适配器，迁出项目工具|T01、project_tools、gui_launch、desktop、timing_focus。菜单缺能力、两种打开路径首屏不一致即停，回到旧导航适配器|
|☐ C03 表格状态 / C02|Grid、Rows、Search → `native/gui/view_state.cpp` 与逐表 action factory，稳定角色 ID；拟 `native/tests/view_state.cpp`|T02、布局测试、任选两表验证右键命中。切页错行或窄窗覆盖正常布局即停，可禁用新偏好 namespace|
|☐ C04 端口目录 / C03|`native/core/workbench/code.cpp:Signals`、portNames → 拟 `native/core/port_catalog.cpp` 纯函数、`native/gui/pages/ports.cpp`；同步候选与补全消费方|F1、T01/T03，新增 `native/tests/port_catalog.cpp`。任何输出、inout、时复位泄漏或推断写盘即停，撤回目录消费者|
|☐ C05 条件编辑 / C04|拆 `signalsMenu` 为 `native/gui/pages/conditions.cpp`，转换/去重进核心；保留时序图、比较值、全部置 0/1 和手输路径|T03–04，扩 `native/tests/quick_config.cpp`、拟 `native/tests/conditions.cpp`，对照 Tk。双触发、改另一个字段或协议回读漂移即停，可退旧 editor|
|☐ C06 激励 / C04|Delegate、quick_values、stim.cpp → `native/gui/pages/stimulus.cpp` 与核心 preset/校验服务，批量复用|T05、quick_config、workbench_parity，拟 `native/tests/stimulus_values.cpp`。不能回读、预览不一致或越界仍应用即停，退新预设，保持老数据|
|☐ C07 用例表单 / C03、04|`Window::caseEditor/alterRows` → `native/gui/pages/cases.cpp`、`CaseForm`，区分局部与有效值。先对接 v4 编辑，分组新增入口待 C11|T06，拟 `native/tests/case_form.cpp` 及旧 external 测试。复杂源码变化、父值被抹除即停，回退表单层|
|☐ C08 只读图 / C01、07|`native/core/workbench/graph.hpp,graph.cpp`、v4 投影、v5 解码、稳定 ID、可写性与冲突分类，先不开写。补 `gui/config.py` 等新格式拒写|拟 `native/tests/group_graph.cpp`，F2/F3、T08/T10 读阶段。旧工程打开有变、标记伪造可接管即停。回退 decoder，v5 继续拒写|
|☐ C09 分组生成预演 / C08|`native/core/workbench/grouped.cpp` 抽分模型、类和 include 发射，`Index` 增组扫描，`sync.cpp` 走分支，首批只返回内存差异|拟 `native/tests/grouped_workbench.py` 验 T08–10 和 v4 全套。未回读、非确定性、用户段变化即停；关闭 v5 预演即可回退|
|☐ C10 事务和审阅 / C09|`native/gui/review.cpp,project_io.cpp` 拆出页内 ReviewPage，`native/core/workbench/layout_migration.cpp` 专门做副本试验；CLI 和 update/migrate 加格式保护，恢复清单持久化|T10、transactions、review、update_parity。先验证非原根与取消，再做隔离落盘。任一步部分写、可绕开确认即停；隔离试验开关默认关|
|☐ C11 RM 与换绑 / C07–10|拟 `native/gui/rm_code_view.cpp`，指令与用例页统一来源、共享影响、返回栈，换绑定两侧差异一起提交|T06–10，rm_identity、rm_completion、拟 `native/tests/rm_navigation.cpp`。预览可写、失焦补全或 TC 丢失即停；退编辑入口、保留只读图|
|☐ C12 运行控制器 / C02、03|从 `simulate` 抽状态机及进程所有权，`native/gui/pages/run.cpp` 内嵌 Diagnostics。将 diskNotice、inspectBuild、environment、停止路径接同一 request|T12–13，原 simulation_gui/reuse 及拟 `native/tests/run_control.cpp`。常规弹窗、旧产物误用、回调越界、残留子进程即停。可切回旧运行入口|
|☐ C13 选择与队列 / C07、12|用例勾选模型、右键、jobs/seed 校验 → `RunRequest`，扩 `native/sim/regress.cpp` 可选事件输出并兼容旧工具|T11–12，扩 `native/tests/simulation.py`，拟 `native/tests/run_selection.cpp`。任务数、峰值、取消后派发不符即停；关闭事件扩展并保留旧 summary|
|☐ C14 结果与历史 / C12、13|拟 `native/gui/run_store.cpp,pages/history.cpp`，按冻结请求保存证据、原 pair 调试和比较，补诊断表菜单|T14–15、simulation_replay、拟 `native/tests/history.cpp`。同名覆盖、串根、截断漏项即停；退历史写入但留存现场快照|
|☐ C15 采集与定位 / C14|先实现缺证据 UI 与严格解析，再在试验模板启用 sample 字段、SCB 日志与采集轴。同步检查生成基准与旧更新兼容|T14，failure_diagnosis、generation_parity、拟 `native/tests/failure_point.cpp`。不能证明归属或影响原调度即关采集，仅保留“未采集”|
|☐ C16 集成与实机 / C05–15|合并各页菜单与状态，跑 F6、多主题、真桌面及第 9 节分组试验。合并重复的外部编辑入口，保留显式菜单|T01–16。任一目标工具不识别分组即不准开放正式迁移。工程状态、用户内容或性能明显回退即逐项定位，不放行|
|☐ C17 发布工程 / C16|后续获发布授权时才处理工具脚本、XCB 闭包、许可、双平台同提交产物及归档。候选提交确定后重复全量检查|按下节签字。缺任一平台或真实工具证据保持候选未通过，退回原版程序与原版工程|

**交接检查。** 每项完成须附可复现操作与实际输出，记录通过、失败、未测、环境受限四类。对仍不可验证的能力保留显式开关、阻断说明和独立测试夹具；不要以隐藏入口、去掉断言或常驻旧弹窗替代完成要求。

## 9　发布门槛与实机签字表

**当前状态：全部候选项未测，未生成任何发布包。** 本节只供后续批准实施与发布时执行。每项填写负责人、机器、时间、源码 SHA、包 SHA256、命令、实测值、证据相对路径、通过/失败/未测、缺陷编号。未测或失败不放行。相同源码允许平台工具链不同，不允许候选目录手工加库后沿用原版本号。

### 9.1　候选一致性和自动化

- [ ] 在干净的同一个 Git 提交构建 Windows x64 与 CentOS 7 x86_64 两个候选，记录完整 40 位源码 SHA、子模块/模板摘要、构建选项、编译器与 Qt 版本、构建镜像和运行库清单。任一平台修补归入受审源码与打包脚本后，重新从同一新提交生成两包并重验。`tools/build_native.py`、`tools/package_native.py`、`tools/verify_native_archives.py` 是现有入口。归档检查器当前硬编码 R3 文件名及 Qt 版本，变更时要更新规则并验同源元数据，不能只核文件名。
- [ ] 开发机分别留 `ctest -N` 与全套结果、Python 对照、v4 字节兼容、v5 读写/恢复、F1–F6、T01–T16 自动部分、模拟 make/uvs/uvsim/uvd、截图和性能报告。补 Windows 可编译的进程测试和 Job Object 夹具，不把 UNIX-only 测试缺席当通过。`native/tests/package_smoke.py`、`native/tests/el7_runtime.sh`、`tests/windows.ps1` 按各自平台跑，未安装可选语法检查器明确跳过。保留故障日志，确认没有应用源码目录和 Python 运行依赖泄漏到原生内置流程。
- [ ] 分别验证原生内置模板与已存在的 Python/自定义 Makefile 工程。没有 Python 的目标机必须能运行原生标准流程；旧模板所需外部依赖须预检说明，不在目标机自动下载或修改项目。仿真器本体和许可证由现场已有 EDA 环境提供，不纳入应用分发包。

### 9.2　真实 Windows x64 桌面

- [ ] 物理机或受控真实 Windows 桌面会话，非 Wine。离线普通用户解压，核 SHA256 和依赖清单，确认 qwindows.dll、Qt、工具链运行库实际来自候选或认可的系统目录。测中文、空格、长路径、只读目录、文件被编辑器占用及恢复。保存实际系统版本与显示缩放。
- [ ] 双击、CLI 调 GUI、当前窗和新窗开工程，按 P01→04→07→09→10→11→13→25→17 操作，核鼠标主线、中文输入法、混合 DPI、多显示器、800×560、深浅色、剪贴板、焦点、Tab/Enter、防抖、过滤及重启偏好。用例页不得改 RM。
- [ ] 在真实 Windows 进程环境验证 make 启动、缺命令、快速退出、停止整树、句柄释放、关闭窗口、文件占用和重复回写。若没有 Windows 版商业工具，标“Windows 商业工具未测”，不可用模拟进程声称真实 UVS/UVD 已过。商业工具签字另在目标执行环境完成。

### 9.3　CentOS 7 x86_64、ABI 和 XCB 闭包

- [ ] 取回现场 xcbfix1 的原包、独立摘要、库文件列表、来源/许可证和已知缺库机基线后比对。拿不到时将“现场增补清单未知”记入风险，以独立递归解析和现场缺库复验建立新证据，绝不把 `57e048c` 当作修补后的可复现包。`EL7_SYSTEM` 里 libxcb、icccm、image、keysyms、render-util、randr、shape、shm、sync、xfixes、xkb、util、libxkbcommon 和 x11 等不能只靠白名单消掉告警。
- [ ] 以 GUI、Qt Core/Gui/Widgets/XcbQpa、可选 Concurrent、`plugins/platforms/libqxcb.so` 为起点，递归读取每个 ELF 的 NEEDED 和实际加载路径，并用运行期插件诊断补查动态加载。对目标缺失的 XCB/XKB 及其传递依赖按架构、SONAME 和真实源包收集到私有 lib，保留许可与对应源码义务。禁止从较新系统随意复制库、打包替换 glibc 或依赖开发机全局环境。保留明确最小系统基座和原因，每一非基座依赖须在包内可解析。
- [ ] 对 CLI、GUI、Qt、平台插件和补入的每个 SO 执行 `tools/check-el7-abi.sh` 和独立 `readelf --version-info` 核对，要求 **GLIBC ≤2.17、GLIBCXX ≤3.4.19**，保留现有 CXXABI ≤1.3.7 检查。检验 GUI 与私有库、插件分别按现有 `$ORIGIN/../lib`、`$ORIGIN`、`$ORIGIN/../../lib` 定位，CLI 不依赖私有 Qt。记录 `ldd -r` 和实际载入映射，缺符号或解析错库即失败。
- [ ] 在**缺少原需补入库的 EL7** 保存启动前证据，避免宿主库或镜像已装库掩盖问题。普通用户、断外网、无需 sudo、无需全局改 LD_LIBRARY_PATH，保留现场 EDA 环境。校验包后执行 `bash verify-el7.sh --gui`，再真实启动 xcb 桌面窗口。记录 DISPLAY、X11 转发或本地显示、Qt 插件诊断、中文显示、文件对话框、缩放与 800×560。缺库时以独立破坏性测试副本复现错误，再用原候选恢复，不能在目标机安装系统包。offscreen、CLI 自检或单台已装齐库的机器不足以签字。
- [ ] 从候选 GUI 启动真实工具，核对子进程不加载包私有 Qt/XCB 冲突库，保留原有 EDA 许可和库环境，不写 shell 初始化文件。目标机无需联网获取任何依赖；若现场许可本身有网络要求，应记录并使用既有授权条件，不能把未取得许可证计作成功。

### 9.4　真实 UVS/UVD 的分组验证与阻断条件

1. [ ] 同机、同工具版本、同参数，在原有组织的验证副本和分组试验副本分别编译。记录真实 uvs、uvsim、uvd 的路径、版本、cwd、脱敏 argv、退出状态和许可情况。核对 `tb/tb.f`、`dut_pkg.sv` 的 include 解析没有回指旧根，编译器只认一次模型和注册，每个组只有一份文件。若外部工具按文件名发现 TC 或多注册失败，停止开放 v5。
2. [ ] 在两根分别以 101、102 运行 C-1、C-2、C-3，先串行后并行 2。两个 ADD 都必须实际调用同一 RM 类，XOR 独立。记录实际注册名、TC、seed、命中指令、检查位与 SCB 次数、返回码、日志和结果差异。纯净版本应有有效比对，未检查不算通过。另在隔离夹具中有控制地注入 carry_o 故障，证实两条 ADD 对同一算法修改有响应、XOR 不受影响；移除注入后重编复验。
3. [ ] P13 只选两条 ADD、输入 101 102、jobs 2、wave 1、cov 0。核四个不同日志与波形、无 XOR、实际并发不超 2。在仅 C-2/102 注入故障的变体中核 3 PASS 和 1 FAIL。重跑该对生成单独 replay；重复调试不覆盖原文件。覆盖率另开一轮 `COV=1` 验 report 和 cov_gui。停止在编译、并行、重放各一次，等待所有子进程退出和许可释放。
4. [ ] 验普通复用与强制重编，等长改 RTL、嵌套 include、替换可执行文件、修改分组 RM 后均须重判。核对使用磁盘原版、取消核对、确认回写后的实际生效差异。改名、换指令、删最后一例后重新编译并逐例运行，验证无残留注册、未误删和空组兼容。审阅恢复后再跑旧用例。
5. [ ] 用同次设计库和 wave 文件真正打开 UVD，对照日志与波形值。旧日志核“未采集”且点不了假定拍。新模板若已启用采集，跨 reset、停使能、多延迟、同拍多输出时核对复位段、拍号和日志原行与波形事件相符；不符关闭拍定位并记录缺陷。不能拿模拟进程、打印命令或被打开的空窗口替代实际载入。

### 9.5　归档和回滚

- [ ] 每个候选分别归档原始不可变包、包外 SHA256、包内 SHA256SUMS、dependencies.json、完整 Git SHA 与构建记录、Qt 对应源码伴随包、XCB 等第三方来源与许可、工具链版本、ABI 和递归依赖报告、测试清单、原始日志、截图、重现夹具和平台验收签字。另存上一验收包和哈希。校验和须在构建端、传输后和目标解压后三次核实。历史校验和未取得时留空待收集，禁止猜填。
- [ ] 回滚基线分开记录。应用源码是 `57e048cf5815142d351a3f81f203b1c89cb5be88`；EL7 现场可用基线是用户已验证的 xcbfix1 **原制品**，需确认文件与摘要；Windows 上一可用制品及哈希待核查。工程回滚优先切回保留的原 v4 根，v5 有后续编辑时先导出，不以旧工具强写。事务恢复须核对原、新摘要及备份。发现漏注册、写错文件、证据串用、调用失败、ABI 越界或缺库时，冻结新写入与分发、封存失败实例、恢复经验证程序与对应根、重跑一次基线用例并复开波形。
- [ ] 只有同源双包、自动回归、真实 Windows、缺库 EL7、真实 UVS/UVD、迁移与回滚证据全部齐全并经复核，才可作发布决定。本轮交付止于设计评审。
