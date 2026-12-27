# FLOW 详细设计

依据 [spec.psv](../spec.psv) 的 P03、P04、P05、S10。交付为 [独立 SystemVerilog 组件](../../../examples/ready_valid/README.md)，可直接用 Icarus 运行。Python 只用于回归编排、参考轨迹和临时变体。未修改已有固定延迟模板及其用户区，没有新增 CLI 或 GUI 开关。现有生成器不会自动选择这些模块。

## P03 弹性握手驱动

[rv_driver.sv](../../../examples/ready_valid/rv_driver.sv) 包含 `rv_driver #(WIDTH)` 和 `rv_stability #(WIDTH)`。两者均使用一个时钟、低有效异步复位。数据宽度为正数，默认 8 位。握手在时钟上升沿采样。

| 接口 | 语义 |
|---|---|
| `source.send(word, accepted)` | 一个生产者串行调用。参数 word 为 WIDTH 位四态值，accepted 是任务返回的二态结果。首次可在下降沿调用，后续可在上笔返回后立即调用 |
| `valid, payload` | 驱动器用非阻塞赋值提交，保持到 valid 和 ready 都四态全等于 1 的上升沿。在接受沿后释放，连续调用可无气泡换到下一字 |
| `ready` | 由接收方驱动。0、X、Z 均不消费，驱动继续等待 |
| `rst_n` | 复位期间调用返回未接受。等待期间的下降沿打断任务，同一时隙的 NBA 阶段释放 valid 并清数据，返回未接受，释放复位后不会重发 |
| `rv_stability.violation` | 上拍请求被阻塞时保存载荷。本拍在采样沿检查 valid 不得撤回且载荷四态相等，覆盖最终接受沿。cancel 只豁免上一笔被取消的保持义务 |

[rv_checker.sv](../../../examples/ready_valid/rv_checker.sv) 分别对请求和响应实例化稳定性监视器。请求比较载荷，响应比较代次、序号和载荷。违约首因分别是 REQ_UNSTABLE 和 RSP_UNSTABLE。valid 或取消控制未知时记录 UNKNOWN_CONTROL。ready 未知时不算传输。连续不响应时 send 不自行吞掉请求，例程另设仿真看门狗。不得并发调用同一实例的 send，禁止在采样沿以阻塞赋值竞争修改握手输入。

## P04 动态输出匹配

### 数据接口与匹配

`rv_checker` 参数 WIDTH、CAPACITY、MAX_LATENCY 默认分别为 8、64 和 32。队列容量为正数，延迟上限允许为零。每个 req_valid 与 req_ready 同为 1 的工作沿，检查器按接受顺序记录当前 epoch、next_seq、tick 和 expected_rsp。req_payload 参与稳定性检查，expected_rsp 由外部参考函数或连线给出，允许不同于请求值。响应端输入 rsp_valid、rsp_ready、rsp_epoch、rsp_seq、rsp_payload。

epoch 和 next_seq 为 64 位标签输出。对端在接受沿采入更新前的值，标签输出随后在 NBA 阶段更新。示例 [rv_demo.sv](../../../examples/ready_valid/rv_demo.sv) 将这两个标签和数据一起经过真实 FIFO。若接入无标签的 DUT，需要能独立保留请求与响应关联的适配器。单靠数据相等不能区分重复数据、旧响应或重发。

同拍先取消，再接收请求，最后处理响应，允许零延迟。采用固定容量顺序表，删除后向前移位，多留一个临时位置支持满载同时进出。拍末仍超过容量立即 fatal，不静默丢弃。一个请求对应一笔响应。只允许当前代队首匹配，不支持跨 ID 乱序。

### 时间、失败及终判

- tick 从 C0 开始，按每个非复位上升沿递增，含反压和空拍。ACCEPT 是请求握手拍。AVAILABLE 是匹配队首的 rsp_valid 首次为 1 的拍。COMPLETE 是该响应与接收方握手的拍。保持期间不会重复登记可用时间。
- 上限约束 `AVAILABLE - ACCEPT <= MAX_LATENCY`。等于上限合法。在首个超限拍才出现报 LATE，超限拍仍未出现报 TIMEOUT。整个等待按协议工作时钟计，包括前序响应造成的队头阻塞。已可用的同一笔等待 ready 不再触发首次可用超时。无限反压由调用方看门狗兜底。结束时有在途项报 MISSING。
- 后序先到报 GAP，已消费或已撤销的早期序号再次出现报 REPLAY，空队列收到新序号报 EXTRA。标签未知报 UNKNOWN_TAG。错误代次报 STALE，不弹出当前队首。匹配完成时任一侧数据含 X/Z 报 UNKNOWN_DATA，已知不等报 DATA。CHECKED 表示已进行比较，数据比较失败也会计入并置失败标志。
- 首个错误输出一条 `[FLOW_ISSUE]`。failed 跨复位保持，后续检查可继续但不覆盖首因。完成后在非采样沿调用 `finish_check()`，核对守恒、在途和非零比对，打印 `[FLOW_SUMMARY]`，失败时执行 `$fatal(1, "FLOW_REJECT")`。这些记录是独立示例的诊断，未混用产品 V1 字段和首错协议。

## P05 复位与清空

| 优先次序 | 范围及计数 | 后续处理 |
|---|---|---|
| 异步 RESET | 取消当前代全部已接受、未完成项。连续保持低只处置一次 | epoch 加 1，next_seq 清零，tick 暂停但不回退。驱动中尚未接受的字由 P03 放弃，不计入 CANCELLED |
| 同步 FLUSH | 清空本沿前全部未完成项，优先于 KILL | 代次和接受序号继续。同沿新接受的字保留 |
| 同步 KILL | 仅取消 kill_epoch、kill_seq 同时匹配的一项，支持队中删除 | 其余顺序不变，未命中记录移除 0。未知键报 UNKNOWN_KILL。取消已可用的队首时允许响应端撤回被取消的字 |

RESET、FLUSH 和 KILL 产生 `[FLOW_CANCEL]`，含 REASON、CYCLE、EPOCH、SEQ、BEFORE、REMOVED、AFTER。整批取消时 SEQ 为短横线。KILL 记录请求取消的代次与序号。FLUSH 和 KILL 是检查器侧的取消通知，对端需执行一致的撤销操作。被取消项不作比较。任意终态要求 `ACCEPTED = CHECKED + CANCELLED + PENDING`，只有取消记录或完全没有比较都报 UNCHECKED。代次和序号使用范围限于 64 位计数不回绕的一次测试。

## S10 FIFO 边界模板

[rv_fifo.sv](../../../examples/ready_valid/rv_fifo.sv) 为单时钟 FIFO 示例。[fifo_boundary.sv](../../../examples/ready_valid/fifo_boundary.sv) 内的 fifo_boundary 是可连接其他同协议 FIFO 的激励及参考检查模块，fifo_demo 为直接运行的顶层。两侧同配 WIDTH、DEPTH、FULL_BYPASS、LOW_WATER、HIGH_WATER。深度和位宽均须为正，水位满足 `0 <= LOW_WATER <= HIGH_WATER <= DEPTH`。深度 1 默认门限 0 和 1，其余深度默认为 1 和 DEPTH−1。

- empty、full 分别指占用为 0、DEPTH。low 在占用不高于低门限时拉高，high 在占用不低于高门限时拉高。计数宽度为 `$clog2(DEPTH+1)`。读写指针在 DEPTH−1 显式回零，深度 1 保留一位指针。
- 空时同拍读写只入队，无空直通。满时 FULL_BYPASS=0 只出队，待写字保持到下拍重试。FULL_BYPASS=1 且接收方就绪时出旧字并收新字，满时没有读仍阻塞写。读写同址时在上升沿采旧队首，写入在 NBA 生效。
- 测试从空读、空时同时读写开始，非单深度再作一次未满交换，填满后尝试阻塞写，连续执行 2×DEPTH+1 轮满时交换或读后重试，最后排空再空读。用独立移位数组预测内容，依据请求、参考占用和策略推导握手，避免用 DUT 自己的标志计算期望。
- 每个上升沿核对传输前状态与 ready，下降沿核对更新后占用、空满、水位、有效性及队首。levels 位图记录每个到达的占用值。首个差异输出 `[FIFO_ISSUE]` 后 fatal。成功要求覆盖全部水位、实际经历阻塞和空读、写读守恒并排空，输出 `[FIFO_SUMMARY]`。
