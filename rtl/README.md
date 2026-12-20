# DSC（Display Stream Compression）编码器的硬件设计与周期精确 C++ 模型源码

[验证总报告](../docs/REPORT_zh.md) · [周期精确 C++ 模型](../examples/dsc_chronon_frame/framework/frame_model.hpp) · [逐拍调度](../examples/dsc_chronon_frame/framework/chronon_units.hpp) · [构建与仿真](../examples/dsc_chronon_frame/README.md#复现步骤)

本目录保存验证使用的寄存器传输级（Register Transfer Level，RTL）设计，采用 SystemVerilog 编写。整帧顶层 [`dsce_frame_top`](dsce_frame_top.sv) 连接输入缓冲、两个 [`dsce_top`](dsce_top.sv) 切片核和帧输出模块。Slang 展开后共 18 种模块、48 个实例。

## 按模块查看源码

左列链接到原 RTL，右列链接到周期精确 C++ 模型中实现对应行为的主要函数。整帧调度和核内连接由 C++ 实现，部分功能分布在多个文件中，同一个模块的多个实例可复用同一份实现。

| RTL 模块 | 功能 | 周期精确 C++ 模型的主要实现 |
| --- | --- | --- |
| [`dsce_frame_top`](dsce_frame_top.sv) | 整帧输入、双核调度与输出 | [`frame_wiring/module.cpp`](../examples/dsc_chronon_frame/models/frame_wiring/module.cpp) · [`scheduler/module.c`](../examples/dsc_chronon_frame/models/scheduler/module.c) |
| [`dsce_band_input`](dsce_band_input.sv) | 输入分带与双缓冲 | [`band/module.c`](../examples/dsc_chronon_frame/models/band/module.c) |
| [`dsce_frame_output`](dsce_frame_output.sv) | 按规定顺序输出码流 | [`frame_output/module.c`](../examples/dsc_chronon_frame/models/frame_output/module.c) |
| [`dsce_top`](dsce_top.sv) | 单个切片核的数据通路与状态推进 | [`slice_wiring/module.cpp`](../examples/dsc_chronon_frame/models/slice_wiring/module.cpp) · [`datapath/module.c`](../examples/dsc_chronon_frame/models/datapath/module.c) |
| [`dsce_cfg_pps`](dsce_cfg_pps.sv) | 配置检查与图像参数集生成 | [`cfg/module.c`](../examples/dsc_chronon_frame/models/cfg/module.c) · [`pps/module.c`](../examples/dsc_chronon_frame/models/pps/module.c) |
| [`dsce_slice_ctrl`](dsce_slice_ctrl.sv) | 切片控制状态机 | [`controller/module.c`](../examples/dsc_chronon_frame/models/controller/module.c) |
| [`dsce_pixel_frontend`](dsce_pixel_frontend.sv) | 像素预处理 | [`frontend/module.c`](../examples/dsc_chronon_frame/models/frontend/module.c) |
| [`dsce_pixel_buffer`](dsce_pixel_buffer.sv) | 输入像素缓存 | [`pixels/module.c`](../examples/dsc_chronon_frame/models/pixels/module.c) |
| [`dsce_line_buffer`](dsce_line_buffer.sv) | 重建像素行缓存 | [`line/module.c`](../examples/dsc_chronon_frame/models/line/module.c) |
| [`dsce_bp_search`](dsce_bp_search.sv) | 块预测搜索 | [`bp/module.c`](../examples/dsc_chronon_frame/models/bp/module.c) |
| [`dsce_pred_quant_recon`](dsce_pred_quant_recon.sv) | 预测、量化与重建 | [`pqr/module.c`](../examples/dsc_chronon_frame/models/pqr/module.c) |
| [`dsce_flatness`](dsce_flatness.sv) | 平坦度判定 | [`flat/module.c`](../examples/dsc_chronon_frame/models/flat/module.c) |
| [`dsce_ich`](dsce_ich.sv) | 索引颜色历史 | [`ich/module.c`](../examples/dsc_chronon_frame/models/ich/module.c) |
| [`dsce_mode_select`](dsce_mode_select.sv) | 编码模式选择 | [`mode/module.c`](../examples/dsc_chronon_frame/models/mode/module.c) |
| [`dsce_entropy`](dsce_entropy.sv) | 熵编码 | [`entropy/module.c`](../examples/dsc_chronon_frame/models/entropy/module.c) |
| [`dsce_rate_control`](dsce_rate_control.sv) | 码率控制 | [`rate/module.c`](../examples/dsc_chronon_frame/models/rate/module.c) |
| [`dsce_substream_mux`](dsce_substream_mux.sv) | 子码流复用 | [`mux/module.c`](../examples/dsc_chronon_frame/models/mux/module.c) |
| [`dsce_output_buffer`](dsce_output_buffer.sv) | 切片输出缓冲 | [`output/module.c`](../examples/dsc_chronon_frame/models/output/module.c) |

以预测等待为例，可以对读 [RTL 状态转移](dsce_slice_ctrl.sv#L38-L42)、[C++ 调度](../examples/dsc_chronon_frame/framework/chronon_units.hpp#L135-L157)和[下一状态函数](../examples/dsc_chronon_frame/models/controller/module.c#L27-L32)，再查看[两种测试驱动的逐拍结果](../docs/REPORT_zh.md#uvm-测试例子控制器等待两拍)。

## 版本与许可

本目录保存原设计 `ed696616` 版本的 22 个 RTL 输入，沿用[原项目 MIT（Massachusetts Institute of Technology）许可](LICENSE)。[编译列表](files.f)列出 18 个模块文件和[类型包](dsce_types_pkg.sv)、[数学函数包](dsce_math_pkg.sv)。配置模块另行包含[图像参数集（Picture Parameter Set，PPS）的字段定义](dsce_pps_fields.svh)。[版本清单](../examples/dsc_chronon_frame/results/source_manifest.json)记录完整版本号与逐文件校验值。时序分析使用[本仓库的时钟约束](../constraints/fhd60.sdc)。
