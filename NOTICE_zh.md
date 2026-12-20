# 源码、模型及第三方依赖

- Harness 的源码采用根目录的 [Apache 2.0 许可](LICENSE)。
- [受测 RTL](rtl/) 和[时钟约束](constraints/fhd60.sdc)采用原设计版本 `ed696616e62c885e3df1f42d1885cfb9f033bf37`，保留原始内容及 [MIT 版权与许可文本](rtl/LICENSE)。[版本清单](examples/dsc_chronon_frame/results/source_manifest.json)列出 22 个 RTL 输入及配套项目 C 的校验值。[时钟约束校验值](examples/dsc_chronon_frame/tools/ppa/constraint.sha256)单独保存。
- [周期精确 C++ 模型](examples/dsc_chronon_frame/framework/)和[模块实现](examples/dsc_chronon_frame/models/)随仓库提供。保留[原项目 MIT 许可](examples/dsc_chronon_frame/DSC-SOURCE-LICENSE)。
- 周期模型用[分段公式](examples/dsc_chronon_frame/include/pqr_bindings.h#L20-L34)计算量化等级。状态字段和数组维度与[硬件接口](rtl/dsce_types_pkg.sv#L59-L142)保持一致。[外部参考接口](examples/dsc_chronon_frame/verification/project_qlevel_tables.h)只声明符号，供另行提供项目软件 C 库的用户使用。

- [项目算法 C](docs/PROJECT_C_zh.md)的预期输出已包含在测试包中。完整的 `model/` 和用于生成参考值的驱动不随本版分发。部分源文件有 Broadcom 版权及 VESA 贡献声明，具体范围见[逐类核查](docs/PROJECT_C_zh.md#公开再分发核查)。
- 原实验使用 [FM-Agent](https://github.com/fmagent-project/FM-Agent) 生成模块规约和检查点。本版复核已保存的测试结果。
- 仿真工具 [Chronon](https://github.com/chronon-sim/chronon) 负责逐拍调度，见[固定提交](examples/dsc_chronon_frame/chronon-commit.txt)。本仓库的兼容补丁随附 [MPL 2.0 许可](examples/dsc_chronon_frame/CHRONON-PATCH-LICENSE)。
- 离线复核只需要 Python 3.11 或更高版本。重新仿真需另行安装 Slang、Verilator、CMake、编译器和构建依赖。
- 可选的 [UVM 模块测试](examples/fmagent_tri_module/NOTICE_zh.md)列出 gen-tb、HAVEN、rtl-coverage-agents、Accellera UVM 及相关源码的来源。第三方依赖在运行时另行准备。
