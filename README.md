# Zero-Sum-Orbit · 零和轨道

2D版本的架空历史模拟太空战争游戏

**2030 年，冷战从未结束。它随我们进入了轨道。**

在地球与月球之间，设计飞船、规划变轨、指挥舰队。两条轨道在地图上相交，飞船却可能相差几分钟才到达交点。为了完成一次交会，你还得匹配速度，并且留够返航的燃料。

[下载 Windows x64 版](https://github.com/xiaoshang-bit/Zero-Sum-Orbit/releases/latest) · [全部版本](https://github.com/xiaoshang-bit/Zero-Sum-Orbit/releases) · [报告问题](https://github.com/xiaoshang-bit/Zero-Sum-Orbit/issues)

![《零和轨道》dev122 实机主菜单，蓝色天际与随机天体背景](docs/media/menu.png?v=dev122)

## 开始游戏

1. 从最新发行版下载名称中包含 Windows-x64 的 ZIP 文件，完整解压到可写目录。
2. 运行 **零和轨道.exe**，保留同名 PCK、bin、原生 DLL 和诊断程序。
3. 按 F3 查看实时诊断信息。更新前请备份本体目录中的 Data 文件夹，里面保存着存档和飞船蓝图。

## Zero-Sum Orbit

**The Cold War never ended. It followed us into orbit.**

Zero-Sum Orbit is a top-down spaceflight and combat simulator set in an alternate 2030. Design a spacecraft one component at a time and command a fleet as rival powers vie for control of the space between Earth and the Moon.

Every design choice follows you into flight. Extra armor adds mass. A damaged radiator can leave you struggling to shed heat. Even a perfectly timed rendezvous can become a flyby if you run out of propellant before you match velocities.

![Earth as seen in the game](docs/media/earth.png)

## 从源码构建

使用 Windows x64、Visual Studio 2022 的 C++ 桌面开发工具和 Windows SDK、Python 3.12、Git LFS，以及 Godot 4.7.2 标准版。使用 Git 克隆以取得子模块和高清纹理。

~~~powershell
git lfs install
git clone --recurse-submodules https://github.com/xiaoshang-bit/Zero-Sum-Orbit.git
Set-Location Zero-Sum-Orbit
git lfs pull
python tools/setup.py --engine "C:\Godot\Godot_v4.7.2-stable_win64.exe"
.\.venv\Scripts\python.exe tools/build.py --target template_debug --jobs 4
.\.venv\Scripts\python.exe tools/run.py --headless --import-assets
.\.venv\Scripts\python.exe tools/run.py --headless --self-test --frames 5
.\.venv\Scripts\python.exe tools/run.py
~~~

将示例中的 Godot 路径换成自己的引擎文件。工程入口是 [project.godot](godot/project.godot)。源码包含 C++ 模拟核心、Godot 界面、数据、素材和原生测试。第三方依赖及字体沿用各自的许可，见对应目录。开发者本机的存档、测试日志和历史构建均不在仓库中。
