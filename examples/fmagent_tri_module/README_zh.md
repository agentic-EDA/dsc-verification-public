# 两种模块测试方式的结果对照

[对照报告](REPORT_zh.md) · [模块规约](cases/specs/) · [采样结果](evidence/ports/)

## 运行模块测试

本版本提供切片控制器和像素前端两组实验的离线复核。在仓库根目录执行以下命令，程序读取两种驱动记录的采样值，并按原检查条件逐条比较。无需重新生成测试环境或调用模型。

```sh
python3 examples/fmagent_tri_module/scripts/compare_routes.py
```

该命令复核保存的轨迹，不重新编译硬件。原实验使用的环境生成与在线审阅工具由实验方维护。
