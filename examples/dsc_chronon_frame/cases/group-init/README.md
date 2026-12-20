# DSC 切片控制器的 GROUP_INIT 状态

| 对象 | 对应位置 |
|---|---|
| RTL 模块与状态 | `dsce_slice_ctrl` 的 `GROUP_INIT` |
| 周期精确 C++ 模型 | `dsce_ctrl_next()` 中的 `case DSC_PHASE_GROUP_INIT` |
| FM-Agent 检查点 | Kimi 生成的 `FG-GROUP-ROW → FC-PREDICT-SAMPLES → CK-PREDICT-GATE` |
| 可执行检查 | 在第二层验证中同时观察 RTL 和周期精确 C++ 模型。用相同的 `row`、`prediction_valid` 条件检查时钟沿后的 `phase`、`sample_index` |

## 同一个状态在两份代码中的位置

实验用 RTL 的 `dsce_slice_ctrl.sv` 第 39–42 行，位于 `always_ff @(posedge clk)` 内。

```systemverilog
GROUP_INIT: if (row == 0 || prediction_valid) begin
    sample_index <= 0;
    phase <= PREDICT;
end
```

周期精确 C++ 模型调用 `models/controller/module.c` 中的 `dsce_ctrl_next()`。该函数先执行 `*next = *current;`，然后在第 27–32 行处理该状态。

```c
case DSC_PHASE_GROUP_INIT:
    if (current->row == 0 || in->prediction_valid) {
        next->sample_index = 0;
        next->phase = DSC_PHASE_PREDICT;
    }
    break;
```

条件成立时，两边都在下一次状态更新进入 `PREDICT`，并把样本索引清零。条件不成立时，RTL 保持寄存器，模型保留预先复制的当前状态。控制器的 `ControllerUnit::tick()` 调用这个 C 函数，再提交 `next`。这里按模块共用一个下一状态函数，`GROUP_INIT` 对应该函数中的一个分支。

在固定源码树中可查看 `rtl/dsce_slice_ctrl.sv`。 [源码版本和校验和](../../results/source_manifest.json) · [模型 C 函数](../../models/controller/module.c#L3-L41) · [C++ 调用入口](../../framework/chronon_units.hpp#L135-L156)

## CK 对应的验证条件

FM-Agent 规约的完整 ID 是 `dsce_slice_ctrl:GROUP-ROW:PREDICT-SAMPLES:PREDICT-GATE`。该规约的功能点引用 RTL 第 39–46 行。实际执行时，`PREDICT-GATE` 分配给第 39–42 行的 `GROUP_INIT` 转移，另一条 `LAST-SAMPLE` 才检查后续 `PREDICT` 中的样本推进。

`PREDICT-GATE` 的意思是分别在第 0 行和后续行改变 `prediction_valid`，检查控制器何时进入 `PREDICT` 并清零索引。执行器在复位释放、无故障、当前状态为 `GROUP_INIT` 时采样，按行号和 `prediction_valid` 分四种情况，在时钟沿之后检查两路的状态和样本索引。

[切片控制器规约](../../../fmagent_tri_module/cases/specs/dsce_slice_ctrl_spec.md#predict-gate-at-group-init) · [逐拍检查实现](../../../fmagent_tri_module/src/fmagent_verif/controller_checks.py)

## 一次模块仿真的实测记录

下表是 `420` 定向用例中四种情况各自的首次命中。实测用相同的输入分别运行周期精确 C++ 模型和原 RTL。

| 拍号 | 行号 `row`（从 0 开始） | `prediction_valid` | 沿前 `sample_index` | 时钟沿后 RTL 与周期精确 C++ 模型的共同结果 |
|---:|---:|---:|---:|---|
| 9 | 0 | 0 | 0 | `PREDICT`，索引为 0 |
| 21 | 0 | 1 | 2 | `PREDICT`，索引清为 0 |
| 51 | 1 | 0 | 2 | 保持 `GROUP_INIT`，索引仍为 2 |
| 54 | 1 | 1 | 2 | 进入 `PREDICT`，索引清为 0 |

该用例共比较 109 个时钟沿，控制器的状态和计数记录一致。四种条件在此用例中共触发 18 次，均满足 CK。第 51 拍与第 54 拍展示了同一行上的等待和放行，适合并排检查 RTL 和模型函数。

实测摘要记录了四种条件的触发次数、首次命中的输入、两路状态及判定，也保留了输入与逐拍记录的 SHA-256。 [实测摘要](observations.json)
