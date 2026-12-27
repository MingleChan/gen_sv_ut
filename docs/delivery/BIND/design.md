# BIND 详细设计

依据 [spec.psv](../spec.psv) 的 I02、I03。原生 C++20 接口见 [bind.hpp](../../../native/core/bind.hpp)，实现见 [bind.cpp](../../../native/core/bind.cpp)。使用项目内置 nlohmann JSON、UTF-8 路径转换和端口分词器，无 Qt 或 Python 运行时依赖。

## I02 时钟复位确认

### 接口和只读边界

`int svut::bind_cli(const std::vector<std::string>& args)` 接收从 `bind` 开始的参数。用法为 `svut bind PROJECT [--bindings OVERRIDES.json]`，支持 `bind --help`。正常分析返回 0，标准输出是单个 JSON 文档。存在待确认项仍能成功生成报告。调用方依据 status 和 requires_confirmation 处理歧义。参数、文件、JSON 或覆盖冲突错误返回 2，诊断在标准错误，标准输出不打印部分分析结果。

只读取 PROJECT 下的 `.ut-state.json` 和显式指定的覆盖文件。相对覆盖路径按进程当前目录解析。使用 dut.module、dut.ports、dut.params 和时钟复位提示。保留端口原始声明，借此区分打包和非打包维度。不会读取 dut_file 指向的 RTL、执行 filelist 命令、更新工程状态、改写 SV 或创建锁与备份。分析反映快照，不能判定磁盘 RTL 是否已更新。I01 的文件依赖解析在本包之外。

### 推断和选择

1. 只接受一位、宽度已知的 input。输出、双向、宽总线和未知宽度均不能作为时钟或复位。has_clk_port 或 has_rst_port 为真时采纳对应状态名作为提示，仍需命中真实合格端口。TB 自建信号不会凭空增加端口。
2. 按端口词元识别 clk、clock、aclk、pclk、rst、reset、rstn、aresetn 等和数字后缀。候选保留 port、name_match、state_hint、source。source 为 state、name 或 user，状态名即使来自生成时的默认选择也不会被当作人工确认。
3. clock.edge 默认 posedge，edge_source 为 template_default。reset.polarity 按 rst_n、rstn、resetn、_ni、_b、_l 等负有效命名建议 low，来源 name。其他默认 high，来源 default。现有快照不记录当年实际选择的沿和极性，不从 RTL 推测。用户显式设置时属性来源为 user。
4. 无候选为 missing。一个无歧义候选为 suggested。多个候选或同一端口有时钟和复位两种解释时为 ambiguous，selected 为 null，requires_confirmation 为 true。显式绑定为 confirmed，保留其他候选和来源用于复核。确认仅覆盖用户提供的值，未提供的沿或极性仍标明推断来源。

### 保存和恢复

覆盖文件是 JSON 对象。schema 可省略，提供时必须为整数 1。module 可省略，提供时须与快照一致。端口名区分大小写。以下示例同时演示 I03 手工标注。

```json
{
  "schema": 1,
  "module": "dual",
  "clock": {"port": "clk_b", "edge": "negedge"},
  "reset": {"port": "rst_n", "polarity": "high"},
  "ports": {
    "start": {"role": "valid", "channel": "user0"},
    "grant": {"role": "ready", "channel": "user0"},
    "opaque": {"role": "payload", "channel": "user0"}
  }
}
```

clock 和 reset 可独立省略。提供时须指定 port，edge 取 posedge 或 negedge，polarity 取 low 或 high。手工选择可使用无常规命名的合格输入。禁止同一端口兼任时钟、复位或流角色。拒绝未知覆盖键、重复 JSON 键、嵌套深度超过 64、重复端口及方向不一致的声明。

报告标识为 `report=svut.bind.v1`。bindings 仅保留用户编辑并补齐 schema、module 和 ports。调用方可把标准输出重定向至工程外的新文件，下一次将该报告或单独的 bindings 对象交给 --bindings。读完整报告时只恢复其中的 bindings，其余建议从当前快照重算。恢复时重新校验模块、端口、方向和约束。未传 --bindings 时不自动加载上次配置。

## I03 信号用途分组

### 宽度与声明

每个 ports 条目包含 name、direction、text、width、width_source、role、source、channel、channel_source。direction 直接取 dut.ports 的物理方向。width_source 为 declaration、parameter_default 或 unresolved。

支持 logic、wire、bit、reg 等标量和常见整数类型，支持多维打包范围。边界接受十进制整数、具有简单十进制默认值的参数名及参数加减十进制常量。每维计算两端之差的绝对值加一，累乘前检查溢出。自定义类型、非打包数组、未解析参数、复杂表达式、超过有符号 int 范围的结果均返回 JSON null，保留 text。默认参数值只描述状态文件中的声明，不代表实例化展开值。

### 方向、通道和冲突

- 复用 port_catalog.hpp 的分词规则，支持下划线、驼峰和数字后缀。按 valid/vld/tvalid、ready/rdy/tready、opcode/op/cmd、payload/data/tdata/din/dout/result 建议用途。优先识别 data_valid 中的控制词。invalid 不匹配 valid。
- 去掉角色词和物理方向标记形成通道，保留流编号。未命名流按传输方向使用 input 或 output。有效通道存在时，data_a_i 和 data_b_i 可归入通用输入流，精确匹配的具名通道优先。s0 和 s1 可以是独立编号，S/M 方向提示只用于 AXI Stream 形式。
- valid 和 payload 顺传输方向，ready 必须反向且有唯一 valid。valid、ready 均要求已知一位。opcode 按 DUT 输入控制分析。inout 不作自动绑定。物理 i/o 前后缀与逻辑 in/out、rx/tx 前缀分别校验。无适配方向的自动建议退回 unknown，source 标明冲突原因。没有 valid 的同向载荷或 opcode 可以形成不完整组，缺失的握手端口显示 null。
- 同组多个 valid 或 ready 不按端口顺序取首项。没有用户选择时冲突项标为 unknown。一个显式选择优先于自动建议，两个同角色显式选择报错。channels 按名称输出，包含 name、传输 direction、valid、ready、opcode 数组和 payload 数组。
- 手工 ports 以实际端口名为键。role 可取 valid、ready、opcode、payload、unknown。channel 可选，使用字母、数字、下划线或美元符号。unknown 用于撤销建议，不接受 channel。显式角色和通道来源分别标为 user。人工命名可替代名称启发式，但不能改物理方向或宽度，也不能违反握手配对规则。未知类型可标为 payload，宽度保持 null。

该命令输出候选和建议，不会接入生成器的协议配置、仿真驱动或 GUI。复杂接口需设计师根据原始声明确认。
