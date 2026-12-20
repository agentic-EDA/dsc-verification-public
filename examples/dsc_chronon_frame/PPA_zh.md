# DSC 时序与 PPA 复跑指南

[总报告第 7 节 · 评估方法与结果](../../docs/REPORT_zh.md#7-时序与-ppa-基线) · [四组结果](evidence/ppa/fixed/baseline.json) · [各步骤耗时](evidence/ppa/measurement.json) · [整帧关键路径](evidence/ppa/fixed/dsce_frame_top/critical.rpt)

**建议用 [`pipeline`](#运行顺序) 一次完成存储预检、整帧校准、逐拍验证和时序与 PPA 评估。** 已经完成两层验证时，也可单独执行 `ppa`。程序核对周期精确 C++ 模型的版本、校准帧、验证帧、计划、检查结果和 RTL 构建记录。综合的输入是 Verilator 仿真使用的原 RTL。

## 设计目标与测量条件

**250 MHz 来自 DSC 双核编码器的设计目标。** 两个切片核各以 250 MHz 运行，每核处理一个物理像素平均最多用 3 个周期，计入启动和收尾。FHD60 的 148.5 MHz 描述像素输入节奏。

| 项目 | 依据 | 本次如何评估 |
| --- | --- | --- |
| 核心时钟 | [时钟约束第 2 行](../../constraints/fhd60.sdc#L2) | `create_clock -name core_clk -period 4.000 [get_ports clk]`，每拍 4 ns，频率为 1 ÷ 4 ns = 250 MHz |
| 时序收敛 | [Harness 判定代码](tools/dsc_ppa.py)读取 OpenSTA 建立和保持检查结果 | 两项均要求最差裕量 ≥ 0、总负裕量为 0、违例端点数为 0 |
| 吞吐 | 项目架构与帧顶层规约 | 需要用运行周期、像素数及输入握手检查。这里的 `timing_met` 只判断静态时序，未用它判定每像素周期数或 FHD60 实时吞吐 |
| 面积、功耗 | 本版项目没有规定对应上限 | 按相同的单元库、时钟和活动率设置记录面积与功耗，供后续比较 |

项目约束文件只指定时钟目标，实际工艺和接口条件由集成方确定。本次选择 [ASAP7 RVT 典型角](tools/ppa/library.hashes)、0.7 V、25 °C，采用理想时钟和零输入输出延迟。功耗按每周期平均翻转 0.5 次、高电平占比 50% 估算。[OpenSTA 分析设置](tools/ppa/report.tcl)记录了这些假设。面积和功耗不含大存储宏、实际时钟树和布线。

本次测量使用仓库中的 [22 个 RTL 输入](../../rtl/)和 [4 ns 时钟约束](../../constraints/fhd60.sdc#L2)。约束文件与[原始实验记录](evidence/ppa/fhd60.sdc)逐字节相同。复跑时，脚本按 [RTL 清单](results/source_manifest.json)和[时钟文件校验值](tools/ppa/constraint.sha256)核对输入。时钟文件沿用[项目许可](DSC-SOURCE-LICENSE)。

## 先读已有结果

在 `examples/dsc_chronon_frame` 下用 Python 3.11 或更新版本运行下面的命令。它会核对保存的 Yosys 单元统计、OpenSTA 时序及功耗、存储容量、位宽和各步骤用时，无需 EDA 工具或模型密钥。

```sh
python3 tools/verify_ppa_baseline.py
```

`evidence_consistent: true` 表示保存的工具报告与指标一致，校准帧和验证帧编号无重叠。脚本还会核对三组定向路径、时间记录，以及把同一控制器的检查周期从 4 ns 减至 0.5 ns 时裕量是否相应减少 3.5 ns。`timing_met: false` 表示双核整帧在本次约束下未达到 250 MHz。

如需核对工具原始输出，可下载[综合与静态时序分析数据](../../docs/reports/DSC-PPA-20261214.zip)。

## 仿真前检查存储需求

**只检查存储时，无需构建周期精确 C++ 模型、安装综合工具或调用在线模型。** 在 `examples/dsc_chronon_frame` 下使用 Python 3.12。下方命令使用本仓库的 [RTL 文件清单](../../rtl/files.f)。已有 Python 环境时可跳过创建虚拟环境的两行。

```sh
export DSC_SRC="$(cd ../.. && pwd)"
python3 -m venv work/storage-venv
. work/storage-venv/bin/activate
python3 -m pip install pyslang==11.0.0
python3 tools/prepare_pipeline.py --source "$DSC_SRC" --resources-only \
  --output work/storage.json
python3 tools/dsc_qualification.py resources --config work/storage.json
python3 tools/dsc_qualification.py report --config work/storage.json
```

`work/storage.json` 是运行配置。完整结果写入 `work/storage/resources/resources.json`。先看 `messages` 中的容量和主要来源，再看 `budget_status` 是否超出项目预算。每次重新生成配置时请换一个未使用的文件名。

本次受测设计的[实测清单](evidence/resources/resources.json) 包含 84 个大数组，合计 980.1 KiB，输入和输出缓冲共占 93.1%。清单中的每一项用实例路径标识，后面的两个数字依次是字宽（位）和深度。程序核对 22 个 RTL 输入，用 Slang 展开设计并选择通过非阻塞赋值写入的静态非打包数组，筛选阈值与综合脚本一致，均为大于 1,024 位。

**如需按预算自动拦截**，把上限换算成字节传给配置脚本。以下采用后续设计的 64 KiB 参考目标演示预算检查。受测设计没有规定存储上限。运行第二条命令时应得到 `exceeded` 和退出码 3，表明已完成检查并检出超预算。

```sh
python3 tools/prepare_pipeline.py --source "$DSC_SRC" --resources-only \
  --storage-budget-bytes 65536 --output work/storage-budget.json
python3 tools/dsc_qualification.py resources --config work/storage-budget.json
```

| 使用条件 | 如何理解结果 | 单独执行 `resources` 的退出码 |
| --- | --- | ---: |
| 未配置预算 | `not_configured`。超过 64 KiB 时提示容量风险，仅供跨版本比较 | 0 |
| 大数组已超过配置的总预算 | `exceeded`，`budget_met=false` | 3 |
| 大数组未超过总预算 | `undetermined`。仍需核算小数组、寄存器和实际分配的存储宏 | 0 |
| 源码与固定版本不符、输入缺失或预算无效 | `error`，请检查配置和源文件 | 1 |

实际执行的输出包含 `capacity_warning`、`budget_status` 和中文 `messages`。独立检查可用于脚本的超预算拦截。校准、逐拍验证和 PPA 分别保留各自的执行结果，因此即使资源超标，也能继续定位功能和时序问题。

完整流程中，若配置了 `paths.dsc_source`，`calibrate` 会先自动检查存储，默认把清单放在校准目录旁的 `<校准目录名>-resources/resources.json`。也可指定 `paths.resources`。`report` 只读取已有证据。完成综合后查看 `ppa.resources`，其中 `slang_shapes_matched` 表示两份清单逐项一致，`logical_ports` 记录 Yosys 识别的逻辑读写口。实际 SRAM 选型和映射仍需核验，见[总报告](../../docs/REPORT_zh.md#大容量存储需求与-sram-面积)。

## 从源码重跑

### 准备工具和输入

- 按[构建说明](README.md#复现步骤)准备周期精确 C++ 模型、YAML 配置和测试向量。在本仓库根目录执行 `export DSC_SRC="$PWD"`，即可使用 [`rtl/`](../../rtl/) 和 [`constraints/fhd60.sdc`](../../constraints/fhd60.sdc)。将 `DSC_CASES` 指向包含 `cases.json` 的目录。
- 本机使用 Python 3.14、Verilator 5.050、带 Slang 插件和 ABC 的 Yosys 0.70+240（`5cdfd1241`）、[OpenSTA](https://github.com/The-OpenROAD-Project/OpenSTA) 3.2.0（`107f9ea3`）。将 `yosys`、`sta` 和 `verilator` 放入 `PATH`。独立安装的 Tcl 还应配置 `TCL_LIBRARY`。脚本使用 Bash 和 macOS 的 `/usr/bin/time -l`，Linux 分支使用 GNU `time -v`。
- 将 [ASAP7 的 NLDM 库](https://github.com/The-OpenROAD-Project/OpenROAD-flow-scripts/tree/master/flow/platforms/asap7/lib/NLDM)中 SIMPLE、INVBUF、AO、OA、SEQ 的 RVT TT 文件解压为 `.lib`，放在同一个目录。`DSC_PPA_LIB` 指向该目录。[文件名和 SHA-256](tools/ppa/library.hashes)对应解压后的文件。脚本不下载库。
- 完整重跑会保存中间网表并使用较多内存。本次保存的原始 PPA 文件约 528 MiB，运行时还需要交换空间。可用磁盘低于 2 GiB 时，执行器终止当前计算并保留日志。

### 运行顺序

以下命令从 `examples/dsc_chronon_frame` 运行。已有模型和带模块采样的 RTL 仿真程序时，跳过相应的构建命令。若已有包含 `dsc_source`、`ppa_lib` 和 `ppa` 路径的配置，也可直接进入第二步。

**1. 准备一次配置。** `DSC_PPA_LIB` 指向解压后的五份单元库。默认计划用 3 帧校准，用另 2 帧逐拍验证，包含 12 条 CK。它只执行这份计划中的检查。

```sh
work="$PWD/work"
python3 -m pip install pyslang==11.0.0 PyYAML
python3 tools/build_rtl.py "$DSC_SRC" "$work/rtl-probes" --module-probes --jobs 2
python3 tools/prepare_pipeline.py --source "$DSC_SRC" --inputs "$DSC_CASES" \
  --work "$work" --ppa-lib "$DSC_PPA_LIB" --output "$work/accept.json"
```

[配置脚本](tools/prepare_pipeline.py)会检查输入路径，使用仓库中的整帧测试计划。每个新配置对应一个同名输出目录，已有配置不会被覆盖。若构建目录不同，用 `--rtl` 指定带采样功能的 `Vdsce_frame_top`。正式预算可在准备时通过 `--storage-budget-bytes`、`--cell-area-budget-um2` 和 `--estimated-power-budget-mw` 分别指定。后两项仅约束标准单元面积和当前活动率假设下的估算功耗。

**2. 启动一次验收。** 直接用 Python 运行固定计划。

```sh
python3 tools/dsc_qualification.py pipeline --config "$work/accept.json"
```

**3. 读取进度和判定。** `report` 只读取并核对证据。运行中查看 `pipeline.stage` 和 `ppa.last_step`。结束后查看 `pipeline.markdown` 和 `pipeline.report` 指向的中文报告及 JSON。按上面的配置，它们保存在 `work/accept/pipeline/`。

```sh
python3 tools/dsc_qualification.py report --config "$work/accept.json"
```

| 自动化脚本的退出码 | 如何判断 |
| --- | --- |
| 0 | 已评估项目均满足预算且无待判定项 |
| 1 | 功能测试失败或执行器出错，查看 `stage` 和 `error` |
| 2 | 输入、前一阶段记录或工具条件不满足，无法完成验收 |
| 3 | 流程完成，至少一项时序或资源指标未达标。受测编码器在 250 MHz 下返回此值 |
| 4 | 已评估项目均未超标，但仍有待判定项，例如缺少预算或存储总量尚未核清 |

### 重新测量与复用已有结果

- 默认 `ppa_mode=run`。使用新输出目录时，程序实际调用 Yosys、ABC 和 OpenSTA。单独启动 `ppa` 的命令为 `python3 tools/dsc_qualification.py ppa --config "$work/accept.json"`，仅在已通过两层验证且 PPA 目录未使用时执行。单独 `ppa` 返回 0 仅表示测量完成。
- 再次运行同一配置时，`pipeline` 先核对已完成的各阶段。只有校准、模型、验证用例、RTL、约束及原始测量记录一致时才复用。`stages` 中的 `origin` 分别用 `run`、`reuse` 和 `baseline` 表示本次执行、复核已有记录和复算仓库基线。已有记录不完整或发生变化时停止。需要全新测量时，用新的配置文件名生成新目录。
- 仅需重跑功能验证并复算已有整帧 PPA 时，第一步用 `--baseline` 替换 `--ppa-lib "$DSC_PPA_LIB"`，使用新的输出文件名。此模式要求 RTL 与时钟约束和仓库基线一致，重新核对原始面积、时序、功耗和存储报告。工具失败时不会自动切换到此模式。
- 可以单独执行两层仿真和存储预检。本版本的执行器读取已保存的测试计划。

编译、校准和逐拍对照的用时分别保存在 `rtl-build.json`、`calibration.json` 和 `verification.json` 的 `seconds`。PPA 单独记录三种时间。`wall_seconds` 是开始到结束的实际等待时间，`seconds` 来自单调时钟，在这台 Mac 上会扣除系统睡眠，`cpu_seconds` 累加子进程占用 CPU 的时间。多个核心同时工作时，CPU 时间可能大于等待时间。内存关注峰值，不能把各步峰值相加。原生工具日志还保留了 macOS 的峰值内存占用或 GNU time 的最大驻留内存。

## 测量方法与输出

[总报告第 7 节](../../docs/REPORT_zh.md#评估方法与-rtlscout-的关系)说明了如何参考 RTLScout。复跑使用仓库内的 [Yosys 和 ABC 映射脚本](tools/ppa/basic.sh)及 [OpenSTA 分析脚本](tools/ppa/report.tcl)，无需安装 RTLScout。

| 步骤 | 做法 | 结果文件，相对 `paths.ppa` |
| --- | --- | --- |
| 输入核对 | 读取仿真构建记录和源码清单，逐项核对 22 份 RTL 输入、4 ns 时钟和 5 个单元库 | `summary.json` 的 `inputs` 和 `tools` |
| 展开与存储统计 | Slang 分别展开完整顶层、外围和子模块。整帧中两个切片核参数相同，单核按最大宽 512、带高 24 展开 | `run/results/*/memories.json`、`cuts.json` |
| 存储资源复核 | 在拆分大数组之前统计容量，报告预算和逻辑端口。已有预检时核对每个大数组的路径、位宽和深度 | `progress.json`、`summary.json` 的 `resources` |
| 综合与映射 | 超过 1,024 位的存储阵列引出为读写端口。为控制内存，分开处理 97 组有符号除 3 和取余，核对原有 208 个运算的操作数、位宽和符号，在 ABC 前展平。使用 BUFx2 输入驱动和 10 fF 映射负载 | `run/fixed/*/stat.json`、`mapped.v` |
| 整帧装配 | 连接两个单核实例和外围电路，交叉核对整帧与分层展开的存储尺寸、端口和标准单元面积 | `run/fixed/dsce_frame_top/wrapper.v`、`combined_cells.json` |
| 时序与功耗 | OpenSTA 链接整帧，在同一张时序图上分析路径。PQR 单测使用虚拟时钟。控制器另用 500 ps 复查时钟单位，主结果统一用 4,000 ps | `run/fixed/*/timing.rpt`、`paths_max.rpt`、`paths_min.rpt`、`run/fixed/baseline.json` |
| 定位与复查 | 从触发器和打包位号追溯字段，另查块预测低位、重建误差、量化残差三组路径 | `run/fixed/dsce_top/work_q.json`、`paths_by_signal.json`、`run/fixed/dsce_pred_quant_recon/output_bits.json` |
| 记录开销 | 记录每步起止和用时、评估总用时、子进程 CPU 时间、驻留内存和工具原生日志 | `progress.json`、`summary.json`、`run.log` 及各步骤的 `.log` / `.rpt` |

[约束和功耗设置](tools/ppa/report.tcl)采用理想时钟和零输入输出延迟。单元库为 0.7 V、25 °C 的典型角。静态分析不加外部负载和布线寄生，存储读数据按周期开始到达，写端口按周期末截止。功耗固定主输入和寄存器输出每周期平均翻转 0.5 次，高电平占比 50%，由组合门传播活动率。结果不含存储宏、时钟树和物理布线。OpenSTA 对全加器和半加器库模型输出时序弧的告警单独保留，脚本检查最终映射未使用这些单元。
