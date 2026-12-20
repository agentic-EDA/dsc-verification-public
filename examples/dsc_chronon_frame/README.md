# DSC 整帧周期精确 C++ 模型

**[受测 RTL](../../rtl/) · [周期精确 C++ 模型](framework/frame_model.hpp) · [模块逐拍调度](framework/chronon_units.hpp) · [帧级连接](models/frame_wiring/module.cpp) · [切片核连接](models/slice_wiring/module.cpp) · [各模块实现](models/)**

周期精确 C++ 模型按时钟周期模拟 DSC 编码器。脚本从 Slang AST 提取模块实例和连线，生成 C++ 框架和 YAML 配置。FM-Agent 调用 DeepSeek V4.1 Flash 生成[模块 C 函数](models/)的初版。整理后的模型共用一套[量化等级计算公式](include/pqr_bindings.h#L20-L34)，由 C++ 框架逐拍调用模块函数。验证先用项目软件 C 模型校准整帧编码结果，再用另一组输入与原 RTL 逐拍对照。

阅读源码可从 [`FrameModel::encode()`](framework/frame_model.hpp#L24-L40) 开始。帧顶层通过 [`FramePeripherals::advance()`](models/frame_wiring/module.cpp#L16) 处理输入、调度两个切片核并输出码流。每个切片核通过 [`Slice::tick()`](models/slice_wiring/module.cpp#L85) 更新内部状态。

## 链路架构

```mermaid
flowchart TB
    RTL["原始 DSC RTL"] -->|"Slang 编译并展开"| AST["Slang AST（JSON）"]

    AST -->|"结构和时序事实"| Script["框架生成脚本"]
    AST -->|"模块级 AST"| FM["FM-Agent（AST 版）<br/>调用 DeepSeek"]
    ProjectC["项目软件 C 模型"] --> FM
    Script --> YAML["YAML 连接配置<br/>实例、参数和端口连接"]
    Script --> CPP["C++ 模块架构<br/>端口、状态、时序和 C 接口"]
    CPP -->|"子 C 函数接口"| FM
    FM -->|"生成"| SubC["模块 C 函数（子 C）<br/>models/ 下的 19 份 C11 源文件"]
    CPP --> Build["编译并链接<br/>C++ 模块与子 C"]
    SubC --> Build
    Build --> Assembly["按配置创建实例<br/>并连接端口"]
    YAML --> Assembly
    Assembly --> Model["周期精确 C++ 模型<br/>逐拍推进整帧编码"]

    Test["共同测试输入<br/>配置、原始像素和握手时序"] --> Model
    Test --> RTLRun["Verilator 运行原 RTL"]
    RTL --> RTLRun
    ProjectC -->|"预期 PPS、码流和分块长度"| Functional["① 整帧功能对照"]
    Model -->|"实际整帧输出"| Functional
    Functional -->|"功能通过后"| Timing["② 逐拍对照并定位首个差异"]
    Model -->|"模型逐拍记录"| Timing
    RTLRun -->|"RTL 逐拍记录"| Timing

    classDef structure fill:#edf5ff,stroke:#4b74a3,color:#142e4c;
    classDef behavior fill:#f7f0ff,stroke:#7951a5,color:#37204c;
    classDef runtime fill:#ebf8f6,stroke:#387e70,color:#153c34;
    class RTL,AST,Script,YAML,CPP structure;
    class ProjectC,FM,SubC behavior;
    class Build,Assembly,Model,Test,RTLRun,Functional,Timing runtime;
```

| 环节 | 输入 | 输出与用途 |
| --- | --- | --- |
| 提取语义 AST | 固定版本的 DSC RTL | Slang 输出整帧和切片控制器的 AST。整帧包含 18 种模块、48 个实例。脚本另提取供 FM-Agent 使用的模块级 AST。 |
| 生成 C++ 模块架构和装配配置 | Slang AST 和 DSC 的 C++ 模板 | `frame.chronon.yaml` 描述实例、参数和连接。`bindings.hpp` 绑定 C++ 模块，`dsce_ctrl_abi.h` 定义切片控制器的 C 接口。`ast-bindings.json` 记录这些连接的 AST 来源。 |
| 生成模块 C 函数 | 项目算法 C、模块级 AST 和固定 C 接口 | FM-Agent 调用 DeepSeek V4.1 Flash 生成模块的 C 函数。 |
| 装配并执行 | YAML 配置、C++ 模块架构、模块 C 源码、测试输入 | 编译并链接源码，按 YAML 配置连接各模块，逐拍运行周期精确 C++ 模型。输出包括 PPS（图像参数集）、压缩码流、分块长度和逐拍信号记录。 |
| 验证模型 | 项目 C 的功能结果、Verilator 仿真的原 RTL | 先比较整帧编码结果，再把模型与原 RTL 的接口信号和选定内部状态逐拍对齐。 |

以切片控制器 `dsce_slice_ctrl` 为例，YAML 配置指定它与哪个切片核相连。控制器的 C++ 实现调用 C 函数 `dsce_ctrl_next()`，根据本拍输入和当前状态计算下一状态，并在上升沿提交。

整帧案例将每个硬件周期分为两个调度阶段。第一阶段读取切片核的当前状态，计算帧顶层的本拍输入输出。第二阶段计算并提交切片核和控制器的新状态。帧顶层、两个切片核和各自的控制器通过 8 组端口传递数据。其余子模块由生成的 C++ 绑定在对应阶段调用，例如同拍执行 PQR → Flatness → ICH。YAML 的 `delay: 1` 表示跨一个调度阶段。

## 实测结果

同一组编码配置和像素输入分别交给周期精确 C++ 模型、项目软件 C 模型和原 RTL。测试驱动在固定时刻让 PPS、码流和分块长度的接收端暂停，检查模型对背压的响应。

| 对照 | 检查内容 | 实测结果 |
| --- | --- | --- |
| 整帧功能 | 逐字节比较周期精确 C++ 模型与项目软件 C 模型的编码输出，逐项核对分块长度 | **12/12 帧通过**。1,536 个 PPS 字节、291,624 个码流字节和 2,304 个分块长度全部一致。 |
| RTL 逐拍 | Verilator 独立运行原 RTL。逐拍对照顶层握手、有效输出与两个切片核的选定内部状态 | **12/12 帧通过，共 594,097 拍**。14,035,036 个顶层信号值和 27,622,390 个切片核信号值全部一致。 |
| 并行调度 | 在相同输入下比较顺序模式与 4 个工作线程的自动调度 | **12 帧整帧输出和逐拍记录逐字节一致**。仿真程序共执行了 2,327 批并行调度。 |
| 延迟错误检测 | 分别让切片核到帧顶层的响应、控制器到切片核的状态反馈晚一个调度阶段 | **2/2 次检出**。两次均在本应收到信号的阶段报错。 |

12 帧分为六组配置，覆盖恒定码率（CBR）、可变码率（VBR）、两种原生色度采样和 1920 像素宽帧。48 个模块实例都在这批用例中有实际执行记录。

| 测试配置 | 图像尺寸 | 切片尺寸 | 帧数 | 每帧拍数 |
| --- | --- | --- | ---: | ---: |
| CBR | 384 × 48 | 96 × 24 | 3 | 40,396–40,414 |
| VBR | 384 × 48 | 96 × 24 | 3 | 41,542–41,565 |
| CBR，较短切片 | 384 × 48 | 96 × 12 | 3 | 36,692–36,741 |
| 原生 4:2:0 | 384 × 48 | 96 × 24 | 1 | 22,410 |
| 原生 4:2:2 | 384 × 48 | 96 × 24 | 1 | 25,101 |
| CBR，宽帧 | 1920 × 48 | 480 × 24 | 1 | 190,580 |

单帧计时包含启动进程、读取 YAML、仿真和写入逐拍记录。对原生 4:2:0 单帧，顺序与自动调度的中位耗时分别为 0.205 秒和 0.211 秒。对 1920 像素宽帧，分别为 1.722 秒和 1.780 秒。这两次测试衡量的是一帧内的调度。另一次实验让多帧同时运行，12 帧的总耗时从 74.64 秒降至 24.92 秒。详见[并行验证结果](../../docs/REPORT_zh.md#并行快在哪里)。

[验收统计与校验和](results/chronon-validation.json) · [DSC 验证总报告](../../docs/REPORT_zh.md)。

## DeepSeek 实际开销

FM-Agent 使用 DeepSeek V4.1 Flash 生成本案例的模块 C 源码。下表统计初始生成、迭代修复和整帧模型接口适配中的实际 API 请求。

| 请求数 | 输入 Token | 其中缓存命中 | 输出 Token | 合计 Token | 请求耗时累计 |
| ---: | ---: | ---: | ---: | ---: | ---: |
| **81** | 3,329,918 | 1,721,088 | 231,148 | **3,561,066** | **794 秒** |

请求耗时累计是各次 API 请求的时长之和，包含单独的一次切片控制器请求。整帧请求存在并行，从首个请求发起到最后一个完成实际经过 **430 秒**。

## 复现步骤

整帧实验可直接编译 `models/` 中的 19 份 C 源文件。

依赖 Python 3.11 或以上版本、PyYAML、Slang、CMake 3.25 或以上版本、Ninja、C++20 编译器、yaml-cpp 和 Verilator。仿真工具 Chronon 负责逐拍调度，使用 [`chronon-commit.txt`](chronon-commit.txt) 所列的版本。原实验使用 Slang 12.1、LLVM 21.1.8 和 Verilator 5.050。

先按[仓库首页](../../README.md#准备整帧复现输入)在仓库根目录设置 `DSC_SRC` 和 `DSC_CASES`，再进入本案例目录。`DSC_SRC` 指向包含 [`rtl/files.f`](../../rtl/files.f) 的仓库根目录，`DSC_CASES` 指向解包后包含 `cases.json`、输入和项目 C 预期输出的目录。以下 12 帧仿真复用 [`models/`](models/) 内的模块实现。

```sh
cd examples/dsc_chronon_frame
work="$PWD/work"
mkdir -p "$work"
git clone https://github.com/chronon-sim/chronon.git "$work/chronon"
git -C "$work/chronon" checkout --detach "$(cat chronon-commit.txt)"
if [ "$(uname -s)" = Darwin ]; then
  git -C "$work/chronon" apply "$PWD/chronon-libcxx.patch"
fi
```

测试向量由确定性像素模式和项目 C 输出组成。现有源码包保留本次实验的固定快照，抽取和编译脚本均按文件 SHA-256 核验。可用 `CC` 和 `CXX` 指定 LLVM 编译器。若 yaml-cpp 安装在自定义目录，可通过 `CMAKE_PREFIX_PATH` 提供其安装路径。在 macOS 使用 Homebrew LLVM 时，可将 `SDKROOT` 设为 `xcrun --sdk macosx --show-sdk-path` 的输出。

```sh
# 在案例目录执行。已有本地输入时也可修改三个路径。
work="$PWD/work"
dsc_src="$DSC_SRC"
chronon_src="$work/chronon"
cases="$DSC_CASES"

python3 tools/extract_framework.py "$dsc_src" "$work/ast" --slang /path/to/slang
cmake -S . -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCHRONON_SOURCE="$chronon_src" -DDSC_GENERATED="$work/ast/generated"
cmake --build "$work/build" --target dsc_frame_chronon --parallel 6
python3 tools/build_rtl.py "$dsc_src" "$work/rtl" --jobs 6
python3 tools/verify_frames.py "$work/build/dsc_frame_chronon" "$cases" "$work/validation" \
  --rtl "$work/rtl/Vdsce_frame_top" --jobs 4
```

DSC 输入源码的版本和文件校验和见 [source_manifest.json](results/source_manifest.json)。测试目录含 `cases.json`、配置和像素的十六进制文件，以及项目 C 的预期输出。验收脚本核对文件校验和与配置字，在与软件 C 模型的参考值一致后运行 Verilator。用 `--suite native420` 可先执行单帧。验证并行方式时，可在不同输出目录复跑。

```sh
python3 tools/generate_chronon.py "$work/ast/dsce_frame_top.json" \
  "$work/ast/dsce_slice_ctrl.json" "$work/auto" --policy auto --workers 4
python3 tools/verify_frames.py "$work/build/dsc_frame_chronon" "$cases" "$work/auto-validation" \
  --yaml "$work/auto/frame.chronon.yaml" --jobs 4
```

## 源码许可

[原项目根目录许可](DSC-SOURCE-LICENSE)为 MIT。项目 C 中的第三方声明详见[许可核查](../../docs/PROJECT_C_zh.md#公开再分发核查)。仿真工具的 macOS 兼容补丁遵循 [MPL 2.0](CHRONON-PATCH-LICENSE)。
