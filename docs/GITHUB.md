# 零和轨道的版本发布

游戏源码位于 main，高清纹理使用 Git LFS。Windows 下载包发布在 [Releases](https://github.com/xiaoshang-bit/Zero-Sum-Orbit/releases)。发布时只收录五个运行文件、许可证和可选的 D3D11 启动脚本。用户存档、蓝图、诊断日志、个人设置、缓存和本地交付记录留在开发电脑上。

## 自动同步范围

维护者的主工作区在本体安装成功、源码包及 Windows 包通过验证后自动同步一次。保存文件、切换分支、调试和打开旧包都不会触发发布。其他克隆默认不开启自动同步。

每次更新需要使用唯一的版本号。开发包标签取自工程版本，例如工程版本 `0.65-CXX-zero-sum-orbit-dev81` 对应打包标签 `zero-sum-orbit-dev81`。同一版本重复执行会校验已有发布，发布过的版本不会被覆盖。

## 维护者检查

在配置完整的发布工作区运行以下命令。第一条执行只读远端检查并准备公开下载包，第二条在上次推送或网络上传中断时重试。

~~~powershell
.\.venv\Scripts\python.exe tools/github_sync.py --check
.\.venv\Scripts\python.exe tools/github_sync.py
~~~

脚本核对目标仓库、分支、源码、正式本体和下载包，检查公开范围及本机路径，按正常快进方式推送。云端插入了其他提交时需先合并。Windows ZIP 上传到草稿，大小和 SHA-256 通过检查后才会公开。成功时控制台显示 `GITHUB_SYNC_VERIFIED` 和对应提交。

维护者可在本机用 `git config --local zerosum.autosync false` 暂停自动同步。GitHub 登录信息由本机 GitHub CLI 管理，仓库中不保存访问令牌。
