# Zero-Sum-Orbit · 零和轨道

一款架空历史背景的 2D 太空飞行与战争模拟游戏

**2030 年，冷战从未结束。它随我们进入了轨道。**

在地球与月球之间，设计飞船、规划变轨、指挥舰队。两条轨道在地图上相交，飞船却可能相差几分钟才到达交点。为了完成一次交会，你还得匹配速度，并且留够返航的燃料。

[下载 Windows x64 版](https://github.com/xiaoshang-bit/Zero-Sum-Orbit/releases/latest) · [全部版本](https://github.com/xiaoshang-bit/Zero-Sum-Orbit/releases) · [报告问题](https://github.com/xiaoshang-bit/Zero-Sum-Orbit/issues)

![《零和轨道》dev122 实机主菜单，蓝色天际与随机天体背景](docs/media/menu.png?v=dev122)

[开始游戏](#开始游戏) · [飞船装配](#飞船装配) · [轨道交战](#轨道交战) · [零件图谱](docs/media/parts.md) · [English](#zero-sum-orbit)

## 开始游戏

1. 从最新发行版下载名称中包含 Windows-x64 的 ZIP 文件，完整解压到可写目录。
2. 运行 **零和轨道.exe**，保留同名 PCK、bin、原生 DLL 和诊断程序。
3. 按 F3 查看实时诊断信息。更新前请备份本体目录中的 Data 文件夹，里面保存着存档和飞船蓝图。

## 飞船装配

「曙光 II」近地训练艇由 23 个零件组成。你可以从左侧挑选零件，在中央网格拼装船体，再到右侧调整舱段的尺寸和材质。图中黄框圈出了乘员舱，右下方列出了各零件的用电需求。

![第二太阳主题下的飞船装配界面，左侧是燃料箱，中央为曙光 II，右侧显示乘员舱属性和设计需求](docs/media/assembly-dev122.png)

换上更大的燃料箱，先看看总质量和可用速度增量（Δv）变了多少。装好武器和散热板后，还可以在装甲实验室用当前飞船试射，观察哪些部位会先受损。

## 轨道交战

**两舰相距约 2 公里。** 这场 dev122 实机对战中，双方飞船都由 AI 操控。右侧雷达已经锁定敌舰，左侧「武器 / 目标」栏显示 1130 近防炮的余弹、最佳射距和炮管温度。橙色曳光弹扫过船身时，可以看到命中处的闪光。

![两舰近距离交火，左侧为近防炮和目标信息，右侧雷达显示锁定的敌舰](docs/media/fire-control-dev122.png)

### 动能杀伤器（KKV）离架

发射单元先把 KKV 弹出，等它完全离舱后，发动机才点火。下图中，两枚 KKV 正从舰体侧面向左加速。

![两枚 KKV 离开发射单元后点火，喷流朝向舰体一侧](docs/media/kkv-dev122.png)

### 近防炮交火 · 4.5 秒实录

留意船体左侧的长板。曳光弹从右侧扫过，命中处闪光，随后板件断裂，碎片和船体逐渐分开。

![连续交火实录，曳光弹掠过船身，受击的外侧板件断裂](docs/media/engagement-dev122.png)

近防炮既能向敌舰开火，也能拦截来袭的 KKV。连续射击会消耗弹药，炮管也会升温。敌舰还在射界内，来袭的 KKV 却越来越近。你会继续压制敌舰，还是转火拦截？

## 零件图谱

**[查看全部 106 种零件和参数](docs/media/parts.md)** · [燃料](docs/media/parts.md#燃料) · [发动机](docs/media/parts.md#发动机) · [电力](docs/media/parts.md#电力) · [组件](docs/media/parts.md#组件) · [热控](docs/media/parts.md#热控) · [武器](docs/media/parts.md#武器) · [通讯](docs/media/parts.md#通讯)

下图选出 12 种零件。模型分别缩放，默认尺寸标在名称下方。按图中编号可以查到完整型号、质量和游戏估价。

[![dev122 零件选览，包含球形储罐、化学与核热发动机、聚变引擎、桁架、乘员舱和武器等 12 种零件](docs/media/parts/overview.png)](docs/media/parts.md)

## Zero-Sum Orbit

**The Cold War never ended. It followed us into orbit.**

Zero-Sum Orbit is a top-down spaceflight and combat simulator set in an alternate 2030. Design a spacecraft one component at a time and command a fleet as rival powers vie for control of the space between Earth and the Moon.

Every design choice follows you into flight. Extra armor adds mass. A damaged radiator can leave you struggling to shed heat. Even a perfectly timed rendezvous can become a flyby if you run out of propellant before you match velocities.

[Ship assembly](#飞船装配) · [Combat footage](#轨道交战) · [Illustrated parts catalog (Chinese)](docs/media/parts.md)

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
