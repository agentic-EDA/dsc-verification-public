# DSC（Display Stream Compression）整帧编码器时序与面积报告

本报告评估 GPT（Generative Pre-trained Transformer）生成的 DSC 1.2b 编码器能否达到项目要求的 **250 MHz**，并核算标准单元面积、功耗和存储需求。评估使用与[整帧功能验证](../REPORT_zh.md#三批整帧实验各测了什么)相同的[寄存器传输级源码](../../rtl/)（Register Transfer Level，RTL），对应[版本清单 `ed696616`](../../examples/dsc_chronon_frame/results/source_manifest.json)。[整帧顶层](../../rtl/dsce_frame_top.sv)包含两个[切片核](../../rtl/dsce_top.sv)以及帧级控制和缓冲电路。

综合工具 Yosys（Yosys Open SYnthesis Suite）和 [Berkeley ABC](https://people.eecs.berkeley.edu/~alanmi/abc/starting.htm) 将 RTL 映射到标准单元库。Yosys 统计单元面积，OpenSTA 负责静态时序分析（Static Timing Analysis，STA）和功耗估算。大容量存储按逻辑容量单独核算。

评估在布局布线前进行，使用 [ASAP7](https://asap.asu.edu/)（Arizona State Predictive 7 nm）的常规阈值电压（Regular Threshold Voltage，RVT）标准单元库。计算采用典型工艺条件（0.7 V、25 °C），假定时钟同时到达各寄存器，外部输入和输出延迟均为零。

## 时序

**限制时钟频率的最慢路径位于[块预测模块](../../rtl/dsce_bp_search.sv)。** 按[项目时钟约束](../../examples/dsc_chronon_frame/evidence/ppa/fhd60.sdc#L2)，电路必须在 4 ns 内根据像素横坐标选取历史像素、比较预测误差，并将结果写入预测选择寄存器。OpenSTA 算出的信号传播时间为 22.431 ns，加上接收寄存器所需的 0.013 ns 建立时间，共需 **22.444 ns**。

| OpenSTA 检查 | 最差裕量 | 违例端点数 | 判定 |
| --- | ---: | ---: | --- |
| [建立时间](../../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_frame_top/timing.rpt#L23-L26) | −18.444 ns | 61,859 | 未通过 |
| [保持时间](../../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_frame_top/timing.rpt#L40-L43) | 0.000 ns | 0 | 通过 |

建立裕量等于时钟周期减去所需时间。本次为 **4.000 − 22.444 = −18.444 ns**。共有 61,859 个接收端点未能在下一拍到来前满足建立时间要求，每个端点只计一次。

![块预测路径与 4 ns 时钟周期的对比](../dsc-timing-budget.svg)

[整帧时序报告](../../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_frame_top/timing.rpt) · [最慢路径逐级延迟](../../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_frame_top/critical.rpt#L1758-L1781) · [违例路径示例](../../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_frame_top/violations_max.rpt)

## 标准单元面积与存储需求

**两个切片核占标准单元面积的 97.1%。** 两个核的配置相同。将 Yosys 统计的单核面积乘以 2，再加上顶层外围逻辑面积，即得到整帧编码器的标准单元面积。

| 组成 | 数量 | 单份面积 | 合计面积 | 原始数据 |
| --- | ---: | ---: | ---: | --- |
| 切片核 | 2 | 149,585.347 µm² | 299,170.694 µm² | [单核报告](dsce_top/area.rpt#L112-L113) · [单元统计](../../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_top/stat.json#L15-L16) |
| 顶层外围逻辑 | 1 | 8,974.413 µm² | 8,974.413 µm² | [外围报告](shell/area.rpt#L94-L97) · [单元统计](../../examples/dsc_chronon_frame/evidence/ppa/fixed/shell/stat.json#L15-L16) |
| **整帧编码器** | | | **308,145.107 µm²** | [双核汇总](dsce_frame_top/combined_cells.json#L1-L6) · [计算方法](../../examples/dsc_chronon_frame/tools/ppa/extract.py#L24-L56) |

整帧编码器共使用 3,284,822 个标准单元，合计 **0.3081 mm²**。[OpenSTA 功耗估算](../../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_frame_top/timing.rpt#L62-L74)为 **188.70 mW**，按目标频率和每拍平均翻转 0.5 次的活动率计算。

**面积和功耗均不含大容量存储宏。** [Slang 预检](../../examples/dsc_chronon_frame/evidence/resources/resources.json)与 [Yosys 综合清单](../../examples/dsc_chronon_frame/evidence/ppa/fixed/dsce_frame_top/memories.json)中的 84 个大数组逐项一致，合计 **980.1 KiB**（kibibyte）。这一容量是后续设计采用的 64 KiB 存储参考目标的 **15.31 倍**。其中输入缓冲占 720 KiB，输出缓冲占 192 KiB，两者合计占 93.1%。

## 对物理实现的影响

**结论：GPT 生成的 DSC 编码器通过了本次整帧功能验证，但未满足物理实现所要求的 250 MHz 时序目标，且存在存储器面积过大的风险。** 块预测模块的最慢路径超出每拍 4 ns 的预算 **18.444 ns**。输入与输出缓冲合计占用 **912 KiB**，应优先核对并行编码时需要同时保留的图像行数。

[验证总报告第 7 节](../REPORT_zh.md#7-时序与-ppa-基线) · [下载 33 份工具报告及统计文件](DSC-PPA-20261214.zip) · [校验值](SHA256SUMS) · [离线复核与复跑说明](../../examples/dsc_chronon_frame/PPA_zh.md#先读已有结果)
