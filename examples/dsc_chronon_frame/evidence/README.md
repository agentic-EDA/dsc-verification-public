# DSC 实测数据

[验证总报告](../../../docs/REPORT_zh.md) · [运行说明](../WORKFLOW_zh.md)

| 文件 | 内容 |
|---|---|
| [在线验收结果](dsh-multi/results.json) | 21 条新检查点和 1 条往期回归项的审计意见、实测结果、暂缓原因与用量。 |
| [DSH 尾字实验计划](dsh-multi/module-tests.json) | [8 帧补充输入](dsh-multi/tail-vectors.tar.gz)、[SHA-256](dsh-multi/tail-vectors.tar.gz.sha256)、[六个端口的逐拍记录](dsh-multi/observations.json.gz)和[固定计划复跑步骤](../WORKFLOW_zh.md#用已批准的尾字计划重新仿真) |
| [时序与 PPA](ppa/fixed/baseline.json) | [整帧关键路径](ppa/fixed/dsce_frame_top/critical.rpt)、[状态位追踪](ppa/fixed/dsce_top/work_q.json)、[耗时与内存](ppa/measurement.json)及[复算步骤](../PPA_zh.md) |
| [standalone-rebuild.json](standalone-rebuild.json) | 独立重建和 12 帧双重对照的验收记录 |
| [supplementary-observations.json](supplementary-observations.json) | 输入缓冲逐拍记录、48 个随机用例的比较结果、整帧回归摘要和 DSH 会话用量 |
| [summary.json](summary.json) | 整帧结果、模型用量、覆盖率、并发耗时和 DSH 复测结果 |
| [ck-by-module.csv](ck-by-module.csv) | 18 个模块按模型分别统计的原始检查点结果 |
| [rewrite-observations.json](rewrite-observations.json) | 两版 25 条检查所需的条件、实际触发次数和与预期不符的次数 |
| [m4_comparison/](m4_comparison/) | 两项 M4 替换实验及逐次调用的用量和耗时 |
| [m4-audit-width-followup.json](m4-audit-width-followup.json) | 独立复核、最终测试方案及超长位宽的专项复查 |
| [bank-release/](bank-release/) | 输入缓冲 6 个用例的激励、软件预期及两个后端的仿真记录 |
| [rtl-lint.json](rtl-lint.json) | 逐条 Verilator 诊断、行号和复跑参数 |
| [frame-vectors.tar.gz](frame-vectors.tar.gz) | 12 帧合成输入与项目 C 参考输出，附 [SHA-256](frame-vectors.tar.gz.sha256) |
| [dsc-architecture.mmd](dsc-architecture.mmd) | 报告架构图的 Mermaid 源文件 |

从案例目录运行 `python3 tools/score_recorded_ck.py` 可直接复算两版检查的结果。它读取已记录的测量次数，使用与仿真执行器相同的计分函数。原始 CK 与修订后的检查分开统计，整帧次数与 CK 条数也分别计数。JSON 中的来源校验和对应实验归档中的输入或原始汇总文件。

运行 `python3 tools/verify_bank_release.py` 可检查输入缓冲案例所用文件的校验和，并按最终方案复算 6 个用例的实际触发和判定。运行 `python3 tools/verify_m4_comparison.py` 可复算模型对照表。
