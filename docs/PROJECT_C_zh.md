# DSC（Display Stream Compression）项目软件 C 模型的用途、复跑与源码许可

[验证总报告](REPORT_zh.md) · [整帧复跑](../README.md#准备整帧复现输入) · [文件校验清单](../examples/dsc_chronon_frame/results/source_manifest.json) · [周期精确 C++ 模型的模块函数](../examples/dsc_chronon_frame/models/)

项目软件 C 模型根据图像和编码配置计算参考结果。第一层验证用它校准周期精确 C++ 模型，逐帧核对图像参数集（Picture Parameter Set，PPS）、压缩码流和分块长度。第二层验证将校准后的周期精确 C++ 模型与原始寄存器传输级设计（Register Transfer Level，RTL）逐拍比较，检查数据和握手时刻。

复跑已有 12 帧可以直接使用[测试包](../examples/dsc_chronon_frame/evidence/frame-vectors.tar.gz)。要从头计算参考值，需准备项目软件 C 模型和相应的驱动、原图及配置。为便于分别核对来源，软件 C 模型的源文件放在本机的 `model/`，不随 Git 分发。

## 参考结果来自哪些函数

| 位置 | 内容 |
| --- | --- |
| `model/dsc_codec.c` | 原版算法入口 `DSC_Encode()` 调用 `DSC_Algorithm()`。本次重算的参考值来自这条路径。 |
| `model/dsce_top.c` | `dsce_top_encode()` 是项目拆分后的切片编码入口，便于沿调用关系找到各模块的计算。 |
| `model/frame_top.c` | `dsce_fhd_frame_encode()` 通过回调安排输入缓冲、切片编码和分块输出。 |
| [周期精确 C++ 模型的框架](../examples/dsc_chronon_frame/framework/frame_model.hpp)及[模块实现](../examples/dsc_chronon_frame/models/) | C++ 框架逐拍调用模块函数，模块实现包括 19 份 C 源文件。该模型与项目软件 C 模型分开构建。 |

本地核对采用设计版本 `ed696616`。从头编译 34 个 C 文件后，使用原实验驱动重新编码 6 组共 12 帧。**12 份压缩文件和 12 份配置记录均与测试包逐字节一致。** 这次检查确认了参考输出可以用项目软件 C 模型重新生成，整帧 RTL 的逐拍结果见[总报告](REPORT_zh.md#3-整帧与模块结果)。

周期精确 C++ 模型在[模块函数](../examples/dsc_chronon_frame/include/pqr_bindings.h#L20-L34)中直接计算量化等级，编译和运行均无需链接项目软件 C 库。另有几个可选的单元测试程序通过[外部声明](../examples/dsc_chronon_frame/verification/project_qlevel_tables.h)读取参考值。编译这些程序需要自行提供对应的项目软件 C 头文件和库。

## 核对输入

以下命令仅供已持有相应源码的使用者校验文件。将 `DSC_SRC` 指向包含 `model/` 的外部目录，在仓库根目录运行。复核已有结果可跳过这一步。

```sh
export DSC_SRC="/path/to/project-c"
python3 examples/dsc_chronon_frame/tools/verify_project_c.py "$DSC_SRC"
```

程序按[实验清单](../examples/dsc_chronon_frame/results/source_manifest.json)校验 80 个文件（34 个 `.c`、40 个 `.h`、6 个 `.inc`）。如持有原始的 `DSC_model_20210623.zip` 或包含它的 DSC 1.2b 压缩包，可增加 `--vesa-zip "/path/to/DSC_model_20210623.zip"` 复核与原版逐字节相同的文件。核对工具不会解压或执行包内程序。

本版提供[校验工具](../examples/dsc_chronon_frame/tools/verify_project_c.py)和参考输出。视频电子标准协会（Video Electronics Standards Association，VESA）提供的原版 C 模型不含本项目的模块化代码和实验驱动。

## 公开再分发核查

**项目软件 C 模型的完整源码保留在本地。** 原项目根目录有 [MIT（Massachusetts Institute of Technology）许可](../examples/dsc_chronon_frame/DSC-SOURCE-LICENSE)，部分文件另有第三方声明。以下按原文件的文字分组，每个文件只计一次。

| 文件类别 | 数量 | 核对结果与处理 |
| --- | ---: | --- |
| Broadcom 明示有条件再分发 | 7 | 与 V1.63 原件相同。文件头允许以源码或二进制形式分发及修改。发布时须保留版权、条件和免责声明，二进制分发时须在相应材料中重现声明，未经许可不得以权利人或贡献者名义背书。 |
| Broadcom 向 VESA 提交的原始代码 | 16 | 包括 `dsc_codec.c`，与 V1.63 原件相同。文件头写明对 VESA 的授权，面向本项目发布者的许可范围需结合 VESA 协议确认。 |
| 明示从 V1.63 拆分的模块文件 | 30 | 仍含上述贡献声明。需核对对外分发修改版、拆分版的权限，以及项目新增代码的授权。 |
| 未见 Broadcom 标记 | 27 | 需按项目来源、作者和实际包含的内容核对。没有标记本身不能确定许可范围。 |

7 个明示有条件再分发的文件位于 `model/helpers/`，包括 `fifo.c/.h`、`hdr_dpx.c/.h`、`utl.c/.h` 和 `vdo.h`。上表只统计实验清单中的 80 个文件。另用的配置捕获驱动来自原版 `codec_main.c`，保留在本地单独核查。

### VESA 协议如何适用

[VESA 下载页](https://vesa.org/vesa-standards/)提供 DSC 标准、C 源码与配套材料。[登记页面](https://fs16.formsite.com/VESA/form714826558/secure_index.html)区分查阅资料和开发产品两条路径。DSC 1.2b 第 1.4.3 节规定标准和参考实现不一致时采用 C 模型的行为，第 1.5 节列出 V1.63（2021 年 6 月 23 日）及 Policy 200D。这说明了算法依据，公开分发代码还需查看许可。

- [VESA Policy 200D](https://vesa.org/wp-content/uploads/2017/03/VP200D.pdf) 第 5.2、7.3 和 8.1.3 节规定实施者取得许可的方式、软件标注及授权。第 8.1.3(a) 的贡献授权限定于制定标准。第 8.1.3(b)–(c) 说明纳入标准的软件通常适用 VESA 软件许可，并允许董事会批准例外。第 9 节规定政策变更不追溯适用。
- [VESA 实施者许可协议](https://vesa.org/wp-content/uploads/2024/05/Standards-Implementor-License-Agreement.pdf) 第 1(b) 节列出软件源码、二进制再分发条件和禁止背书要求。标准文本的使用、软件版权和专利许可分别处理。现有材料尚未确认本次取得源码时所接受的协议，以及这份协议对 V1.63 旧文件头和本项目拆分版的具体适用范围。
- 项目作者可授权其拥有权利的部分。对已有第三方代码，应继续查明相应许可。可对照 [MIT 条文](https://opensource.org/license/mit)、[BSD（Berkeley Software Distribution）三条款许可](https://opensource.org/license/bsd-3-clause)及[美国版权局对衍生作品的说明](https://www.copyright.gov/title17/92chap1.html#103)。

如需获取原版软件和了解适用条款，请联系 [VESA](https://vesa.org/about-vesa/contact-vesa/)。
