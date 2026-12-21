# 结构与观战回归

在项目根目录用 MSVC 完成 template_debug 构建，使用工程虚拟环境。请先把本目录的 cpp 与 py 文件复制到 build/truss_dev118。测试输出也写在这个目录。不要把测试目标连接进游戏。

```powershell
New-Item -ItemType Directory -Force -Path build/truss_dev118
Copy-Item tests/dev118/*.py, tests/dev118/*.cpp build/truss_dev118/
.venv/Scripts/python.exe build/truss_dev118/probe118.py rerun
.venv/Scripts/python.exe build/truss_dev118/probe118fusion.py
.venv/Scripts/python.exe build/truss_dev118/splitprobe.py rerun
.venv/Scripts/python.exe build/truss_dev118/engprobe.py rerun
.venv/Scripts/python.exe build/truss_dev118/watch.py rerun
```

还可单独执行 `.venv/Scripts/python.exe tests/dev118/blur.py`，逐像素对照红外模糊的标量基准和当前内核。

前四项依次检查命中前后的钢架姿态、概念引擎的几何与惯量、分裂后的存读档和二次裁切、实验室九组射击。最后一项是带窗口的本地性能对照，输出在 watch_rerun 目录，使用隔离的用户设置。标签带 fleet20 时每方扩至 10 艘。以 rel 开头的标签测试 dist/windows-truss-dev118 中的候选包，标签带 f3 时打开诊断。已有着色器缓存只用于加快启动，首次运行时间更长。正式计时前会预热三秒，初始的合成场景使用预设舰队、两艘船之间相距约 10 km，另有两个报废的燃料箱产生屏幕外碎片。
