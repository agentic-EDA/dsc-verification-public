# DSC MiniMax M4 实验数据与复核方法

[中文分析报告](../../M4_REPORT_zh.md) · [运行方法](../../../../README.md#离线核对实测结果)

在仓库根目录运行以下命令。脚本仅使用 Python 标准库，核对文件 SHA-256，重算复核意见、逐模块 CK 验收、固定 CK 对照和模型用量，并核对已判定通过的 CK 是否有相应的测试观测记录。

```sh
python3 examples/dsc_chronon_frame/tools/verify_m4_comparison.py
```

## M4（xhigh）替代 DeepSeek Flash High 独立复核

| 文件 | 内容 |
| --- | --- |
| [review-packets.csv](review-packets.csv) | 176 份送审记录的编号、提示词和请求的 SHA-256 校验值。 |
| [review-decisions.csv](review-decisions.csv) | 按请求内条目记录两种模型的复核意见。相同 CK 可有不同版本。 |
| [previous-simulation.csv](previous-simulation.csv) | 与已有通过结果匹配的检查版本及 M4 意见。 |
| [m4-review-requests.csv](m4-review-requests.csv)、[flash-review-requests.csv](flash-review-requests.csv) | API 尝试、耗时和可取得的 Token。M4 的 `comparison` 为主实验，另列接入测试和连通性检查。 |
| [review-summary.json](review-summary.json) | 请求、草稿意见、仿真版本配对与用量汇总。 |

按 `packet` 连接请求与意见。以 `kind != model_patch` 选出 CK 草稿。仅在 Flash 与 M4 的意见均存在时进行成对统计，`MATCHES` 表示认可测试覆盖了所述要求。缺少旧模型意见的草稿保留在全量记录中。

## M4（Max）替代 Kimi 编写与修订

| 文件 | 内容 |
| --- | --- |
| [generation-inputs.json](generation-inputs.json) | 18 个模块的生成请求差异字段和输入摘要。下层模块会取得各自上游生成的规约。 |
| [checkpoint-results.csv](checkpoint-results.csv)、[observations.csv](observations.csv) | 以 `arm, checkpoint_id` 连接 CK 结论与触发、缺失观测、违例记录。 |
| [modules.csv](modules.csv) | 18 个模块的数量对照。 |
| [fixed-checkpoint-results.csv](fixed-checkpoint-results.csv)、[fixed-checkpoint-prompts.csv](fixed-checkpoint-prompts.csv) | 18 条同题 CK 的逐条结果与各模块一致的首轮提示词 SHA-256。 |
| [api-requests.csv](api-requests.csv)、[generation-summary.json](generation-summary.json) | 按实验、阶段与模型角色记录调用用量、耗时和反馈。 |
| [measured-cases.json](measured-cases.json) | 共用整帧基线及输入缓冲、码率控制例子的实测摘要。 |

`heldout_hit` 表示未参与修订的测试输入满足了检查前提。`pass` 以原始 CK 为统计单位，`original_pass`、`revision_pass` 分别记按原要求和仅按修订要求通过。`L1_candidate` 与 `L2_candidate` 是候选层级标签。具体功能条件计数来自通用测试中验收通过的去重条目，可在 JSON 中查看。

Token 空白表示该次 API 无用量回报。推理 Token 属于输出 Token。请求用时之和包含并发请求重叠的时段。报告中的阶段用时来自运行时间跨度。

[SHA256SUMS](SHA256SUMS) 用于核验结果文件，[source-digests.json](source-digests.json) 记录原实验的文件摘要。请求统计和提示词校验值只用于核对实验条件，不含完整请求。
