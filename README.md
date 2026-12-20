# DSC（Display Stream Compression）验证与实测复核

DSC（Display Stream Compression，显示流压缩）编码器接收图像像素和编码参数，由两个切片核并行编码，再按顺序输出压缩码流。本项目验证编码结果、接口时序和模块行为，并评估硬件实现所需的资源。受测对象为寄存器传输级设计（Register Transfer Level，RTL）。

**[中文验证总报告](docs/REPORT_zh.md) · [受测 RTL](rtl/) · [周期精确 C++ 模型](examples/dsc_chronon_frame/framework/) · [验证流程图](docs/REPORT_zh.md#1-架构与验证顺序) · [时序与面积报告](docs/reports/README.md)**

在 237 次整帧测试中，周期精确 C++ 模型的编码结果均与项目软件 C 模型一致。模型与原 RTL 累计对照 13,757,706 拍，受检信号均一致。另一次 12 帧并行实验把总耗时从 74.64 秒缩短至 24.92 秒。综合后，设计未达到 250 MHz 时序目标。大数组共需 980.1 KiB（kibibyte），约为 64 KiB 参考目标的 15.31 倍，输入和输出缓冲占 93.1%。

## 如何使用

| 目的 | 入口 | 需要准备 |
| --- | --- | --- |
| 复核实测结果 | [六项离线核对](#离线核对实测结果) | Python 3.11 或更高版本 |
| 比较模型函数与 RTL | [切片控制器用例](examples/dsc_chronon_frame/cases/group-init/README.md) · [两种模块测试方式](examples/fmagent_tri_module/README_zh.md) | 查看源码与保存的轨迹 |
| 重新运行 12 帧基础测试 | [准备输入](#准备整帧复现输入) · [构建与仿真](examples/dsc_chronon_frame/README.md#复现步骤) | 编译器、仿真工具和依赖，使用已保存的参考值 |
| 重新运行尾字专项测试 | [固定测试计划](examples/dsc_chronon_frame/WORKFLOW_zh.md) | 另行构建模块采样程序 |
| 核查时序和存储风险 | [工具原始报告](docs/reports/README.md) · [评估步骤](examples/dsc_chronon_frame/PPA_zh.md) | 查阅和复算已有结果无需重新综合 |

本版提供离线复核与固定用例仿真。原实验中，DeepSeek Harness 调度模型生成检查点、编写测试、修订和审计。离线复跑直接使用保存的计划和参考值，无需模型账号。完整实验、并行计时与 12 帧基础测试使用的输入和统计范围见[总报告](docs/REPORT_zh.md#三批整帧实验各测了什么)。自行生成新图像的参考值需另行准备[项目软件 C 模型](docs/PROJECT_C_zh.md)。

## 源码入口

| 想看什么 | 从哪里开始 |
| --- | --- |
| 受测硬件如何连接两个切片核 | [整帧顶层 `dsce_frame_top.sv`](rtl/dsce_frame_top.sv) · [单核顶层 `dsce_top.sv`](rtl/dsce_top.sv) · [编译文件列表](rtl/files.f) |
| 编码结果的参考值如何计算 | [项目软件 C 模型入口、12 帧复算与源码许可](docs/PROJECT_C_zh.md) · [软件 C 模型和 RTL 文件清单](examples/dsc_chronon_frame/results/source_manifest.json) |
| 周期精确 C++ 模型如何逐拍运行 | [整帧模型 `FrameModel`](examples/dsc_chronon_frame/framework/frame_model.hpp) · [模块调度 `tick()`](examples/dsc_chronon_frame/framework/chronon_units.hpp) · [帧级连接](examples/dsc_chronon_frame/models/frame_wiring/module.cpp) · [核内连接](examples/dsc_chronon_frame/models/slice_wiring/module.cpp) |
| 同一个状态在 RTL 和模型中如何实现 | [切片控制器 RTL](rtl/dsce_slice_ctrl.sv#L38-L42) · [模型函数 `dsce_ctrl_next()`](examples/dsc_chronon_frame/models/controller/module.c#L27-L32) · [调用该函数的 C++ 模块](examples/dsc_chronon_frame/framework/chronon_units.hpp#L123-L158) |

项目软件 C 模型提供整帧编码的参考结果。仓库保存了[预期输出和配套输入](#准备整帧复现输入)。周期精确 C++ 模型由 C++ 框架和模块函数组成。可从 [`FrameModel::encode()`](examples/dsc_chronon_frame/framework/frame_model.hpp#L24-L40) 查看整帧执行流程，从 [`Slice::tick()`](examples/dsc_chronon_frame/models/slice_wiring/module.cpp#L85) 查看切片核每拍如何处理数据。

## 报告导读

| 想了解什么 | 总报告中的位置 |
| --- | --- |
| FM-Agent（FM 取自 Formal Methods，形式化方法）、仿真与综合分析工具各负责什么 | [系统工具链与分工](docs/REPORT_zh.md#系统工具链与分工) |
| 如何用项目软件 C 模型校准周期精确 C++ 模型，再与 RTL 逐拍比较 | [验证流程](docs/REPORT_zh.md#1-架构与验证顺序) |
| 整帧仿真、模块单测和通用验证方法学（Universal Verification Methodology，UVM）示例各测了什么 | [仿真结果与差异定位](docs/REPORT_zh.md#3-整帧与模块结果) |
| 各模型生成的检查点质量如何，怎样统计覆盖率 | [模型对照](docs/REPORT_zh.md#4-检查点质量与模型开销) · [覆盖率](docs/REPORT_zh.md#5-覆盖率软件测试方法与并行) |
| 静态随机存取存储器（Static Random-Access Memory，SRAM）需要多大，能否在仿真前告警 | [资源检查与预算设置](examples/dsc_chronon_frame/PPA_zh.md#仿真前检查存储需求) |
| 250 MHz 的依据是什么，为什么未收敛，面积和功耗有多大 | [功耗、性能和面积（Power, Performance and Area，PPA）基线](docs/REPORT_zh.md#7-时序与-ppa-基线) |
| 哪些缓冲占用的存储空间最多，面积统计是否包含 SRAM | [存储需求与面积](docs/REPORT_zh.md#大容量存储需求与-sram-面积) |

## 离线核对实测结果

在仓库根目录用 Python 3.11 或更高版本执行以下命令，无需在线模型或重新仿真。

```sh
# 复算检查点及模型对照结果
python3 examples/dsc_chronon_frame/tools/verify_m4_comparison.py
python3 examples/dsc_chronon_frame/tools/score_recorded_ck.py

# 核对输入缓冲单测及两种驱动的输出
python3 examples/dsc_chronon_frame/tools/verify_bank_release.py
python3 examples/fmagent_tri_module/scripts/compare_routes.py

# 核对尾字测试的观测记录
python3 examples/dsc_chronon_frame/tools/verify_dsh_tail.py

# 核对时序、面积和功耗
python3 examples/dsc_chronon_frame/tools/verify_ppa_baseline.py
```

最后一条命令会显示存储告警。查看 `resources.messages` 了解主要开销与预算依据，`resources.slang_shapes_matched` 表示 Slang 与 Yosys 的大数组清单是否一致，`timing_met` 表示时序是否达标。

## 准备整帧复现输入

**复跑 12 帧基础测试**时，在仓库根目录执行以下命令。构建脚本按[版本清单](examples/dsc_chronon_frame/results/source_manifest.json)核对受测版本 `ed696616` 的 22 个 RTL 输入。测试包包含对应的软件 C 模型参考结果。复核尾字用例见[固定计划说明](examples/dsc_chronon_frame/WORKFLOW_zh.md)。

```sh
export DSC_SRC="$PWD"
export DSC_CASES="$PWD/examples/dsc_chronon_frame/work/cases"
evidence="$PWD/examples/dsc_chronon_frame/evidence"
mkdir -p "$DSC_CASES"
(cd "$evidence" && shasum -a 256 -c frame-vectors.tar.gz.sha256)
tar -xzf "$evidence/frame-vectors.tar.gz" -C "$DSC_CASES"
```

随后按[构建命令](examples/dsc_chronon_frame/README.md#复现步骤)用 Slang 提取 AST，再分别构建周期精确 C++ 模型和原 RTL 的仿真程序。


[时序和面积复跑说明](examples/dsc_chronon_frame/PPA_zh.md) · [源码与依赖许可](NOTICE_zh.md)
