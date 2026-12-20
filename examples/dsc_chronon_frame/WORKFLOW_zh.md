# 使用已保存的测试计划

[整帧模型与构建步骤](README.md#复现步骤) · [资源检查与综合分析](PPA_zh.md) · [测试数据](evidence/README.md)

## 复验第 7 条检查点

在仓库根目录执行 `python3 examples/dsc_chronon_frame/tools/verify_dsh_tail.py`，可以直接从记录复核尾字场景。重新仿真需要先按构建步骤设置 `DSC_SRC`，编译周期精确 C++ 模型并生成模块采样所需的程序。回到仓库根目录，设置本次运行的路径。

```sh
example="$PWD/examples/dsc_chronon_frame"
work="$example/work"
python3 "$example/tools/build_rtl.py" "$DSC_SRC" "$work/rtl-probes" --module-probes --jobs 2
```

```sh
tail_cases="$(mktemp -d "$work/tail-cases.XXXXXX")"
(
  set -e
  cd "$example/evidence"
  shasum -a 256 -c frame-vectors.tar.gz.sha256
  tar -xzf frame-vectors.tar.gz -C "$tail_cases"
  cd dsh-multi
  shasum -a 256 -c tail-vectors.tar.gz.sha256
  tar -xzf tail-vectors.tar.gz -C "$tail_cases"
)
```


### 用已批准的尾字计划重新仿真

使用[已保存的计划](evidence/dsh-multi/module-tests.json)及[端口目录](evidence/dsh-multi/catalog.json)。以下命令先校准周期精确 C++ 模型，再用不同图像与原 RTL 逐拍对照。使用新的输出目录，避免混入历史结果。

```sh
python3 "$example/tools/prepare_pipeline.py" --work "$work" \
  --source "$DSC_SRC" --inputs "$tail_cases" --baseline --saved-tail \
  --output "$work/tail-replay.json"
python3 "$example/tools/dsc_qualification.py" pipeline --config "$work/tail-replay.json"
```

查看[原实验数据](evidence/dsh-multi/results.json)。原实验用 3 帧校准，在另外 4 帧上比较 162,495 拍。两条检查点共八项检查通过。`--baseline` 读取原有综合结果，原设计在 250 MHz 下时序未达标，完整流程因此返回退出码 3。详见[退出码与结果](PPA_zh.md#运行顺序)。
