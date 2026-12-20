# 来源与依赖

本示例的适配器、运行入口和测试材料使用 Apache-2.0 许可。原设计和第三方代码保留各自的版权与许可。设计版本、模型来源与第三方工具版本见 [source-lock.json](source-lock.json)。

- [GROUP_INIT 用例](cases/dsc/dsce_slice_ctrl/group_init/)和[控制器端口封装](harness/cpp/slice_port_tb.sv)来自版本 `e4fa0bcda46533b8850cf89f5c5a7f81ecb8f59d`。
- 准备脚本从本仓库导入[控制器函数](../dsc_chronon_frame/models/controller/module.c)和[像素前端函数](../dsc_chronon_frame/models/frontend/module.c)。两者来自版本 `0eea2656cbe20d3448ce3725f095c7077153fe35`。控制器文件从 CRLF 换行改为 LF，状态转移逻辑保持不变。[输入清单](cases/source-inputs.json)按当前 LF 文件校验。
- 本次对照使用本仓库的[切片控制器 RTL](../../rtl/dsce_slice_ctrl.sv)和[像素前端 RTL](../../rtl/dsce_pixel_frontend.sv)，版本为 `ed696616`。详见[整帧源码清单](../dsc_chronon_frame/results/source_manifest.json)与 [MIT 许可](../../rtl/LICENSE)。另行保存的[早期在线实验](evidence/reproduction.json)使用的像素前端版本为 `cff07ba31056d00ea6cb898dbbeb4f68114a2fdc`。
原实验使用以下工具。离线核对读取已保存的测试轨迹，工具版本见[原实验依赖清单](source-lock.json)。

- [FM-Agent](https://github.com/fmagent-project/FM-Agent/tree/f56a4332b7aff1b3cc97bf3d40cf38b0fee6a566) 生成[模块规约和检查点](cases/specs/)。
- [gen-tb](https://github.com/gokeshenzhen/gen-tb-skill/tree/0cba0a657ae28f590a0aed4623675982294eafb2) 用于生成测试环境。本版提供[切片控制器模板](templates/controller/)。
- [HAVEN](https://github.com/mcc311/haven/tree/b2beffbdeb940cbc84637f3425eee4b0e2fbe142) 用于校验测试描述和生成序列，[rtl-coverage-agents](https://github.com/Henil-08/rtl-coverage-agents/tree/92e5d57396e2890fa481925d1a166e57a34483aa) 用于测试规划及覆盖分析。
- Accellera UVM 2020.3.2 与 Verilator 用于运行测试。
