# DSC（Display Stream Compression）编码器验证总报告

**源码**　[受测硬件设计](../rtl/) · [整帧顶层](../rtl/dsce_frame_top.sv) · [项目软件 C 模型](PROJECT_C_zh.md) · [周期精确 C++ 模型](../examples/dsc_chronon_frame/framework/frame_model.hpp) · [模块实现](../examples/dsc_chronon_frame/models/) · [硬件与模型对照表](#rtl-与周期精确-c-模型源码对照)

## 摘要

DSC（Display Stream Compression，显示流压缩）编码器接收原始像素和编码参数，将图像划分为可独立编码的矩形区域（切片），交给两个切片核并行处理，最后按规定顺序输出压缩码流。

本次验证的对象是 DSC 1.2b 编码器的[寄存器传输级设计](../rtl/)（Register Transfer Level，RTL）。这份 RTL 由 GPT（Generative Pre-trained Transformer）生成，与配套的[项目软件 C 模型](PROJECT_C_zh.md)同属设计版本 `ed696616`。本仓库提供 [RTL 与周期精确 C++ 模型源码对照](../rtl/README.md#按模块查看源码)、[软件 C 模型的参考输出](../README.md#准备整帧复现输入)和[版本清单](../examples/dsc_chronon_frame/results/source_manifest.json)。

我们用 DeepSeek Harness（DSH）组织两层验证。[FM-Agent](https://arxiv.org/abs/2604.11556)（FM 指形式化方法，即 Formal Methods）结合项目软件 C 模型和从 RTL 提取的语义抽象语法树（Abstract Syntax Tree，AST）生成模块函数。我们将这些函数接入 C++ 框架，构建周期精确 C++ 模型，再依据 FM-Agent 推导的模块规约和检查点（Checkpoint，编号前缀为 `CK-`）设计测试。

**第一层校准模型。** 用项目软件 C 模型逐帧核对周期精确 C++ 模型输出的图像参数集（Picture Parameter Set，PPS）、压缩码流和分块长度。校准通过后固定模型和配置。

**第二层并行验证原 RTL。** 验证程序既能运行完整的周期精确 C++ 模型，也能单独调用其中的模块函数。整帧测试逐拍核对模型与 RTL 的顶层接口和两个切片核的关键状态。模块单测向模型函数和对应的 RTL 模块施加相同输入，逐拍检查状态转换，或逐组比较计算结果。整帧测试与模块单测可同时开展，不同帧和相互独立的测试组可并行执行。

在 **237 次整帧测试**中，编码结果均与项目软件 C 模型一致，周期精确 C++ 模型与原 RTL 累计对照 **13,757,706 拍**，受检信号均一致。另用 **12 帧**测量并行效果。同一批用例串行执行需 **74.64 秒**，最多同时运行 12 帧时仅需 **24.92 秒**，加速约 **3 倍**。

我们还评估了同一份 RTL 的功耗、性能和面积（Power, Performance and Area，PPA）。映射到 [ASAP7](https://asap.asu.edu/)（Arizona State Predictive 7 nm）标准单元库后，标准单元总面积为 **0.3081 mm²**，不含大容量存储宏。[静态时序分析](reports/README.md)（Static Timing Analysis，STA）工具 OpenSTA 测得，块预测的最慢路径需要 **22.444 ns**，超过每拍 **4 ns** 的预算。另行统计的 84 个大数组共需 **980.1 KiB**（kibibyte），是后续设计采用的 64 KiB 存储参考目标的 **15.31 倍**，其中输入和输出缓冲占 **93.1%**。

**结论：GPT 生成的 DSC 编码器通过了本次整帧功能验证，但未满足物理实现所要求的 250 MHz 时序目标，且存在存储器面积过大的风险。**

## 结果一览

### 模型表现与开销

Kimi 与 MiniMax M4 分别为同一设计的 18 个模块生成检查点。**Kimi 有 62 条检查点按原要求通过验证，M4 有 53 条。** 计入修订后，M4 通过 128 条，比 Kimi 多 31 条，生成规约、检查点和测试所用的 Token 约为 Kimi 的 2.42 倍。

| 实验环节 | 模型 | 产出或验收结果 | Token 用量 | 耗时 |
| --- | --- | --- | ---: | ---: |
| [生成与适配模块 C 函数](../examples/dsc_chronon_frame/README.md#deepseek-实际开销) | DeepSeek V4.1 Flash | 周期精确 C++ 模型使用的模块 C 函数 | 3,561,066 | 请求累计 794 秒 |
| [生成规约和检查点](#kimi-与-m4-编写检查和测试) | Kimi K3.1 Pro（Low） | 生成 193 条检查点 | 1,734,209 | 12.8 分钟 |
| 生成规约和检查点 | MiniMax M4（Max） | 生成 328 条检查点 | 2,550,106 | 38.0 分钟 |
| [编写和修订测试](#kimi-与-m4-编写检查和测试) | Kimi K3.1 Pro（High） | 共通过 97/193 条（50.3%） | 866,896 | 52.7 分钟 |
| 编写和修订测试 | MiniMax M4（Max） | 共通过 128/328 条（39.0%） | 3,739,850 | 73.1 分钟 |

**50.3% 和 39.0% 是检查点验收率。** 分母是各模型生成的全部检查点，包括暂时缺少激励或判据的条目。实际触发后，Kimi 的 98 条中有 97 条通过，M4 的 128 条全部通过。[第 4 节](#kimi-与-m4-编写检查和测试)列出剩余缺口。

表中统计验证阶段的开销。为生成模块函数，FM-Agent 共调用 DeepSeek V4.1 Flash 81 次。其中 80 次用于整帧模型，部分请求并行，实际用时 **430 秒**。

从生成规约和检查点到编写、修订测试，Kimi 和 M4 分别使用 **2,601,105 Token** 和 **6,289,956 Token**。两组测试用时均含独立复核和仿真，复核由 DeepSeek V4.1 Flash（High）完成，分别另用 852,432 和 994,607 Token。[逐次用量和计时方法](../examples/dsc_chronon_frame/M4_REPORT_zh.md#token-和耗时-1)

### 验证结果与问题定位

| 验证内容 | 主要发现 |
| --- | --- |
| [整帧对照](#三批整帧实验各测了什么) | 模型对照实验用 3 帧校准周期精确 C++ 模型，另用 12 帧与 RTL 对照，440,225 拍全部一致。覆盖率实验的 237 次整帧测试包括 105 次定向测试和 132 次约束随机测试，全部通过。 |
| [并行验证](#并行快在哪里) | 12 帧并行对照比串行节省 **49.72 秒**。在另一批专项测试中，系统把 25 条检查点分为 13 组，最多同时运行 4 组，**25 条全部通过**。 |
| [输入缓冲单测](#输入缓冲的读写时序) | 在两个缓冲区均满、下游释放空间等场景下，用独立软件队列核对接收时刻和数据顺序。当前周期精确 C++ 模型和原 RTL 均通过 **48 组**测试。 |
| [独立复核](#两组模块检查修订了什么) | 在独立审计对照中，MiniMax M4 发现原测试漏掉了一种情况，即在同一拍释放一个缓冲区并向另一个写入数据。Kimi 补齐检查后，6 个新用例通过。 |
| [两种模块测试方式](#两种模块驱动的实测对照) | 采用通用验证方法学（Universal Verification Methodology，UVM）搭建测试环境，再用 C++ 直接驱动同一版 RTL 做对照。两种方式下，切片控制器 2,290 拍、像素前端 687 组的输出均与 C 参考函数一致。UVM 的 90 条常规检查全部通过。 |
| [超长位宽](#超长的是哪个量为什么报错) | 31,872 位工作状态触发静态检查告警。综合后，与该状态关联的 17,172 个触发器占单核触发器的 59.7%。 |
| [存储需求](#大容量存储需求与-sram-面积) | 仿真前预检与综合后统计一致。84 个大数组共需 **980.1 KiB**，是 64 KiB 参考目标的 **15.31 倍**。其中输入和输出缓冲占 **93.1%**，是存储器面积风险的主要来源。 |
| [时序与面积报告](reports/README.md) | OpenSTA 检出 **61,859 个建立时间违例端点**，最差裕量为 **−18.444 ns**。综合工具 Yosys（Yosys Open SYnthesis Suite）统计的标准单元面积为 **0.3081 mm²**，OpenSTA 估算的功耗为 **188.70 mW**。两项均不含大容量存储宏。 |

[架构与验证顺序](#1-架构与验证顺序) · [系统工具链与分工](#系统工具链与分工) · [DSH 运行方式](#2-deepseek-harness-如何运行验证) · [整帧实验](#三批整帧实验各测了什么) · [UVM 示例](#uvm-测试例子控制器等待两拍) · [检查点与模型开销](#4-检查点质量与模型开销) · [覆盖率与并行](#5-覆盖率软件测试方法与并行) · [时序与 PPA](#7-时序与-ppa-基线) · [复跑方法](#8-复跑范围) · [总结与讨论](#总结与讨论)

## 1. 架构与验证顺序

下图展示原实验的完整流程。本版本保留固定计划和本地执行程序，可在不调用在线模型的情况下复核结果。[复现范围与命令](../README.md#离线核对实测结果)

编码器顶层 [`dsce_frame_top`](../rtl/dsce_frame_top.sv) 负责调度两个[切片核](../rtl/dsce_top.sv)。输入缓冲保存待编码的像素，两个核并行压缩各自负责的切片，输出缓冲按行、列顺序送出码流。整个设计包含 **18 种模块、48 个实例**。

Slang 解析 RTL 得到语义 AST。脚本从中提取实例与连线，生成 C++ 框架，并将模块连接写入 YAML（YAML Ain't Markup Language）配置文件。FM-Agent 结合 AST 和项目软件 C 模型生成各模块的 C 函数。周期精确 C++ 模型按配置连接各模块，逐拍完成计算和状态更新。

FM-Agent 将模块规约中的验证要求按三级组织，依次为功能组（Functional Group，`FG`）、功能点（Function Point，`FC`）和检查点（Checkpoint，`CK`）。`FG`、`FC` 和 `CK` 是 FM-Agent 规定的标签前缀。测试计划和实测结果沿用规约中的编号，便于逐条追溯。例如，[切片控制器规约](../examples/fmagent_tri_module/cases/specs/dsce_slice_ctrl_spec.md#predict-gate-at-group-init)中的 `FG-GROUP-ROW → FC-PREDICT-SAMPLES → CK-PREDICT-GATE` 要求检查控制器何时可以开始预测、何时必须等待。

DSH 通过模型上下文协议（Model Context Protocol，MCP）调用本地验证程序。整帧验证通过后，流程调用 Yosys 和逻辑综合工具 [Berkeley ABC](https://people.eecs.berkeley.edu/~alanmi/abc/starting.htm) 生成门级网表，再用 OpenSTA 分析时序和功耗。

```mermaid
flowchart TB
    C["项目软件 C 模型<br/>编码算法与整帧参考结果"]:::source
    S["GPT 生成的 DSC RTL<br/>Slang 提取语义 AST"]:::source
    D["DeepSeek Harness<br/>通过 MCP 调度验证"]:::source
    C --> A["FM-Agent 调用 DeepSeek<br/>生成模块 C 函数"]
    S --> A
    S --> Y["脚本生成 YAML 连接配置<br/>和 C++ 模块框架"]
    S --> R["存储预检<br/>统计各模块的缓冲容量"]:::cost
    D -.-> R
    A --> M["周期精确 C++ 模型<br/>逐拍计算并更新状态"]:::model
    Y --> M
    R --> V["第一层 · 校准周期精确 C++ 模型<br/>核对整帧编码结果，固定模型和配置"]:::check
    C -->|整帧参考输出| V
    M --> V
    S --> K["FM-Agent 生成模块规约<br/>FG → FC → CK"]
    D -.-> K
    V --> T["按检查点编写测试计划<br/>生成激励和判定条件"]
    K --> T
    T --> A1["开发用例试跑<br/>独立模型复核测试"]
    A1 -->|退回修订| T
    A1 -->|疑似设计问题| STOP["暂停并保留证据"]:::result
    A1 -->|批准| B["第二层 · 并行验证原 RTL<br/>复用已校准的模型和配置"]:::check
    B -->|不同帧并行| F["整帧测试<br/>用新图像复核编码结果"]:::check
    F -->|与软件 C 模型一致| V2["每帧按时钟逐拍对照<br/>顶层接口和两个切片核的关键状态"]:::check
    B -->|独立测试组并行| U["模块单测<br/>模型函数与对应 RTL 使用相同输入<br/>逐拍检查状态或逐组比较结果"]:::check
    V2 -->|逐拍通过| N["Yosys 与 ABC 综合<br/>复核存储，统计逻辑面积"]:::cost
    N --> STA["OpenSTA 分析<br/>关键路径、时序裕量和功耗"]:::cost
    V2 --> E["检查点验收与覆盖率"]:::result
    U --> E
    E --> Q["验证总报告"]:::result
    STA --> Q
    classDef source fill:#f2f5f9,stroke:#71839c,color:#1c304b
    classDef default fill:#f8fafc,stroke:#97a9c3,color:#173853
    classDef model fill:#e4f0ff,stroke:#4a81bd,color:#123e71
    classDef check fill:#e3f6f1,stroke:#479885,color:#114e40
    classDef cost fill:#fff1d9,stroke:#bc8947,color:#714817
    classDef result fill:#eeecff,stroke:#897cbc,color:#372e72
```

**整帧测试检查模块协同。** 校准通过后固定周期精确 C++ 模型的可执行程序和 YAML 配置。正式验证选用未参与校准和测试修订的新图像。每帧先用项目软件 C 模型复核编码结果，再按相同的配置、像素和接收时序运行原 RTL。程序按拍号对齐两份记录，检查顶层握手、有效数据和两个切片核的选定状态。例如，第一层核对 PPS 的 128 个字节，第二层还要检查最后一个字节是否在首个像素被接收之前传完。[逐拍比较代码](../examples/dsc_chronon_frame/tools/frame_checks.py#L47-L119)

**模块单测检查具体函数。** 以切片控制器为例，给 [`dsce_ctrl_next()`](../examples/dsc_chronon_frame/models/controller/module.c#L27-L32) 和 [`dsce_slice_ctrl`](../rtl/dsce_slice_ctrl.sv#L38-L42) 相同的输入序列，逐拍检查下一状态和样本索引。在一个 109 拍的用例中，第 51 拍预测数据尚未就绪，两边都保持等待。第 54 拍数据就绪，两边都进入预测状态，并将样本索引清零。对熵编码等运算模块，则逐组比较[模型函数](../examples/dsc_chronon_frame/models/entropy/module.c#L59-L111)与[对应 RTL](../rtl/dsce_entropy.sv#L54-L62)在缓冲占用低于、等于或高于门限时的编码选择。这样可以单独测试整帧运行中很少出现的边界条件。[控制器实例](../examples/dsc_chronon_frame/cases/group-init/README.md) · [并行调度与实测](#并行快在哪里)

### RTL 与周期精确 C++ 模型源码对照

阅读周期精确 C++ 模型的源码可从 [`FrameModel::encode()`](../examples/dsc_chronon_frame/framework/frame_model.hpp#L24-L40) 开始。它推进整帧仿真，帧顶层和切片核通过 [`tick()`](../examples/dsc_chronon_frame/framework/chronon_units.hpp) 调用各模块的 C 和 C++ 函数。下表列出四处关键逻辑，其他模块见 [18 个模块的源码索引](../rtl/README.md#按模块查看源码)。

| 要核对的行为 | 受测 RTL | 周期精确 C++ 模型 |
| --- | --- | --- |
| 整帧输入、双核调度与输出 | [`dsce_frame_top.sv`](../rtl/dsce_frame_top.sv) | [`FrameUnit`](../examples/dsc_chronon_frame/framework/chronon_units.hpp#L226-L265) · [帧级控制与连接](../examples/dsc_chronon_frame/models/frame_wiring/module.cpp#L16) |
| 每个切片核如何推进编码 | [`dsce_top.sv`](../rtl/dsce_top.sv) | [`SliceUnit`](../examples/dsc_chronon_frame/framework/chronon_units.hpp#L181-L224) · [`Slice::tick()`](../examples/dsc_chronon_frame/models/slice_wiring/module.cpp#L85) |
| 控制器何时结束预测等待 | [`GROUP_INIT` 转移条件](../rtl/dsce_slice_ctrl.sv#L38-L42) | [控制器的 C++ 调度](../examples/dsc_chronon_frame/framework/chronon_units.hpp#L123-L158) · [`dsce_ctrl_next()` 的对应分支](../examples/dsc_chronon_frame/models/controller/module.c#L27-L32) |
| 缓冲区释放当拍能否写入 | [`in_ready` 和 `push`](../rtl/dsce_band_input.sv#L29-L30) · [缓冲状态更新](../rtl/dsce_band_input.sv#L46-L65) | [输入缓冲的 C++ 接口](../examples/dsc_chronon_frame/models/band/c_abi_adapter.cpp) · [握手判断与缓冲更新](../examples/dsc_chronon_frame/models/band/module.c#L56-L70) |

第一层校准用的[项目软件 C 模型](PROJECT_C_zh.md)通过 `DSC_Encode()` 计算切片编码结果。用本地源码重新编译后，6 组共 12 帧的压缩文件及配置记录均与[测试包](../README.md#准备整帧复现输入)逐字节一致。复跑已有测试可直接使用这些参考值。

### 系统工具链与分工

| 环节 | 工具与模型 | 在 DSC 验证中的作用 |
| --- | --- | --- |
| 流程调度 | [DeepSeek Harness（DSH）](https://github.com/deepseek-ai/deepseek-harness) | 通过 MCP 调用本地程序，依次执行存储预检、模型校准、测试生成与复核、正式验证和实现评估。 |
| RTL 分析 | [Slang](https://github.com/MikePopoloski/slang) | 解析 SystemVerilog，提取语义 AST，供后续查询模块、端口、连线和内部逻辑。 |
| 规约与检查点生成 | [FM-Agent](https://github.com/fmagent-project/FM-Agent) | 查询模块 AST，生成模块规约，按功能组、功能点和检查点组织验证要求。 |
| 模块函数生成 | [FM-Agent 与 DeepSeek V4.1 Flash](../examples/dsc_chronon_frame/README.md#deepseek-实际开销) | 结合项目软件 C 模型的编码算法和模块 AST，生成周期精确 C++ 模型调用的模块 C 函数。 |
| 周期精确 C++ 模型仿真 | [Chronon](https://github.com/chronon-sim/chronon) | 读取 YAML 配置，连接各模块，逐拍调度计算和状态更新。 |
| 测试生成与复核 | [Kimi、MiniMax M4、DeepSeek V4.1 Flash](#4-检查点质量与模型开销) | Kimi 与 M4 各自生成检查点，再据此编写和修订测试计划、激励和判定条件。常规复核由 Flash 完成，另用 M4 做复核对照。 |
| 整帧功能校准 | [项目软件 C 模型](#三批整帧实验各测了什么) | 为同一组配置和图像生成参考结果，用于核对周期精确 C++ 模型输出的图像参数集、压缩码流和分块长度。 |
| RTL 逐拍仿真 | [Verilator](https://github.com/verilator/verilator) | 运行原始 RTL，记录接口握手、有效数据和两个切片核的选定状态，供脚本与周期精确 C++ 模型的对应信号逐拍比对。 |
| 模块单测 | [C++ 直接驱动](#两种模块驱动的实测对照)、[UVM](https://github.com/accellera-official/uvm-core) | 对切片控制器和像素前端，两种驱动施加相同输入，用同一组 C 参考函数核对输出。 |
| 逻辑综合与面积统计 | [Yosys](https://github.com/YosysHQ/yosys)、[ABC](https://github.com/berkeley-abc/abc) | 使用 ASAP7 标准单元库将 RTL 映射为门级网表，统计单元面积，另列存储阵列容量。 |
| 时序与功耗评估 | [OpenSTA](https://github.com/The-OpenROAD-Project/OpenSTA) | 读取网表、单元库和时钟约束，找出最慢路径，检查是否满足 250 MHz，并估算功耗。 |

### 各步骤产生什么文件

复核一条检查点时，可以从三类文件入手。**模块规约**（`*_spec.md`）说明要验证什么，**测试计划**（`module-tests.json` 或 `plan.json`）规定怎样触发和判断，**仿真记录**（`*.tsv` 和 `summary.json`）给出每拍的实际值和判定结果。测试计划与汇总结果使用 JSON（JavaScript Object Notation）格式，逐拍记录使用制表符分隔的文本格式（Tab-Separated Values，TSV）。

<details>
<summary>查看模型、测试计划和仿真记录的文件清单</summary>

以 `work/` 开头的路径是本地复跑目录。仓库提供源码清单、测试向量、模型源码及实测记录。

#### 从 RTL 和项目软件 C 模型到两个仿真程序

| 产物 | 内容 | 谁使用 |
| --- | --- | --- |
| [版本清单](../examples/dsc_chronon_frame/results/source_manifest.json)、[RTL 编译列表](../rtl/files.f) | 前者记录版本和校验值，后者列出编译顺序 | 构建脚本核对源码，Slang 和 Verilator 读取同一份 RTL |
| `work/ast/dsce_frame_top.json`、`dsce_slice_ctrl.json` | Slang 展开的整帧及控制器 AST，含实例、端口、参数、条件和赋值 | 脚本用它生成 C++ 框架和模块连接配置 |
| `module-ast/<模块名>.json`、`cache/ast.json`、`module-index.json` | 按模块提取的 AST，以及供查询的 AST 缓存与模块索引 | FM-Agent 用来生成模块 C 函数或撰写规约与检查点 |
| `work/ast/generated/frame.chronon.yaml` | 实例、参数、端口连线和调度设置 | 指定周期精确 C++ 模型中各模块的连接方式 |
| `bindings.hpp`、`dsce_ctrl_abi.h`、`ast-bindings.json` | C++ 模块绑定、控制器的 C 函数接口，以及对应的实例、时钟和 RTL 源位置 | 编译器用绑定和接口链接模型，调试时按 JSON 查 RTL |
| `models/<组件>/module.c` 等 | 模块算法与状态更新函数。例如 `dsce_ctrl_next()` 计算下一状态 | C++ 模块在指定的调度阶段调用 |
| `dsc_frame_chronon`、`Vdsce_frame_top` | 前者运行周期精确 C++ 模型，后者运行由 Verilator 编译的原 RTL 和测试驱动 | 第一层用项目软件 C 模型的参考输出校准前者，第二层给两个程序施加相同激励 |

周期精确 C++ 模型将每个硬件周期分为两个调度阶段，先读取当前状态，再计算并提交新状态。这里的 `delay: 1` 表示跨一个调度阶段。 [AST 提取及构建命令](../examples/dsc_chronon_frame/README.md#复现步骤) · [模块 C 源码](../examples/dsc_chronon_frame/models/) · [模块 AST 提取代码](../examples/dsc_chronon_frame/tools/input_ast.py)

#### 从规约和检查点到可执行测试

| 产物 | 内容 | 谁使用 |
| --- | --- | --- |
| `*_spec.md`、`*_info.md` | FM-Agent 输出的模块规约及对直接子模块的要求。规约按功能组、功能点列出自然语言检查点 | 后续模块分析和测试规划 |
| `audit/checkpoint-catalog.json`、`frame-control-catalog.json` | 前者记录检查点原文、规约位置和 AST 引用。后者列出帧控制测试要采样的实例和端口 | 测试作者按编号查找检查点，执行器按实例定位信号 |
| `campaign/source/source-ck.json`、`campaign/task.json` | 逐条保存检查点原文、`FG/FC/CK` 编号及证据位置，并按模块列出可观测端口 | 测试作者和审计模型依据同一份原要求工作 |
| `campaign/draft-*/`、`campaign/freeze.json` | 各版计划、开发试跑、独立审计与退回意见，以及获准版本 | 执行器核对审计决定、模型、用例和计划后再运行正式验证 |
| `campaign/ck-results.json` | 原始编号、检查类型、选择理由、审计意见、正式触发和匹配次数 | 分别统计用软件 C 模型判定、通过端口观测和暂缓执行的检查点 |
| `planner-input.json`、`decision.json` | 校准规划使用的检查点、候选帧，以及模型选定的用例和暂停时序 | 第一层按计划运行，通过后写 `freeze.json`，保存模型、计划和结果的校验值 |
| `module-tests.json`、`draft-*/plan.json` | 整帧或模块测试计划，规定用例、激励、`when`（何时检查）和 `expect`（预期行为） | Python 核对字段并准备仿真输入。整帧执行会保存实际使用的计划 |
| `cases.json`、`cfg_*.hex`、`pixels_*.hex`、`frame_*.dsc`、`frame_*.dsc.cfgwords` | 用例索引、配置、像素、软件 C 模型的参考编码结果及其配置字 | 两个仿真程序共用配置和像素。第一层从 `.dsc` 读取参考输出并核对配置 |
| `ready.txt`、`probe-ports.txt`、`requests.tsv` | 执行器从计划生成的接收时间表、采样端口清单和模块单测的逐拍输入 | 仿真驱动按这些文件施加激励、记录信号 |
| `feedback.json`、`development-measurements.json`、`opinions.json` | 计划错误或反馈、开发试跑的观测结果、独立复核意见 | 作者据此修订测试 |
| `frozen-plan.json`、`frozen-candidates.json` | 固定专项计划或批量候选及其复核状态 | 执行器核对获准的版本，再用新用例验收 |

[切片控制器规约](../examples/fmagent_tri_module/cases/specs/dsce_slice_ctrl_spec.md) · [整帧计划示例](../examples/dsc_chronon_frame/evidence/dsh-multi/module-tests.json) · [采样端口目录](../examples/dsc_chronon_frame/evidence/dsh-multi/catalog.json) · [检查点执行器](../examples/dsc_chronon_frame/tools/replay_module_checks.py)

#### 仿真与时序评估的结果文件

| 产物 | 内容 | 谁使用 |
| --- | --- | --- |
| `work/qualification.json` | 模型、输入、测试计划、输出目录、校准帧、验证帧和并发数 | DSH 调用的 Python 执行器读取它，也可直接运行 Python |
| `pps.bin`、`payload.bin`、`chunks.txt` | 周期精确 C++ 模型实际输出的 PPS、码流和分块字节数 | 第一层与软件 C 模型的参考输出比较 |
| [`resources.json`](../examples/dsc_chronon_frame/evidence/resources/resources.json) | 每个大数组的位置、位宽及深度，容量合计、预算依据和告警 | 执行器在校准前运行，综合后与 Yosys 存储清单逐项核对 |
| `calibration/calibration.json` | 每帧校准结果及用过的输入、模型程序和 YAML 的校验值 | 第二层开跑前检查校准是否通过，模型是否仍是同一版本 |
| `ports.tsv`、`slice-registers.tsv`、`top-ports-0.tsv`、`slice-registers-0.tsv`、`module-probes-0.tsv` | 前两份记录周期精确 C++ 模型的信号，其余记录 Verilator 仿真的 RTL 信号。内容包括顶层端口、切片核状态，以及启用采样时指定实例的信号 | 第二层按拍号比较轨迹，判断检查点是否触发，记录首次差异 |
| `verification/simulation/summary.json`、`verification/verification.json` | 前者记录每帧和每条检查点的比较结果，后者记录整批验收及校准核对 | DSH 汇报结果，读者据此查对应的用例和轨迹 |
| `rtl-build.json` | Verilator 的顶层、构建参数、源码版本与可执行文件校验值 | `ppa` 检查综合输入和逐拍仿真版本是否一致 |
| `ppa/run/fixed/baseline.json`、`timing.rpt`、`paths_max.rpt` | 四个分析对象的面积、功耗、违例端点和最慢路径的逐级延迟 | 读者核对关键路径和判定依据 |
| `ppa/progress.json`、`ppa/summary.json` | 各步骤耗时、评估结果和双核整帧是否达到目标频率 | `report` 显示进度和结论 |
| `checkpoint-measurements.json`、`coverage-0.dat`、`combined-summary.json`，以及模型调用记录 | 模块单测触发数与违例、Verilator 覆盖计数和汇总，另存模型、Token 与耗时 | 测试统计和总报告引用 |

[验证配置示例](../examples/dsc_chronon_frame/config/pi.example.json) · [校准和逐拍执行](../examples/dsc_chronon_frame/tools/dsc_qualification.py) · [逐帧仿真和计分](../examples/dsc_chronon_frame/tools/replay_module_checks.py) · [证据索引](../examples/dsc_chronon_frame/evidence/README.md)

</details>

#### 如何追溯一条检查点的实测结果

`RELEASE-WRITABLE` 检查输入缓冲释放某个 bank 后，满标志能否清除，重新选中时能否接收数据。最终计划用两种宽度和三种停顿间隔，共生成 **6 个用例**。每个用例的输入、预期和观测都保存在同一目录。

1. `requests.tsv` 保存每拍输入。其中一类场景会在释放一个 bank 的同时向另一个 bank 写入。
2. `oracle.json` 保存独立软件队列根据这些输入算出的预期值。
3. `candidate-chronon.tsv` 和 `rtl.tsv` 分别记录周期精确 C++ 模型和原 RTL 的实际输出。复算时按计划检查结果，两个 bank 方向在每套仿真中各触发 **12 次**并发检查，均无违例。

[最终计划与实际计数](../examples/dsc_chronon_frame/evidence/m4-audit-width-followup.json) · [输入、预期和轨迹](../examples/dsc_chronon_frame/evidence/bank-release/) · [离线复算](../examples/dsc_chronon_frame/tools/verify_bank_release.py)

### 如何为检查点选择验证层级

FM-Agent 为每条检查点建议验证层级。测试计划根据可用的参考结果和可观测信号，确定触发条件、采样位置和判定方法。 [已验收的计划](../examples/dsc_chronon_frame/evidence/dsh-multi/module-tests.json) · [检查条件的执行与判定](../examples/dsc_chronon_frame/tools/dsc_obligations.py)

| 要检查的要求 | 怎样判断 | 实测例子 |
| --- | --- | --- |
| PPS 字节要正确 | **第一层。** 软件 C 模型提供预期字节 | 接收端每 17 拍暂停 4 拍。仿真中 PPS 累计等待 40 拍，发出的 **128 字节**全部正确 |
| 控制器要在满足条件时进入预测 | **第二层模块检查。** 按接口约定检查时钟沿后的状态 | 在一个 **109 拍**的 4:2:0 定向用例中，`PREDICT-GATE` 共触发 **18 次**，全部通过。第 3 节另用 2,290 拍的 UVM 序列验证同一要求 |
| PPS 要正确，还要在首个像素之前传完 | **两层各提供一项证据。** 用软件 C 模型的参考值核对内容，用逐拍记录核对先后顺序 | 该检查分别保存数据比较和时序观察 |

[第一层 PPS 实测](../examples/dsc_chronon_frame/evidence/summary.json) · [控制器的 RTL、模型函数及逐拍记录](../examples/dsc_chronon_frame/cases/group-init/README.md) · [PPS 次序检查](../examples/dsc_chronon_frame/evidence/rewrite-observations.json)

**校准后固定周期精确 C++ 模型，复核后固定测试计划。** 正式验证时只更换输入图像，沿用通过校准的模型和获准的检查条件。 [整帧校准与验证](../examples/dsc_chronon_frame/tools/dsc_qualification.py) · [检查点执行](../examples/dsc_chronon_frame/tools/replay_module_checks.py)

## 2. DeepSeek Harness 如何运行验证

本节介绍原实验使用的在线流程。DeepSeek Harness 调用 `campaign` 后，本地程序完成校准、生成测试、反馈修订和独立审计。批准的计划进入正式验证。复现实验时可用本版本的 `pipeline` 执行已保存的计划，或直接[复核原始记录](../README.md#离线核对实测结果)。

| 环节 | 默认分工 | 如何判断是否继续 |
| --- | --- | --- |
| 生成原始检查点 | FM-Agent 调用 Kimi K3.1 Pro（Low）查询 Slang AST | 逐模块核对三级标签、规约位置与 AST 引用。引用可以追溯，仍需检查测试是否完整 |
| 制订计划和修订 | Kimi K3.1 Pro（High）选择检查条件、观测信号及接收端暂停时序 | 程序检查格式、可见端口和判据，在开发帧试跑。默认首版加最多两次修订，原始检查点始终保留 |
| 独立审计 | [DeepSeek V4.1 Flash（High）](../MODEL_POLICY_zh.md)在独立上下文中读取原要求、候选计划和试跑结果 | 逐条批准、退回或要求排查。若周期精确 C++ 模型与软件 C 模型或原 RTL 的对照出现分歧，或审计要求排查，停止自动修订 |
| 正式验证 | 本地程序固定获准计划，换用开发时未提供的图像 | 先核对周期精确 C++ 模型与软件 C 模型的编码结果，再与原 RTL 逐拍对照。正式结果不回传给作者，只有功能验收通过才进入 PPA |

### DSH 执行结果

**在线验证。** DSH 通过一次 `campaign` 调用完成校准、生成测试、修订、独立复核和正式仿真。此次为帧顶层和帧输出两个模块生成检查点，仿真运行完整编码器。Kimi 生成 21 条新检查点，另加入一条已有的 `PAYLOAD-TAIL`，共送审 22 条。Kimi 对测试计划修订一次，DeepSeek V4.1 Flash 分五批复核，批准执行其中 2 条。其余 20 条暂缓。例如，仅靠整帧输入难以单独控制帧输出模块内部两个写入通道的握手信号。

测试程序先用 3 帧校准周期精确 C++ 模型，再用 4 帧试跑计划。复核通过后，换用另外 4 帧，累计对照 **162,495 拍，2 条检查点的 8 项检查全部通过**。

| 获准执行的检查点 | 验证内容 | 正式验证结果 |
| --- | --- | --- |
| 新生成的 `BACKPRESSURE` | 在接收端暂停的条件下，比较整帧码流和分块长度 | 2 项通过 |
| 修订的 `PAYLOAD-TAIL` | 核对整帧码流、最后一个输出字的 4 种有效字节位置，以及等待分块长度握手时的输出 | 6 项通过 |

`PAYLOAD-TAIL` 的原文把有效字节方向写反了。例如，最后只余 1 字节时，接口规约要求它位于最高字节，标志为 `1000`，原检查却要求 `0001`。这次修正了测试判据，RTL 和周期精确 C++ 模型保持不变。[测试计划和实测记录](../examples/dsc_chronon_frame/evidence/dsh-multi/results.json)

本次在线验证用时 **10 分 55 秒**。生成规约与检查点、编写与修订测试、独立复核分别使用 208,991、20,173 和 30,533 Token，DSH 调度另用 5,975 Token。仿真后，DSH 复算同一份 RTL 的时序和面积报告，结果为功能通过、250 MHz 时序未达标。[在线调用记录](../examples/dsc_chronon_frame/evidence/dsh-multi/results.json) · [时序与面积实测](#7-时序与-ppa-基线)

**复跑已有计划。** 以下实验复用已生成的测试，单独检查 DSH 的执行结果。

| 复跑任务 | 实测结果 |
| --- | --- |
| 整帧验证 | 3 帧校准通过，另用 2 帧与 RTL 对照，84,649 拍一致，12 条检查点全部通过 |
| 复验 25 条已修订的检查点 | 25 条全部触发并通过，DSH 调度使用 3,530 Token，本地测试运行 35.75 秒 |

<details>
<summary>查看离线联调、调度开销和运行命令</summary>

**离线联调。** 使用保存的检查点和模拟的计划、复核回复，检验退回修订、批准和达到修订上限后停止三种情况。该实验从历史规约中选出 22 条检查点，安排 3 条编码输出检查和 1 条端口检查，其余 18 条暂缓。仿真实际运行 84,649 拍，4 条检查全部触发并通过。[离线联调记录](../examples/dsc_chronon_frame/evidence/dsh-campaign-offline.json)

**调度开销。** 整帧复跑使用 DSH 0.2.2-rc.5，用两份周期精确 C++ 模型程序分别执行同一计划，各条检查结果均与此前 Pi 的执行结果一致。另一次覆盖 18 个模块的复核与补测中，DSH 的 177 个步骤合计使用 261,263 Token，生成和复核测试的模型另行计量。[复跑记录](../examples/dsc_chronon_frame/evidence/summary.json) · [专项的 DSH 用量](../examples/dsc_chronon_frame/evidence/supplementary-observations.json)

| 原实验中的操作 | 用途 |
| --- | --- |
| `fm-ck` | 单独生成检查点，或从历史运行重新核对规约与 AST 证据 |
| `campaign` | 从检查点启动计划编写、反馈修订和独立审计，再执行正式验证和 PPA。参见[实测记录](../examples/dsc_chronon_frame/evidence/dsh-multi/results.json)。 |
| [`pipeline`](../examples/dsc_chronon_frame/tools/dsc_pipeline.py) | 按已保存的整帧计划执行两层验证与时序、PPA 评估，生成中文报告和 JSON。已有结果先核对，再决定能否复用 |
| [`resources`](../examples/dsc_chronon_frame/PPA_zh.md#仿真前检查存储需求) | 从 RTL 估算静态随机存取存储器（Static Random-Access Memory，SRAM）的容量需求，列出主要开销和预算依据 |
| `calibrate`、`verify` | 配置 RTL 源码后，校准前自动检查存储需求。校准通过后才可运行第二层逐拍验证 |
| `ppa` | 逐拍验证通过后，对同一版 RTL 测量时序、标准单元面积及估计功耗。`completed` 表示测量完成，`timing_met` 表示整帧时序是否达标 |
| `online`、`hybrid`、`hybrid-compare` | 按配置调用模型生成测试或补测，保存计划、激励、反馈及用量 |
| `regress-ck-rewrites`、`report` | 复验已修订的检查点，或查询实测结果 |

本版本可用 Python 直接运行 `resources`、`calibrate`、`verify`、`pipeline`、`ppa` 和 `report`。[固定计划复跑](../examples/dsc_chronon_frame/WORKFLOW_zh.md) · [本地执行程序](../examples/dsc_chronon_frame/tools/dsc_qualification.py) · [时序与面积复核](../examples/dsc_chronon_frame/PPA_zh.md)

</details>

## 3. 整帧与模块结果

### 三批整帧实验各测了什么

| 批次 | 第一层 · 周期精确 C++ 模型与软件 C 模型逐帧对照 | 第二层 · 周期精确 C++ 模型与原 RTL 逐拍对照 |
| --- | --- | --- |
| **Kimi 与 M4 的共同基线** | **3/3 帧**通过校准 | 固定模型后另测 **12/12 帧**。首批 2 帧对照 84,649 拍，后续 10 帧对照 355,576 拍，合计 **440,225 拍** |
| **覆盖专项**，扩大图像、配置和接收时序的范围 | **237 次**整帧运行通过，其中 **105 次定向、132 次约束随机** | 同批 **237 次**逐拍对照通过，共 **13,757,706 拍** |
| **发布前从源码重建** | 仓库随附用例 **12/12 帧**通过 | 同批 **12/12 帧**逐拍对照通过，共 **594,097 拍** |

表中数据来自原实验。仓库提供的周期精确 C++ 模型将多处量化查表合并为[统一计算函数](../examples/dsc_chronon_frame/include/pqr_bindings.h#L20-L34)，并整理了配置检查和预测函数。受测 RTL 和测试参考值保持原样。

**两批 12 帧的用途和输入组合不同。** 440,225 拍来自 Kimi 和 M4 共用的验证基线。594,097 拍来自源码重建后的 12 帧测试向量，覆盖六组配置，包含 1,920 像素宽的图像。帧数相同，图像大小、编码配置和接收端的暂停安排都会影响总拍数。

覆盖专项按运行次数统计，同一张图可以在不同接收时序下运行多次。另有 12 个配置超出测试支持范围，在仿真前排除。 [共同基线](../examples/dsc_chronon_frame/evidence/m4_comparison/measured-cases.json) · [覆盖专项](../examples/dsc_chronon_frame/evidence/summary.json) · [独立重建](../examples/dsc_chronon_frame/evidence/standalone-rebuild.json)

### 两组模块检查修订了什么

**以下两组实验都修改了测试，原 RTL 保持不变。** 第一组从此前的 649 条检查点（DeepSeek 456 条、Kimi 193 条）中选取 25 条，澄清触发条件或预期行为，再用相同的 10 帧新输入比较两个版本。第二组针对一条输入缓冲检查点，追查复核模型指出的漏测场景。两组结果单独统计，不计入第 4 节 Kimi 与 M4 的生成对照。 [原始检查点逐模块统计](../examples/dsc_chronon_frame/evidence/ck-by-module.csv)

| 案例 | 改了什么 | 复验结果 |
| --- | --- | --- |
| **25 条修订后的检查点** | 第一版中，熵编码检查 `NUMBITS-ESCAPE` 遗漏了分块补位后的缓冲占用门限。第二版在判断应采用的编码方式时加入这一条件 | 同一批输入下，第一版 **24/25** 通过，修订版 **25/25** 通过。涉及 13 种模块，最终的 **63 个检查条件**都实际触发并满足要求 |
| **输入缓冲 `RELEASE-WRITABLE`** | M4 先后发现三处问题。测试漏掉同拍释放与写入，错过释放后首次重新选中的一拍，还用 RTL 自己的接收结果决定是否检查。Kimi 补齐场景，并改用独立软件队列计算预期接收 | **6/6 个新用例通过**。周期精确 C++ 模型和原 RTL 各核对 **3,148 拍**。释放 bank 0 和释放 bank 1 的并发场景各触发 **12 次**，两套仿真均符合预期 |

[25 条检查点的两版结果](../examples/dsc_chronon_frame/evidence/rewrite-observations.json) · [M4 退回原因及最终判据](../examples/dsc_chronon_frame/evidence/m4-audit-width-followup.json) · [输入缓冲逐拍记录](../examples/dsc_chronon_frame/evidence/bank-release/)

### 两种模块驱动的实测对照

整帧验证从图像输入一直检查到压缩码流输出。要单独控制某一拍的数据是否就绪，可以直接测试对应模块。已有 UVM 环境的团队可以用 [HAVEN](https://github.com/mcc311/haven)（Hybrid Automated Verification ENgine）生成测试序列，复用现有的驱动器和监视器。另一种方式是用 C++ 直接驱动同一个 RTL 模块，按相同的输入顺序复查结果。

```mermaid
flowchart TB
  F["FM-Agent 模块规约与 FG → FC → CK"] --> S["确定触发条件、预期输出和测试场景"]
  S --> V["相同的模块输入序列"]
  V --> U["HAVEN 生成 UVM sequence → driver"]
  V --> D["C++ 直接驱动"]
  U --> R1["Verilator 运行模块 RTL"]
  D --> R2["Verilator 运行同版模块 RTL"]
  V --> C["调用周期精确 C++ 模型的模块 C 函数<br/>计算预期输出"]
  R1 --> M["UVM monitor 采样和比较"]
  C --> M
  M --> X["逐拍或逐组核对输出并复算行为目标"]
  R2 --> X
  C --> X
```

| 模块 | 对照内容 | 两种驱动与 C 参考函数的对照 | UVM 常规检查点通过 / 规约列出 |
| --- | --- | --- | --- |
| 切片控制器 | 每拍的阶段、组位置、行号和样本序号 | 2,290 拍全部一致 | 45 / 47 |
| 像素前端 | 每组的四路 32 位输出 | 687 组全部一致 | 45 / 45 |

两种驱动使用相同的 RTL、输入和 C 参考函数，均由 Verilator 执行模块仿真。输出一致说明两种方式可以复用相同的测试场景和判据。**UVM 目前验证了这两个模块**。整帧验证仍用项目软件 C 模型校准周期精确 C++ 模型。模块单测直接调用对应的参考函数。

UVM 规约共列出 **92 条检查点**，其中 **90 条常规检查点全部执行并通过**。其余 2 条分别涉及强制进入未用状态、修改 RTL 以验证监视器能否检出错误，常规测试跳过这两项。

<details>
<summary>90 条检查点如何对应 102 个覆盖目标</summary>

73 条行为检查点拆成 85 个行为目标，另有 5 个事件目标、12 个接口与采样目标，合计 102 个常规目标，全部命中。两种驱动直接对照了 85 个行为目标涉及的输出。其余目标通过 UVM 运行记录、事件仿真和波形核对。

这批 UVM 规约和第 4 节的模型对照分别生成。两个模块的 92 条 UVM 检查与 Kimi、M4 的 54 条记录中，仅 `PREDICT-GATE` 的完整编号相同。同一功能可能使用不同名称，两批结果分别统计。

[模块测试与对照报告](../examples/fmagent_tri_module/REPORT_zh.md) · [各检查点对应的覆盖目标与命中次数](../examples/fmagent_tri_module/evidence/ports/ck-map.csv)

</details>

### UVM 测试例子：控制器等待两拍

**检查要求。** 切片控制器 `dsce_slice_ctrl` 准备处理一组像素时进入 [`GROUP_INIT` 状态](../rtl/dsce_slice_ctrl.sv#L38-L42)。首行可以直接开始预测。后续行需要等预测数据就绪，等待期间应保持当前行、组位置和样本序号。对应的 FM-Agent 检查点是 [`FG-GROUP-ROW → FC-PREDICT-SAMPLES → CK-PREDICT-GATE`](../examples/fmagent_tri_module/cases/specs/dsce_slice_ctrl_spec.md#predict-gate-at-group-init)。

**激励与判定。** 下表选取第二行（`row=1`）、组起点 `group_base=6` 的连续三拍。UVM 序列让 `prediction_valid` 连续两拍为 0，第三拍置 1。driver 在时钟下降沿施加输入，monitor 在下一个上升沿过后 1 ns 采样。测试程序依据检查点判定控制器的行为，并通过 SystemVerilog 的 C 语言直接编程接口（Direct Programming Interface for C，DPI-C）调用周期精确 C++ 模型中的 [`dsce_ctrl_next()`](../examples/dsc_chronon_frame/models/controller/module.c#L27-L32) 核对下一状态。C++ 直接驱动另跑一次相同输入。

| 轨迹拍号 | `prediction_valid` | 预期状态和样本序号 | UVM 观测 RTL | C++ 直接驱动 RTL |
| ---: | ---: | --- | --- | --- |
| 730 | 0 | 等待，序号保持 2 | `GROUP_INIT`，2 | `GROUP_INIT`，2 |
| 731 | 0 | 继续等待，序号保持 2 | `GROUP_INIT`，2 | `GROUP_INIT`，2 |
| 732 | 1 | 进入预测，序号清零 | `PREDICT`，0 | `PREDICT`，0 |

**结果。** 三拍的行号和组起点均保持不变，控制器在第 732 拍进入预测。如果控制器第 731 拍就开始预测，或第 732 拍仍在等待，即使最终算出的像素值正确，这条检查也会报错。

整段 2,290 拍序列中，这条检查点在四种条件下合计触发 **288 次**，两种驱动的结果均符合预期。第 1 节的 **18 次**来自另一个 109 拍的定向用例。触发次数随输入序列变化，两次实验检查的是同一项行为要求。

[激励与时钟](../examples/fmagent_tri_module/templates/controller/tb/tb_api/tb_api_primitives.svh#L4-L19) · [监视器采样模板](../examples/fmagent_tri_module/templates/controller/tb/ctrl_agt_top/ctrl_monitor.sv#L25-L43) · [四种条件的判定代码](../examples/fmagent_tri_module/src/fmagent_verif/controller_checks.py#L37-L41) · [逐拍记录](../examples/fmagent_tri_module/evidence/ports/dsce_slice_ctrl.json.gz) · [UVM 记录复核命令](../examples/fmagent_tri_module/README_zh.md#运行模块测试)

### 输入缓冲的读写时序

整帧顶层只把握手成功的数据送给输入缓冲。模块单测可以直接控制输入端口，让两个缓冲区都满时上游仍然提供数据，同时安排下游释放空间。测试用独立软件队列记录每拍实际接收的数据，并核对读出顺序。

本次验收使用的周期精确 C++ 模型和原 RTL 均通过 **48/48 组**输入缓冲单测。[输入缓冲函数](../examples/dsc_chronon_frame/models/band/module.c) · [单测与整帧复验记录](../examples/dsc_chronon_frame/evidence/supplementary-observations.json)

### 出现不一致时，怎样定位修改对象

**测试预期的差异。** M4 曾把恒定与可变码率的分块长度来源写反。对一个恒定码率用例，软件 C 模型与原 RTL 都得到 **96 字节**，检查却要求 **94 字节**。这时应修正检查。遇到逐拍差异，先找最早不同的信号，再检查采样时钟沿、实际握手和有效数据，判断差异来自模型、RTL 还是测试。 [码率控制实测](../examples/dsc_chronon_frame/evidence/m4_comparison/measured-cases.json)

## 4. 检查点质量与模型开销

周期精确 C++ 模型调用的模块 C 函数由 DeepSeek V4.1 Flash 生成。生成与适配共 **81 次请求、3,561,066 Token**，各次请求的耗时相加为 **794 秒**。其中 80 次与整帧有关，部分请求并行，从首个请求开始到最后完成实际经过 **430 秒**。 [模块 C 生成记录](../examples/dsc_chronon_frame/README.md#deepseek-实际开销)

### Kimi 与 M4 编写检查和测试

两组使用同一版 RTL、Slang AST 和相同的 AST 查询预算，各自生成 18 个模块的规约与检查点，分别编写和修订测试，均由 DeepSeek V4.1 Flash（High）独立复核。**以下比例衡量模型生成的检查点有多少完成了实测验收。** 整帧编码是否正确由第 3 节的功能和逐拍对照判定。

Kimi 组用 K3.1 Pro（Low）生成规约和检查点，再通过 Kimi Code 调用 K3.1 Pro（High）编写与修订测试。MiniMax 组全程使用 M4（Max）生成规约、检查点和测试。通用测试每份计划在初稿后最多修订两轮。 [生成输入对照](../examples/dsc_chronon_frame/evidence/m4_comparison/generation-inputs.json)

| 从生成到验收 | Kimi | MiniMax M4 |
| --- | ---: | ---: |
| 为相同的 18 种模块生成检查点 | 193 | 328 |
| 形成可执行方案 | 115 | 164 |
| 在未用于修订的用例中实际触发 | 98 | 128 |
| 按原要求通过 | 62 | 53 |
| 仅按修订后的要求通过 | 35 | 75 |
| **通过／全部生成** | **97/193（50.3%）** | **128/328（39.0%）** |
| **通过／实际触发** | **97/98** | **128/128** |
| 规约与检查点生成、测试编写和修订的 Token | **2,601,105** | **6,289,956** |
| 测试编写、复核与仿真的整批用时 | **52.7 分钟** | **73.1 分钟** |

**Kimi 按原要求通过验收的比例更高。** Kimi 有 62/193 条（32.1%）按原要求通过，M4 有 53/328 条（16.2%）。同一条检查点最多计一次，原要求和修订版都通过时计入原要求。计入仅在修订后通过的检查，M4 共验收 128 条，比 Kimi 多 31 条，生成规约、检查点和测试的 Token 总量约为 Kimi 的 2.42 倍。

**主要缺口在测试能否实际执行并触发。** 一条检查点必须在新用例上触发、所需的观测齐全、行为符合要求且通过复核，才计入验收。下面将未验收的检查点按测试进展分开统计。

| 未验收的原因 | Kimi | M4 |
| --- | ---: | ---: |
| 尚未形成可执行方案 | 78 | 164 |
| 已有方案，但新用例中未触发 | 17 | 36 |
| 已触发，仍缺部分观测 | 1 | 0 |
| **合计** | **96** | **200** |

Kimi 唯一触发后未验收的是预测、量化与重建模块（Prediction, Quantization and Reconstruction，PQR）的 `MIDPOINT`。这条检查累计命中 1,368 次，已观测的结果全部符合预期，但仍缺一项必要观测，因此记为部分验证。两组的主要缺口都在激励、可观测信号和独立判据。M4 另有 24 条测试计划引用了允许范围以外的源码。 [逐条判定](../examples/dsc_chronon_frame/evidence/m4_comparison/checkpoint-results.csv) · [实际观测](../examples/dsc_chronon_frame/evidence/m4_comparison/observations.csv#L474) · [缺口明细](../examples/dsc_chronon_frame/M4_REPORT_zh.md#ck-质量及验收)

**同题对照。** 为了单独比较测试编写能力，再从每个模块选一条检查点，给两个模型相同的 18 条要求、首轮提示词和反馈预算。Kimi 用 153,733 Token 通过 6 条，M4 用 279,578 Token 通过 4 条。 [同题结果](../examples/dsc_chronon_frame/evidence/m4_comparison/fixed-checkpoint-results.csv)

表中 Token 包含规约和检查点的生成开销，按模型服务实际返回的用量累计，复核用量另计。52.7 和 73.1 分钟分别是测试编写、复核和仿真的整批用时，未计入生成规约的时间。两批任务数和并发度不同。 [模型配置与分项计时](../examples/dsc_chronon_frame/M4_REPORT_zh.md#token-和耗时-1)

### 按功能组和功能点看结果

| 模型 | 层级 | 组数 | 至少一条检查点通过 | 组内每条检查点都通过 |
| --- | --- | ---: | ---: | ---: |
| Kimi | 功能组（FG） | 65 | 46 | 20 |
| Kimi | 功能点（FC） | 109 | 68 | 40 |
| M4 | 功能组（FG） | 76 | 56 | 10 |
| M4 | 功能点（FC） | 155 | 83 | 37 |

每个模块单独计数，功能点再按所属功能组区分。M4 在更多功能点上至少通过一条检查点，Kimi 有更多功能点通过了组内所有检查点。这里的组来自两个模型各自写的规约。 [各检查点的验收结果与分组数据](../examples/dsc_chronon_frame/evidence/m4_comparison/checkpoint-results.csv)

### DeepSeek 与 M4 独立复核

**常规审计。** 默认由 Kimi K3.1 Pro（High）编写和修订测试，DeepSeek V4.1 Flash（High）独立复核。复核检查激励能否触发检查点、观测是否充分、预期值有没有独立依据。

**审计对照。** 这项实验单独替换复核模型。MiniMax M4（`xhigh`）重新审阅了此前送给 Flash 的 176 份材料，涉及 285 条原始检查点。同一条检查点可以有多版测试草稿。M4 对 387 份草稿给出意见，其中 376 份也有 Flash 的有效意见，作为下表的比较对象。

| 复核指标 | DeepSeek V4.1 Flash（High） | MiniMax M4（`xhigh`） |
| --- | ---: | ---: |
| 认可的测试草稿／双方都审过的草稿 | **272/376** | **155/376** |
| 单次请求中位耗时 | **25.6 秒** | **93.8 秒** |
| 模型服务接口（Application Programming Interface，API）返回的 Token 总数 | **2,201,116** | **2,480,444** |
| 有 Token 回报的请求数 | 173/176 | 179/205 |

双方都认可 140 份，都退回 89 份。另有 132 份仅 Flash 认可，15 份仅 M4 认可。 [逐次复核意见与用量](../examples/dsc_chronon_frame/evidence/m4_comparison/README.md)

**批量审阅已完成，后续修订按检查点逐条验收。** 在 M4 初次批量复核时，285 条检查点中有 250 条能查到曾通过仿真的测试版本。其余 35 条缺少这样的通过记录。

| 这 250 条检查点的历史测试版本 | 原始检查点数 |
| --- | ---: |
| 至少一版测试同时有仿真通过记录和 M4 认可 | 131 |
| 通过仿真的版本均未获 M4 认可，需复查测试能否覆盖原要求 | 119 |

**输入缓冲是其中已完成修订的一例。** `RELEASE-WRITABLE` 在上表的 119 条之中。M4 先后三次退回，Kimi 修订后获第四次复核认可，再用 6 个新用例完成仿真。补测解决了同拍释放与写入的漏测问题，原 RTL 保持不变。上表保留批量复核当时的结果。

[原始复核统计](../examples/dsc_chronon_frame/evidence/m4_comparison/review-summary.json) · [按测试版本核对](../examples/dsc_chronon_frame/evidence/m4_comparison/previous-simulation.csv) · [修订及补测结果](#两组模块检查修订了什么) · [逐轮记录](../examples/dsc_chronon_frame/evidence/m4-audit-width-followup.json)

## 5. 覆盖率、软件测试方法与并行

### 三种指标各回答什么

| 指标 | 分母和计数方法 | 结果 |
| --- | --- | --- |
| **检查点触发率与验收率** | 以本批全部原始检查点为分母。至少一次观察到前提成立，就计入触发。满足检查及复核要求，才计入验收 | Kimi 触发 **98/193（50.8%）**，验收 **97/193（50.3%）**。M4 触发和验收均为 **128/328（39.0%）** |
| **功能覆盖率** | 以事先列出的场景或取值组合为分母。同一场景出现多次只计一次 | 237 次整帧运行命中基础场景 **42/42**，图像格式 × 暂停通道 × 暂停时长 **45/45**，图像格式 × 尾字有效字节数 **20/20** |
| **RTL 代码覆盖率** | 以 Verilator 纳入统计的源码行、分支点或表达式点为分母。整帧和模块测试按源码位置合并 | 行 **219/231（94.8%）**、分支 **554/588（94.2%）**、表达式 **757/879（86.1%）** |

**一个场景可以同时服务多条检查，一条检查也可以要求多个场景。** 例如 PPS 接收端每 17 拍暂停 4 拍，仿真中累计等待 40 拍。出现暂停并恢复接收，计为命中该场景。收到的 128 字节全部与软件 C 模型的参考输出一致，才计为内容检查通过。第 3 节的 25 条修订后的检查点共有 63 个条件，全部命中且满足要求。

### 整帧测试与单元测试如何互补

- **整帧测试**使用定向输入和约束随机输入，在允许的范围内改变图像格式、位深、尺寸、像素和接收时序。差分测试把同一输入交给不同实现，比较输出。变形测试固定图像和配置，只改变接收端的暂停安排，检查最终码流是否保持一致。
- **模块单元测试**直接构造整帧运行中难以遇到的边界值，例如让熵编码缓冲占用分别低于、等于和高于门限。补充单测后，命中的分支点从 **551 增至 554**，表达式点从 **748 增至 757**，命中的源码行仍为 **219 行**。同一行内不同条件的执行差异，可以通过分支和表达式覆盖看出来。

[覆盖与 PPS 实测](../examples/dsc_chronon_frame/evidence/summary.json) · [Kimi 和 M4 各检查点的验收结果](../examples/dsc_chronon_frame/evidence/m4_comparison/checkpoint-results.csv) · [25 条专项检查记录](../examples/dsc_chronon_frame/evidence/rewrite-observations.json)

### FM-Agent 三级结构与 UVM 的概念对应

整帧验证用 Python 对照周期精确 C++ 模型与原 RTL 的逐拍输出。两个模块的 UVM 示例把检查点转成可执行的检查和覆盖目标。下表列出各层要求在 UVM 环境中的常见实现方式。

| FM-Agent 层级 | 如果用 UVM 来表达 |
| --- | --- |
| **FG · 功能组** | 用 SystemVerilog 的 `covergroup` 组织相关覆盖点，例如集中统计控制器怎样遍历各行和编码组 |
| **FC · 功能点** | 用 `coverpoint` 观察取值或状态，`bins` 定义要记录哪些取值，`cross` 记录多个覆盖点的组合。测试序列和 driver 提供激励，monitor 采集实际行为 |
| **CK · 检查点** | 用 SystemVerilog 断言（SystemVerilog Assertions，SVA）检查握手和跨拍状态，或用 `uvm_scoreboard` 比较实际输出和参考值，例如检查 PPS、码流、分块长度 |

以第 3 节的 [UVM 控制器测试](#uvm-测试例子控制器等待两拍)为例。`PREDICT-GATE` 对应四种情况，覆盖率记录这四种情况是否都出现过，检查器根据该检查点逐次判断控制器的响应是否正确。

| 进入 `GROUP_INIT` 后的行号 | `prediction_valid=0` | `prediction_valid=1` |
| --- | --- | --- |
| 首行 | 55 次，进入预测 | 22 次，进入预测 |
| 后续行 | 104 次，保持等待 | 107 次，进入预测 |

两种驱动各自观察到相同的 **288 次触发**。因此，按条件计为 **4/4 个覆盖目标命中**，按行为要求计为 **1 条检查点通过**。监视器用四个 `bins` 分别统计这四种情况，每次触发还会单独核对状态和样本序号。

[监视器检查与覆盖采样](../examples/fmagent_tri_module/src/fmagent_verif/controller_checks.py#L160-L191) · [实测次数](../examples/fmagent_tri_module/evidence/ports/ck-map.csv) · [Accellera UVM 用户指南 · 断言与功能覆盖](https://www.accellera.org/images/downloads/standards/uvm/uvm_users_guide_1.2.pdf#page=58) · [计分板与覆盖模型](https://www.accellera.org/images/downloads/standards/uvm/uvm_users_guide_1.2.pdf#page=79)

### 并行快在哪里

**校准一次，多个测试任务共用同一版模型。** 一帧内，下一拍依赖当前状态，验证程序按拍推进。不同帧各自从复位开始，互不依赖。测试一帧时，其他任务可以同时处理另一帧，也可以单独验证控制器或数据通路。[按用例调度](../examples/dsc_chronon_frame/tools/replay_module_checks.py#L351-L364)

**整帧并行。** 并行计时单独选取 12 帧（共 439,326 拍），在同一台有 8 个逻辑处理器的机器上运行。每个用例先运行周期精确 C++ 模型，再用 Verilator 仿真原 RTL，最后逐拍比较两边的记录。各并发设置重复三次，取整批耗时的中位数。计时从已编译的程序开始，复用已有校准结果。

| 最多同时运行的帧数 | 12 帧总耗时 | 相对串行加速 |
| ---: | ---: | ---: |
| 1 | 74.64 秒 | 1.00 倍 |
| 4 | 30.75 秒 | 2.43 倍 |
| 12 | 24.92 秒 | 约 3 倍 |

**测试按输入和判定方法分组。** 在 25 条修订后的检查点复验中，系统调度了 **13 个测试组**，最多同时运行 **4 组**。例如，熵编码的两组测试可以直接运行模块函数和对应 RTL，无需等待整帧编码完成。帧顶层和切片核顶层的检查则共用一组整帧仿真结果。整批耗时 **35.75 秒**，25 条检查点全部通过。[分组记录](../examples/dsc_chronon_frame/evidence/rewrite-observations.json#L305-L614) · [验收与耗时](../examples/dsc_chronon_frame/evidence/summary.json#L39-L65)

**约 3 倍的加速来自多帧并发。** 上表衡量整批用例完成的时间。另用 8 个用例复测 RTL 仿真，仅计 Verilator 运行和输出文件核对，串行耗时 23.28 秒，4 路并发耗时 7.54 秒，加速 3.09 倍。对单帧内部的调度也做过对照，两个样本中自动调度均略慢于顺序调度。模块专项测试只记录了并发耗时。[并行计时记录](../examples/dsc_chronon_frame/evidence/summary.json#L1466-L1596) · [单帧调度对照](../examples/dsc_chronon_frame/README.md#实测结果)

## 6. RTL 静态检查及风险

**超长位宽会使严格配置下的静态检查失败。** Verilator 在 6 处整体清零操作上报位宽告警。原配置允许继续仿真，位宽专项中的预测、量化和重建结果与软件 C 模型一致。[第 7 节](#7-时序与-ppa-基线)进一步分析这些状态位的硬件成本。 [逐条告警与检查参数](../examples/dsc_chronon_frame/evidence/rtl-lint.json) · [PQR 实测](../examples/dsc_chronon_frame/evidence/m4-audit-width-followup.json)

### 超长的是哪个量，为什么报错

预测、量化与重建模块（PQR）用 `work_t` 在模块之间传递本组工作的数据。这个类型把 **18,176 位**的编码状态 `state_t`、**13,344 位**的像素窗口 `window_t` 和 **11 个 32 位字段**打包在一起，总宽度为 **31,872 位**。

例如，在 `dsce_top.sv` 第 224 行复位时，`work_q <= '0` 要把这个工作状态的 31,872 位全部置零。SystemVerilog 会按目标的宽度展开 `'0`，因此触发 Verilator 默认 **8,192 位**的复制展开告警阈值（`--replication-limit`）。六处诊断均来自类似的整体清零，其中 **4 处是 31,872 位**（`dsce_top.sv` 第 150、201、224、236 行），**2 处是 18,176 位**（`dsce_math_pkg.sv` 第 7 行、`dsce_top.sv` 第 227 行）。最初的构建日志已记录这些告警。这些检查点关注编码结果和逐拍行为，工具告警另作静态风险记录。 [位宽与告警位置](../examples/dsc_chronon_frame/evidence/m4-audit-width-followup.json) · [Verilator 参数说明](https://verilator.org/guide/latest/exe_verilator.html#cmdoption-arg-replication-limit)

### 工具检查、仿真和综合各说明什么

Verilator 5.050 对提交 `ed696616` 的 RTL 执行 `--lint-only`。下表各行在第一行基础上调整检查参数，使用同一份 RTL。

| 参数 | 实测结果 |
| --- | --- |
| `-Wno-fatal` | **通过**。记录 116 条告警，其中 6 条是 `WIDTHCONCAT`，110 条是 `ASCRANGE` |
| 增加 `-Wall` | **通过**。记录 **146 条**告警，包含下节列出的五类 |
| 增加 `-Werror-WIDTHCONCAT` | **失败**。同一批 6 条 `WIDTHCONCAT` 升为错误，退出码为 1 |
| 保留 `-Werror-WIDTHCONCAT`，将 `--replication-limit` 设为 `32768` | **通过**。6 条位宽诊断消失，110 条 `ASCRANGE` 仍记录。这个对照确认了触发诊断的是复制展开的大小 |

- **仿真覆盖到了宽数据的高位。** 4 帧定向用例记录了 **5,832 组** PQR 请求和结果。每组请求和结果在第 8,191 位以上都出现过非零值，请求和结果中观察到的最高置 1 位均为第 **31,841 位**（从 0 开始编号）。用软件 C 模型核对 **17,496 个算术单元样本**，未发现差异。
- **综合后多个状态位可以共用一个触发器。** 单核 `work_q` 中有 19,586 位对应 17,172 个触发器。[综合后的触发器数量及面积](#面积和功耗主要花在哪里)见第 7 节。

[静态检查记录（含阈值对照）](../examples/dsc_chronon_frame/evidence/rtl-lint.json) · [4 帧的高位与算术对照](../examples/dsc_chronon_frame/evidence/m4-audit-width-followup.json)

### 五类告警及其影响

| 告警 | 次数（`-Wall`） | 具体位置及影响 |
| --- | ---: | --- |
| `WIDTHCONCAT` | 6 | 上述清零表达式超过复制展开阈值，采用严格配置时会阻断静态检查 |
| `ASCRANGE` | 110 | 例如共享类型中的 `rc_buf_thresh` 用 `[0:13]` 升序下标。这种写法合法，跨工具或 C/C++ 对接时需按实际下标顺序打包和拆包 |
| `PINCONNECTEMPTY` | 6 | 部分实例端口留空。切片核的 PPS 输出就是一例，实际对外的 PPS 由帧顶层配置模块提供。核对空接端口时需结合顶层连线 |
| `UNUSEDSIGNAL` | 22 | 部分信号或字段未被使用，例如帧顶层的 `output_band_done`、`output_band_bank`。需对照模块规约核实上层是否应读取这些输出 |
| `VARHIDDEN` | 2 | 历史颜色索引查找（Indexed Color History，ICH）和码率控制的函数参数 `cfg` 遮蔽了同名外层变量。复核时按作用域检查每处引用 |

[全部告警位置](../examples/dsc_chronon_frame/evidence/rtl-lint.json) · [Verilator 告警定义](https://verilator.org/guide/latest/warnings.html)

<a name="时序与-ppa-基线"></a>

## 7. 时序与 PPA 基线

**逐拍仿真检查信号值是否正确，静态时序分析检查电路能否按时算出这些值。** 在 250 MHz 的目标频率下，每拍只有 4 ns。块预测的最慢路径需要 22.444 ns，因此未通过时序检查。

我们用 Yosys 和 ABC 综合原 RTL 并映射到 ASAP7 标准单元库，再用 OpenSTA 分析时序、估算功耗。下表列出整帧编码器的 PPA 基线。

| 双核整帧 | 评估结果 | 工具与测量依据 |
| --- | --- | --- |
| 时序 | **250 MHz 未收敛** | [OpenSTA 时序报告](../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_frame_top/timing.rpt#L19-L26)显示，最差建立裕量为 −18.444 ns，61,859 个端点未满足建立时间要求。 |
| 标准单元面积 | **0.3081 mm²** | 按 [Yosys 单元统计](reports/dsce_frame_top/combined_cells.json#L1-L6)汇总两个切片核与外围逻辑，共 3,284,822 个标准单元。 |
| 存储需求 | **980.1 KiB** | Slang 在仿真前统计 84 个大数组，综合后与 [Yosys 存储清单](../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_frame_top/memories.json)逐项核对。 |
| 功耗估算 | **188.70 mW** | [OpenSTA 功耗报告](../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_frame_top/timing.rpt#L62-L74)以 250 MHz 和设定的信号翻转率估算功耗。 |

本次在布局布线前评估，面积和功耗统计覆盖标准单元逻辑，大容量存储单独按容量统计。[在线查看时序与面积报告](reports/README.md) · [下载 33 份工具原始报告](reports/DSC-PPA-20261214.zip)

### 目标从哪里来

DSC 的架构规约要求两个切片核各以 250 MHz 运行。[项目时钟约束](../constraints/fhd60.sdc#L2)将这个要求写成了 **每拍 4 ns**，即每秒 2.5 亿拍。

规约还要求每个切片核平均用不超过 3 拍处理一个物理像素。**每个像素用几拍**取决于编码过程，可以用总拍数除以像素数来核对。**一拍能否在 4 ns 内完成**取决于电路延迟，这是本节检查的时序要求。

### 评估方法与 RTLScout 的关系

[RTLScout 论文](https://arxiv.org/html/2606.06530v1)中的 Phase 3 比较不同的运算电路和目标延迟，Phase 4 对入选方案进一步做门级优化。本次参考论文第 3.1 节及其[评估脚本](https://github.com/huawei-csl/rtlscout/blob/5c356a83bef5de5e3af82851ca4578912e0d108f/rtlscout/tech_eval/ppa_extract/core/template.py#L219-L303)，**只评估原始 DSC 这一种设计**。保留现有流水级数和 4 ns 周期，未执行 Phase 3 和 Phase 4 的搜索与优化。

1. **确定评估对象。** 先用项目软件 C 模型校准周期精确 C++ 模型，再将后者与原 RTL 逐拍对照。两项通过后，Harness [核对 22 份 RTL 输入](../examples/dsc_chronon_frame/tools/ppa/check_inputs.py)，确保综合使用的就是仿真通过的源码。
2. **生成电路并统计面积。** Slang 展开模块，[Yosys 和 ABC](../examples/dsc_chronon_frame/tools/ppa/basic.sh) 将 RTL 转换为标准单元库中的逻辑门和寄存器。记录这些单元及其连线的文件称为网表。两个切片核配置相同，工具将一份单核电路实例化两次，接上外围电路，组成[整帧电路](../examples/dsc_chronon_frame/tools/ppa/assemble.py)，再汇总所有单元的面积。
3. **计算延迟和功耗。** RTLScout 通过芯片物理设计工具 OpenROAD 分析时序，DSC 流程直接调用 [OpenSTA](../examples/dsc_chronon_frame/tools/ppa/report.tcl)。它沿网表连线计算信号到达时间，根据各单元的功耗数据和信号翻转频率估算功耗。即便某条路径在仿真中从未被激活，只要它在时序约束范围内，工具也会检查它。

本次选用 ASAP7 常规阈值电压（Regular Threshold Voltage，RVT）标准单元库的典型工艺条件（0.7 V、25 °C），假定时钟同时到达各寄存器，外部输入、输出延迟均为零。

### 块预测为什么超过一拍

两个切片核的最差建立裕量相同。以第一个核为例，最慢路径从**像素横坐标寄存器**出发，到**保存预测选择的寄存器**结束。在更新预测选择的一拍内，电路要根据横坐标读取历史像素、比较各候选方式的预测误差，并在下一个时钟上升沿保存选择结果。

![块预测路径需要 22.444 ns，目标周期只有 4 ns](dsc-timing-budget.svg)

从本拍的上升沿开始计时，下一个上升沿在 **4.000 ns**。接收寄存器要求数据提前 **0.013 ns** 稳定，留给信号传播的时间就只有 **3.987 ns**。OpenSTA 算出的到达时间是 **22.431 ns**，再加上 0.013 ns 的建立时间，这条路径共需要 **22.444 ns**。

把允许的时间减去所需时间，得到**建立裕量**。这条路径的裕量为 **4.000 − 22.444 = −18.444 ns**。负值表示在规定的采样时刻前，信号没有足够的时间稳定下来。

| 检查项 | 检查的内容 | 整帧最差裕量 | 未达标的端点数 | 结果 |
| --- | --- | ---: | ---: | --- |
| 建立时间 | 采样前，新数据是否及时到达并稳定 | **−18.444 ns** | **61,859** | 未通过 |
| 保持时间 | 采样后，数据是否保持了足够长的时间 | 0.000 ns | 0 | 通过 |

[整帧时序收敛](../examples/dsc_chronon_frame/tools/dsc_ppa.py)要求所有受检位置同时满足建立和保持时间要求。表中的 61,859 统计的是电路中存在超时路径的接收位置，例如寄存器的数据输入端。一个位置即使有多条路径超时，也只计一次。

<details>
<summary>查看最慢路径对应的 RTL、低位复查和原始时序数据</summary>

最慢路径为 `core0/bp_x[10]` → `core0/u_bp.decisions[1][3]`。`dsce_top.sv` 第 203–204 行用横坐标构造请求。`dsce_bp_search.sv` 第 45–88 行计算和比较预测代价，第 103 行保存选择。

本配置的切片宽度上限为 512。为核查超时是否集中在横坐标高位，我们又在单核网表上追踪了最低位 `bp_x[0]` → `u_bp.decisions[3][3]`，建立裕量仍为 **−17.815 ns**。低位路径也超过了 4 ns 的时钟周期。

建立时间检查中，将每个违例端点的最差负裕量相加，得到总负裕量（Total Negative Slack，TNS）−614,730.50 ns。保持检查中，像素输入直连存储写端口，在当前理想时钟和零输入输出延迟下，最差裕量恰好为零。脚本对两项检查都要求最差裕量不小于零、总负裕量和违例端点数均为零。

[整帧时序和功耗](../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_frame_top/timing.rpt) · [最慢路径的逐级延迟](../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_frame_top/critical.rpt) · [两核违例路径](../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_frame_top/violations_max.rpt) · [单核路径及字段](../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_top/paths_by_signal.json) · [单核低位复查](../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_top/probes.rpt)

</details>

### 大容量存储需求与 SRAM 面积

**输入缓冲占 720 KiB，输出缓冲占 192 KiB。** 计入两个切片核后，84 个大数组共需 **1,003,620 字节（980.1 KiB）**，是后续设计为整个编码器设定的 64 KiB 存储参考目标的 **15.31 倍**。

**为什么功能测试通过后还要检查存储？** 即使缓冲容量远超设计需要，编码器仍可能输出正确的码流。早期流程中，Yosys 已统计到这些数组，但[面积分析脚本](../examples/dsc_chronon_frame/tools/ppa/split_ram.py)在标准单元映射前将每个超过 1,024 位的数组单独分出，只保留读写接口。早期流程只报告标准单元面积，漏掉了对这部分存储需求的预算检查。

**当前流程在仿真前统计容量，在综合后逐项复核。**

| 检查阶段 | 检查方法 | 受测设计的结果 |
| --- | --- | --- |
| 生成检查点或校准前 | [Slang 预检](../examples/dsc_chronon_frame/evidence/resources/resources.json)按实际实例统计由非阻塞赋值写入的静态非打包数组，以位宽乘深度，列出超过 1,024 位的数组 | 84 个大数组。输入和输出缓冲合计 **912 KiB**，占 **93.1%** |
| 综合后、解释面积时 | [Yosys 存储清单](../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_frame_top/memories.json)列出全部 103 个数组，按层级路径、位宽和深度核对大数组 | 84 个大数组逐项一致，共 **8,028,960 位**。其余 19 个小数组留在标准单元中 |

**容量风险与预算判定。** 对受测基线，系统用后续设计的 64 KiB 目标提示容量风险。另一次对照实验将 64 KiB 设为正式预算（`storage_budget_bytes=65536`），系统判定超标（`exceeded`）。

| 存储位置 | 逻辑容量 |
| --- | ---: |
| 输入像素缓冲 | 720 KiB |
| 压缩数据输出缓冲 | 192 KiB |
| 两个切片核内部的缓冲合计 | 68.1 KiB |
| **大数组合计** | **980.1 KiB** |

输入端交替使用两组缓冲，一组供编码器读取，另一组接收新像素。每组最多保存 1,920 列、24 行像素，每个像素按四个 16 位分量存放，共 8 字节。因此，输入缓冲需要 **2 × 1,920 × 24 × 8 字节 = 720 KiB**。加上输出缓冲，两者合计 912 KiB，占大数组总容量的 **93.1%**。

容量之外，Yosys 还列出了 **18 个各有 64 个逻辑读口的数组**。这表示 RTL 中有多处读取。选用实际 SRAM 时，需要核对同一拍有多少个不同地址必须同时读出，再确定端口数和存储分组。现有结果只统计逻辑读写需求。

相同容量的 SRAM，读写端口数量和位宽不同，面积也可能不同。确定宏的规格与数量后，才能将存储面积计入总面积。

[预检与预算设置](../examples/dsc_chronon_frame/PPA_zh.md#仿真前检查存储需求) · [检查程序](../examples/dsc_chronon_frame/tools/dsc_resources.py)

### 面积和功耗主要花在哪里

**两个切片核占标准单元面积的 97.1%。** [单核面积](reports/dsce_top/area.rpt#L112-L113)为 149,585.35 µm²，[顶层外围逻辑](reports/shell/area.rpt#L94-L97)为 8,974.41 µm²。计入两个切片核后，[整帧编码器的标准单元面积](reports/dsce_frame_top/combined_cells.json#L1-L6)为 308,145.11 µm²，约合 0.3081 mm²。

**31,872 位的工作状态占用了大量触发器。** 综合后，单核 `work_q` 可追溯到 17,172 个不同的触发器，占单核触发器数量的 **59.7%**。这些触发器本身占单核全部标准单元面积的 **4.18%**，其余面积还包括运算和选择等逻辑。位宽告警提示了存储状态的成本，最慢路径则指向块预测中的计算与选择。

**功耗主要来自单元内部和信号切换。** 按目标频率 250 MHz 估算，标准单元内部功耗约 106.46 mW，信号切换功耗约 81.92 mW，漏电约 0.32 mW。本次假定主输入和寄存器输出每拍平均翻转 0.5 次，高电平时间占 50%。188.70 mW 是这个假设下的估算值，实际图像和工作频率都会影响功耗。

<details>
<summary>查看控制器、预测量化与重建模块、单核和双核的测量对照</summary>

| 分析对象 | 最差建立裕量 | 建立违例端点 | 标准单元数 | 标准单元面积 | 功耗估算 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 切片控制器 `dsce_slice_ctrl` | +3.159 ns | 0 / 78 | 566 | 63.71 µm² | 0.049 mW |
| 预测、量化及重建 `dsce_pred_quant_recon` | −23.289 ns | 5,888 / 31,872 | 360,362 | 31,226.39 µm² | 17.561 mW |
| 单切片核 `dsce_top` | −18.444 ns | 30,929 / 40,276 | 1,604,801 | 149,585.35 µm² | 90.100 mW |
| **双核整帧 `dsce_frame_top`** | **−18.444 ns** | **61,859 / 89,580** | **3,284,822** | **308,145.11 µm²** | **188.701 mW** |

整帧结果以最后一行为准。控制器和预测、量化及重建模块（PQR）都在切片核内，两个切片核已计入整帧，表中各行不能相加。

单独测 PQR 时，工具为这个纯组合模块从输入到输出分配 4 ns。其 31,872 位输出中，25,984 位直接传递，5,888 位经逻辑计算。接入整帧后，部分输入固定，综合工具可以省去未使用的计算。两次测量的路径起点和终点也随之变化，因此整帧时序以整帧网表为准。

单核有 28,744 个触发器。`work_q` 中 19,586 位能追溯到 17,172 个触发器，部分位共用同一触发器，其中 64 个触发器还与块预测状态共享。这些触发器合计约 6,259 µm²。其余状态位中 2,576 位固定为零，7,584 位在综合时标为无关值，2,126 位未追溯到触发器。整帧存储统计以 1,024 位为界，超过该容量的数组合计 8,028,960 位。

[四组原始指标](../examples/dsc_chronon_frame/evidence/ppa/fixed/baseline.json) · [工作状态位追踪](../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_top/work_q.json) · [PQR 输出分类](../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_pred_quant_recon/output_bits.json) · [存储清单](../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_frame_top/memories.json)

</details>

### 评估开销与复现

本次综合、时序分析和功耗估算共用 **36 分 46 秒**（扣除系统睡眠），单个工具的峰值内存约 **11.72 GiB**（gibibyte）。评估使用电子设计自动化（Electronic Design Automation，EDA）工具，没有新增大模型调用。

<details>
<summary>查看运行前的功能检查、各步用时和资源消耗</summary>

原始 PPA 基线使用一份单独的测试计划，包含 12 条检查点。测量前，先按 `frame-control` 计划用 3 帧校准周期精确 C++ 模型，再用另外 2 帧对照原 RTL。84,649 拍一致，12 条检查点全部通过。第 2 节的离线联调复用了相同的验证图像，执行的是另一份计划。这里的 2 帧用于确认功能检查通过后可以启动评估，静态时序分析检查的是整帧网表中受约束的路径。

| 环节 | 本次实际用时 |
| --- | ---: |
| Verilator 编译原 RTL | 12.05 秒 |
| 用软件 C 模型的参考输出校准周期精确 C++ 模型，3 帧 | 0.75 秒 |
| 新用例逐拍对照，2 帧、84,649 拍、12 条检查点 | 7.93 秒 |
| PPA 评估，扣除系统睡眠 | **36 分 46 秒** |
| PPA 评估，从启动到结束，含系统睡眠 | **49 分 37 秒** |

本次复用了已编译的周期精确 C++ 模型和软件 C 模型的参考输出。PPA 两行记录同一次运行，系统睡眠合计约 12 分 51 秒。扣除睡眠后，单核映射用时 10 分 30 秒，整帧时序与功耗分析用时 12 分钟，两项合计约占 PPA 评估时间的 61%。

PPA 评估的各个子进程合计占用约 2,563 秒的处理器时间（Central Processing Unit time，CPU time）。峰值内存取单个工具报告的最高值（macOS `peak memory footprint`），原始评估目录约 528 MiB（mebibyte）。

</details>

[分步用时和内存](../examples/dsc_chronon_frame/evidence/ppa/measurement.json) · [综合与时序原始数据包](reports/DSC-PPA-20261214.zip) · [工具设置与复跑命令](../examples/dsc_chronon_frame/PPA_zh.md)

<a name="7-复跑范围"></a>

## 8. 复跑范围

- **复算已有实验。** 用首页的离线命令核对模型对照、25 条修订后的检查点，以及输入缓冲案例的逐拍数据。 [离线命令](../README.md#离线核对实测结果) · [数据索引](../examples/dsc_chronon_frame/evidence/README.md)
- **从源码重跑整帧。** 使用仓库中的 [RTL](../rtl/)、[周期精确 C++ 模型](../examples/dsc_chronon_frame/framework/)、构建脚本和 12 帧合成测试向量即可重建两套仿真程序。测试包已含软件 C 模型的预期输出。复现专项实验还需要对应的输入和构建配置。 [输入和环境](../README.md#准备整帧复现输入) · [构建与仿真](../examples/dsc_chronon_frame/README.md#复现步骤) · [独立重建记录](../examples/dsc_chronon_frame/evidence/standalone-rebuild.json)
- **复核 UVM 例子。** 离线比较已有 UVM 与 C++ 两种驱动的采样结果。[对照程序与命令](../examples/fmagent_tri_module/README_zh.md#运行模块测试)
- **核对或重跑时序和 PPA。** 可离线复算报告数字。若要重新综合，在两层验证完成后配置五个标准单元库文件，执行 `ppa`。[评估操作与输出](../examples/dsc_chronon_frame/PPA_zh.md)

## 总结与讨论

**整帧对照和模块单测可以并行开展。** 整帧测试检查各模块协同工作时的编码结果与传输顺序，模块单测则把检查点落实到具体函数和对应 RTL，直接控制等待、恢复和缓冲区读写条件。12 帧对照在并行执行后节省了约三分之二的时间。切片控制器和像素前端的对照表明，已有 UVM 环境的团队可以复用相同的激励、参考函数和检查要求。

**评价检查点质量，要看原要求能否转化为有效测试。** 本次 Kimi 保留原要求并通过的比例较高，M4 在修订后验收的条数更多。复核模型还可以发现测试遗漏的场景。决定一条检查点是否完成验证的，是新输入能否触发它、所需信号是否可见，以及实际行为是否符合有独立依据的预期。

**两个切片核占标准单元面积的 97.1%，输入和输出缓冲占大数组容量的 93.1%。** Yosys 统计的标准单元面积为 **0.3081 mm²**，OpenSTA 估算的逻辑功耗为 **188.70 mW**。单独核算存储后，Slang 与 Yosys 均得到 **980.1 KiB** 的大数组容量，是 64 KiB 参考目标的 **15.31 倍**。其中 912 KiB 用于帧输入和输出。这些大数组的存储宏面积需另计。降低存储需求应优先核对编码过程中必须同时保留的图像行数。[查看时序、面积与存储明细](reports/README.md)

**时序瓶颈位于块预测模块。** Yosys 和 ABC 完成综合映射后，OpenSTA 将最慢路径定位到从像素横坐标到预测选择的组合逻辑。完成预测选择并满足寄存器建立时间共需 **22.444 ns**，超出每拍 4 ns 的预算 **18.444 ns**。

**结论：GPT 生成的 DSC 编码器通过了本次整帧功能验证，但未满足物理实现所要求的 250 MHz 时序目标，且存在存储器面积过大的风险。**
