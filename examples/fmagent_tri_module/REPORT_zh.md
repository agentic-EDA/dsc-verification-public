# DSC 模块单元测试报告

**同一批激励通过 UVM 和 C++ 直接驱动原 RTL，两个模块的输出逐项一致。** 已有 UVM 的团队可用 sequence、monitor 和 DPI-C 复用模块参考函数。需要快速复查某一拍或某一组像素时，可以直接运行 C++ 驱动。两种方式都使用 Verilator，比较的是驱动、采样和检查结果。

## 两种驱动的实测结果

| 模块 | 同一输入上的比较 | 差异 | 规约 CK | 常规通过 | 常规目标命中 |
| --- | --- | ---: | ---: | ---: | ---: |
| 切片控制器 | 2,290 拍，每拍比较状态、组位置、行号和样本序号 | 0 拍 | 47 | 45 | 48 / 48 |
| 像素前端 | 687 组，每组比较四路 32 位输出 | 0 组 | 45 | 45 | 54 / 54 |

两次从源码编译并运行 UVM 的结果一致。第一次从新生成的输入启动直接驱动，第二次从干净检出的仓库读取已存输入，重新编译运行两个模块，并与再次运行的 UVM 结果核对。两次的逐条 CK 对应表和汇总结果完全相同。两模块 UVM 告警、错误和致命错误均为 0。

**常规测试执行 90 条 CK，全部通过。** 其中 73 条行为 CK 细分成 85 个目标，另外 5 项检查事件响应，12 项检查接口与采样，共 102 项。两种驱动直接比较主序列的全部输出。接口和事件检查单独核对仿真日志、波形或原生覆盖记录。这里的目标命中率仅衡量本组场景，整帧功能与 RTL 代码覆盖率另计。

控制器另外 2 条专项 CK 在本次对照中跳过。`FAULT-DEFAULT` 需要强制进入未用状态。`API-MONITOR-HOLD` 还要求证明监视器能识别错误的状态跳转。常规测试检查了实际等待期间的状态保持，并通过公开端口测试复位和 `fault` 响应。像素前端包含 640 组固定种子的随机输入、40 组定向输入和 7 组端口算术边界输入。定向输入中，每个通道独立驱动 1、0x5555、0x8000、0xFFFF，覆盖低值、交替位、高位和全 1。

[逐条 CK、规约行号、目标和次数](evidence/ports/ck-map.csv) · [两种驱动对照](evidence/ports/comparison.json) · [仿真验收](evidence/ports/reproduction.json) · [控制器轨迹](evidence/ports/dsce_slice_ctrl.json.gz) · [像素轨迹](evidence/ports/dsce_pixel_frontend.json.gz)

## 和整帧验证的关系

整帧测试把同一幅图像和编码配置交给项目软件 C 模型和周期精确 C++ 模型，核对编码参数、压缩码流和分块长度。校准通过后固定周期精确 C++ 模型，再与 RTL 对照另外 12 帧的 440,225 拍。模块测试能直接设置等待条件和像素值，适合定位某次状态转换或单个通道的偏差。模块 UVM 环境通过 DPI-C 调用周期精确 C++ 模型中的模块函数，无需启动整帧调度器。[整帧与模块总报告](../../docs/REPORT_zh.md#3-整帧与模块结果)

| 两批规约对应的模块 | Kimi 生成 / 触发 / 通过 | M4 生成 / 触发 / 通过 | UVM 规约列出 / 常规执行 / 通过 |
| --- | --- | --- | --- |
| 切片控制器 | 10 / 9 / 9 | 26 / 18 / 18 | 47 / 45 / 45 |
| 像素前端 | 6 / 3 / 3 | 12 / 4 / 4 | 45 / 45 / 45 |

[模型对照实验](../dsc_chronon_frame/evidence/m4_comparison/checkpoint-results.csv)与本示例使用不同批次的 FM-Agent 规约。两个模块共 54 条模型实验记录与本示例 92 条之间，仅 `PREDICT-GATE` 的完整 ID 相同。要比较其他 CK，需要逐条核对触发条件、观测信号和预期结果。这几列的数量不能相加计算总体覆盖率。

## 测试如何运行

```mermaid
flowchart TD
  F[FM-Agent 规格 FG → FC → CK] --> B[审阅后的模块执行契约]
  R[固定 RTL 及端口展开] --> B
  B --> G[gen-tb 骨架与 UVM 模板]
  B --> H[HAVEN DSL 与 sequence]
  G --> U[Verilator 运行 UVM 和 RTL]
  H --> U
  M["周期精确 C++ 模型中的模块函数"] --> D[DPI 参考适配器]
  D --> U
  U --> C[比较结果、功能覆盖、轨迹]
  C --> A[rtl-cov / DSH 缺口分析]
  A --> H
```

FM-Agent 输出带 FG、FC、CK 编号的模块规约。项目适配代码将已审阅的 CK 绑定到具体输入条件和检查规则。gen-tb 提供 UVM 骨架，模块模板负责实际驱动、采样和 DPI 接口。HAVEN 将选定场景转换为 sequence。在线实验由 rtl-coverage-agents 和 DSH 分析遗漏并从已定义的场景中选择补测。本次复跑使用相同的规约和固定场景，无需在线模型。

两条路线均使用[本仓库的 RTL](../../rtl/)（`ed696616`）。控制器调用 [dsce_ctrl_next()](../dsc_chronon_frame/models/controller/module.c)，像素前端调用 [dsce_pixel_frontend_subc()](../dsc_chronon_frame/models/frontend/module.c)。[输入清单](cases/source-inputs.json) · [软件依赖和版本](source-lock.json) · [来源说明](NOTICE_zh.md)

## 观测与比较

控制器每拍通过公开输入推进状态，下降沿驱动，随后上升沿加 1 ns 采样。DPI 适配器保存独立参考状态，处理同步低有效复位和寄存器掩码，再调用 `dsce_ctrl_next()`。monitor 比较 `phase`、`group_base`、`row`、`sample_index`，CK 对每个触发的时钟沿执行判定。要求连续等待的覆盖目标按命中持续时间累计，结果检查从第一次触发就开始。

像素前端是组合逻辑，UVM 的 sample clock 只安排事务。DUT 输入稳定后采集四路 32 位输出，DPI 调用 `dsce_pixel_frontend_subc()`，完整比较四路值。负数以无符号 32 位二进制模式记录，避免 JSON 输出的有符号歧义。独立整数公式和重放再核对比较结果。

## 控制器何时等待预测数据

`FG-GROUP-ROW → FC-PREDICT-SAMPLES → CK-PREDICT-GATE` 对应 RTL 的 `GROUP_INIT` 分支及 `dsce_ctrl_next()` 的同名状态分支。复位释放且 `fault` 为低时，先读取上升沿之前的行号和 `prediction_valid`，再检查上升沿之后的状态和样本序号。四种情况下组位置和行号都应保持不变。

| 沿前条件 | 沿后预期 | 两种驱动各自命中次数 |
| --- | --- | ---: |
| row=0，prediction_valid=0 | 进入 PREDICT，sample_index=0 | 55 |
| row=0，prediction_valid=1 | 进入 PREDICT，sample_index=0 | 22 |
| row>0，prediction_valid=0 | 保持 GROUP_INIT 和 sample_index | 104 |
| row>0，prediction_valid=1 | 进入 PREDICT，sample_index=0 | 107 |

四种情况共触发 288 次，计为一条通过的 CK。后续行等待的 104 拍尤其重要，若只测预测数据及时到达的情况，就无法检查等待期间是否误推进了状态。[原始 CK](cases/specs/dsce_slice_ctrl_spec.md#predict-gate-at-group-init) · [执行规则](src/fmagent_verif/controller_checks.py#L37-L41) · [整帧路线的控制器单测](../dsc_chronon_frame/cases/group-init/README.md)

## 扩展到其他模块

建议先从 `dsce_band_input` 开始。两个缓冲区都满时，若下游此拍释放其中一个，上游何时才能写入？[已有六个单测](../dsc_chronon_frame/evidence/bank-release/manifest.json)提供输入、独立软件队列的预期值和两路仿真记录。可以让 UVM 施加同一批输入，分别检查释放当拍和下一拍的 `in_ready`、接收动作及数据顺序。

扩展时先从[模块清单](../dsc_chronon_frame/evidence/m4_comparison/modules.csv)和[原始实验的 CK 结果](../dsc_chronon_frame/evidence/m4_comparison/checkpoint-results.csv)确定来源，使用对应规约的完整 CK 编号、触发条件与预期结果。能在端口控制和观察的行为适合模块单测。依赖多模块协作或完整码流的行为保留在整帧测试中。需要内部观测的项目单列。每条 CK 分别记录使用的激励、采样时刻、实际命中次数和判定，便于逐项对照。

## 早期在线覆盖反馈实验

下面保留原实验数据。控制器使用同版 RTL 并计入 2 项专项检查。像素前端当时使用 `cff07ba3`，每通道仅单独测试全 1。上文统一到 `ed696616`，增加 12 组单通道采样。因此两个批次的分母和样本数分别记录。

| 模块 | 原生 CK | 目标数 | 覆盖进展 | 最终样本 | 比较结果 |
| --- | ---: | ---: | --- | ---: | --- |
| 控制器 | 47 | 50 | 52% → 98% → 100% | 2,290 拍 | 零差异，CK 通过 |
| 像素前端 | 45 | 54 | 5.5556% → 100% | 675 组 | 四路零差异，CK 通过 |

控制器目标包括 40 个周期覆盖目标、4 个事件探针、6 个验证接口目标。像素前端包括 45 个行为覆盖目标、7 个验证接口目标、2 个组合事件探针。一个 CK 可以拆成多个覆盖目标，100% 的分母为表中目标数。

像素前端原先用功能 Cmodel `dsce_pixel_frontend_sample()` 的回归限于其接受域。本表使用周期精确 C++ 模型实际调用的 `dsce_pixel_frontend_subc()`，纳入原先排除的 BPC-NON16-NO-SAT、BIAS-DOUBLE、BIAS-BOUNDARY、BPC15-SELECT、NEG-CODED。新增场景验证 8/9/15 位深和 16 位端口边界下的算术行为，系统编码配置仍按设计约束另行验收。BIAS-DOUBLE 同时检查 8、9 位深各自的偏置和二者倍增关系。

当时还另行运行了修改过的 RTL 来检查测试能否发现偏差。控制器提前结束 LOAD 等待被 LINE-WAIT 检出。像素前端通道反接被 ONE-HOT-LANE 检出，去掉 16 位上限饱和被 BPC16-UPPER-SAT 检出。结果保存在 [控制器故障证据](evidence/controller-mutants.json)和[前端故障证据](evidence/frontend-mutants.json)。

## 早期在线实验 Token 记录

记录来自历史 `status / step_end / usage` 事件。整理没有重跑规格生成或在线覆盖反馈。缓存读取计入 totalTokens，缓存写入均为 0。

| 运行及环节 | 非缓存输入 | 输出 | 缓存读取 | 总 Token |
| --- | ---: | ---: | ---: | ---: |
| 控制器 FM-Agent 上下文 | 22,313 | 4,608 | 128,768 | 155,689 |
| 控制器 FM-Agent 规格 | 21,906 | 30,320 | 508,416 | 560,642 |
| 控制器早期单 CK 闭环 | 5,882 | 5,511 | 16,896 | 28,289 |
| 控制器正式闭环，规划与反馈 3 次 | 43,228 | 13,694 | 17,792 | 74,714 |
| 控制器正式闭环，场景选择 2 次 | 89,878 | 16,897 | 11,264 | 118,039 |
| 控制器上述记录小计 | 183,207 | 71,030 | 683,136 | **937,373** |
| 前端正式闭环，3 次 DSH 调用 | 69,095 | 11,414 | 17,280 | **97,789** |

前端规格生成的费用未计入该前端闭环行。复用控制器规格的多个验证批次只在表中列一次规格费用。usage 原始事件及其汇总见 [控制器记录](evidence/dsce_slice_ctrl/usage-events.json)、[规格用量](evidence/controller-generation-usage.json)、[前端记录](evidence/dsce_pixel_frontend/usage-events.json)。在线实验的总 Token 包含工具调用过程累计的上下文输入，不能直接当作价格。

## 复核方法

本次使用 Python 3.12、Verilator 5.052 和 Accellera UVM 2020.3.2。验收脚本核对输入、日志、原生覆盖数据、事件检查及接口结果。临时副本中的缺失文件或数字改动在 [14 次复核测试](evidence/ports/negative.json)中均被识别。测试仅改变结果文件的副本。

[运行说明](README_zh.md)给出两种驱动的离线复算命令。实测数据来自 Verilator。[在线实验记录](evidence/reproduction.json)另行保存。
