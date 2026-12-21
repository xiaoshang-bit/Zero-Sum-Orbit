# 概念引擎模块损伤回归

从工程根目录运行。下列探针使用本地 Core 对象文件，不会启动安装程序，也不依赖玩家档案。输出集中在 `build/modules_dev119`。

## 旋转、镜像、拆分与存档

先生成 Debug 对象，再用项目 Python 环境运行。

```powershell
.venv/Scripts/python.exe tools/build.py --target template_debug --jobs 6
.venv/Scripts/python.exe -B tests/dev119/splitprobe.py allchecks
```

检查直接移除模块时的位姿、速度、转动惯量、质量、合并碎片与读档一致性。这个探针没有施加弹丸冲量。输出摘要为 `splitprobe_allchecks.summary.json`。

## 连射耗时

```powershell
.venv/Scripts/python.exe tools/build.py --target template_release --jobs 6
.venv/Scripts/python.exe -B tests/dev119/bench/bench.py build final119
.venv/Scripts/python.exe -B tests/dev119/bench/bench.py suite final119 3
```

以相同的驱动分别链接两版 Release 核心。复测旧版需要另行编译 dev118，并将其完整的核心头文件与 Release 对象置于 `build/modules_dev119/bench/old/src/core`。再执行 `bench.py build dev118 --frozen` 和 `bench.py suite dev118 3`。两次测试应使用相同零件表、武器表和驱动。各组的总耗时包含 50 次实验室推进与相应的报告生成，未计入绘制。

## 旧存档

准备好上述旧版 Release 和新版 Debug 对象后，顺序执行 `tests/dev119/legacy/run.py old` 与 `tests/dev119/legacy/run.py new`。旧程序用接触能量生成三个带切口的完整模拟存档，新程序复核旧轮廓、再次损伤并存读，检查旧缺口未被填平。
