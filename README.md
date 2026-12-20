# DSC 编码器验证框架

[验证总报告](docs/REPORT_zh.md) · [架构图](docs/REPORT_zh.md#1-架构与验证顺序) · [硬件源码](rtl/) · [周期精确 C++ 模型](examples/dsc_chronon_frame/README.md) · [时序与面积报告](docs/reports/README.md)

DSC（Display Stream Compression，显示流压缩）编码器接收像素和编码参数，将图像划分为切片，由两个切片核并行编码，再按顺序输出压缩码流。

本项目验证一款由大语言模型生成的 DSC 1.2b 编码器。我们先用项目软件 C 模型校准周期精确 C++ 模型，再将其与寄存器传输级设计（Register Transfer Level，RTL）逐拍对照，最后通过综合和静态时序分析评估硬件实现。

**整帧功能测试全部通过，但设计未达到 250 MHz 的时序目标，输入和输出缓冲也占用了过多存储空间。**

## 验证方法

我们使用 DeepSeek Harness 调度验证流程。FM-Agent（FM 指 Formal Methods，形式化方法）结合项目软件 C 模型和 RTL 的语义抽象语法树生成模块函数，并推导模块规约和检查点。我们将这些函数接入 C++ 框架，构建周期精确模型，并依据检查点设计测试。

1. **校准周期精确 C++ 模型。** 将相同的像素和配置送入项目软件 C 模型与周期精确 C++ 模型，逐帧比较图像参数集、压缩码流和分块长度。三项一致后固定模型和配置。
2. **并行验证 RTL。** 整帧测试逐拍比较顶层接口和两个切片核的关键状态。模块单元测试将同一组输入送入 C++ 模型中的函数和对应的 RTL 模块，检查状态转换和计算结果。不同帧和独立的模块用例可以并行执行。

以[切片控制器](examples/dsc_chronon_frame/cases/group-init/README.md)为例，处理非首行时，控制器必须等到预测数据就绪才能进入预测状态。这个例子展示了同一个检查点如何对应到 [RTL 状态机](rtl/dsce_slice_ctrl.sv#L38-L42)、[模型函数](examples/dsc_chronon_frame/models/controller/module.c#L27-L32)和逐拍测试。

## 主要结果

| 检查项 | 原实验结果 |
| --- | --- |
| [整帧功能与接口时序](docs/REPORT_zh.md#3-整帧与模块结果) | 237 次整帧测试的编码结果均与软件 C 模型一致。累计对照 13,757,706 个时钟周期，受检信号均一致。 |
| [并行性能](docs/REPORT_zh.md#5-覆盖率软件测试方法与并行) | 同一批 12 帧从串行改为并行执行，总耗时从 74.64 秒降至 24.92 秒，约加速 3 倍。 |
| [时序](docs/reports/README.md) | 目标频率为 250 MHz，最差建立时间裕量为 −18.444 ns。最长路径位于切片核的预测选择逻辑。 |
| [存储需求](docs/REPORT_zh.md#大容量存储需求与-sram-面积) | 大数组共需 980.1 KiB，约为后续设计 64 KiB 参考目标的 15.3 倍。输入和输出缓冲占 93.1%。 |

## 快速开始

仓库提供受测 RTL、周期精确 C++ 模型、测试用例和参考输出。运行随附用例无需在线模型账号。项目软件 C 模型的源码未随仓库分发，详见[参考输出与源码许可](docs/PROJECT_C_zh.md)。

- **阅读源码**　从[整帧顶层](rtl/dsce_frame_top.sv)和 [`FrameModel::encode()`](examples/dsc_chronon_frame/framework/frame_model.hpp#L24-L40) 开始，或[按模块查看 RTL 和模型函数](rtl/README.md#按模块查看源码)。
- **运行仿真**　先[准备 12 帧测试输入](#准备整帧复现输入)，再按[构建与仿真步骤](examples/dsc_chronon_frame/README.md#复现步骤)运行。模块测试另有[两种测试方式的对照示例](examples/fmagent_tri_module/README_zh.md)。
- **查看实验数据**　可直接查看[检查点质量与模型开销](docs/REPORT_zh.md#4-检查点质量与模型开销)、[覆盖率](docs/REPORT_zh.md#5-覆盖率软件测试方法与并行)和[原始工具报告](docs/reports/README.md)，也可[用 Python 核对结果](#离线核对实测结果)。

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

解压后，按[整帧仿真说明](examples/dsc_chronon_frame/README.md#复现步骤)分别构建周期精确 C++ 模型和 RTL 仿真程序。其他用例见[尾字测试](examples/dsc_chronon_frame/WORKFLOW_zh.md)。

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

最后一条命令会显示存储告警。`resources.messages` 列出主要存储开销和预算依据，`timing_met` 表示时序是否达标。

[时序与面积评估方法](examples/dsc_chronon_frame/PPA_zh.md) · [源码与第三方许可](NOTICE_zh.md)
