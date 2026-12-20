# DSC 验证的模型配置

同一工程可以为生成模块函数、生成 CK、编写和修订测试、独立复核分别指定模型。保存的实验记录以实际模型和推理档位为准。

| 环节 | 实验所用模型 |
| --- | --- |
| 从项目 C 和 Slang AST 生成模块函数 | DeepSeek V4.1 Flash |
| FM-Agent 生成模块规约和 CK | DeepSeek V4.1 Flash、Kimi K3.1 Pro（Low）与 MiniMax M4（Max）分别运行 |
| 编写测试计划和根据反馈修订 | Kimi Code（High）或 MiniMax M4（Max） |
| 独立复核 | DeepSeek V4.1 Flash（High）。模型替换实验另用 MiniMax M4（`xhigh`）重放送审内容 |
| 自然语言执行入口 | DeepSeek Harness（DSH）。同一验证执行器也可由本地 Python 启动 |

仿真复跑使用已有的模块函数和测试计划。原实验所用模型的推理档位、用量和耗时见[模型对照](examples/dsc_chronon_frame/M4_REPORT_zh.md)。

## DeepSeek 模型名称与实验记录

新请求统一使用 `deepseek-flash`。根据 [DeepSeek 官方更新日志](https://api-docs.deepseek.com/zh-cn/updates/)，2026 年 9 月 10 日起，旧标识 `deepseek-v4-flash` 也会转到 DeepSeek V4.1 Flash。12 月 14 日该服务升级到 1214 版，调用标识保持不变。

以 [DSH 五批审计](examples/dsc_chronon_frame/evidence/dsh-multi/results.json)为例，12 月 16 日的 [`roles.review.name`](examples/dsc_chronon_frame/evidence/dsh-multi/results.json#L41-L44) 记录请求使用的旧标识，五次响应中的 `model` 都是 `deepseek-flash`。本版保留汇总数据中的模型标识和用量。文档按模型系列标注，具体版本以运行日期和官方更新记录为准。
