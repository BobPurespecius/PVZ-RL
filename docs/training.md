# 训练参数与测试

所有命令均在仓库根目录执行。初次使用请先完成[安装和资源配置](../README.md)。临时存档与个人游戏进度分开。若找不到资源，请检查选择的目录，尤其是游戏安装目录下是否还有一层游戏子目录。

## 白天六卡对局

在根目录运行 `.\Play-1-8.cmd` 或 `.\Play-1-9.cmd`。启动器会创建独立的 `.venv-demo` 环境，调用 [pvz_rl.demo](../pvz_rl/demo.py)。可在 PowerShell 中追加参数。

~~~powershell
.\Play-1-8.cmd --assets "D:\Games\Plants vs. Zombies" --speed 1
.\Play-1-9.cmd --seed 577009540 --speed 6
.\Play-1-8.cmd --headless
~~~

程序依次检查 `--assets`、`PVZ_ASSETS`、项目下的 `assets`和上次选择的目录。若仍未找到资源，程序会自动查找本机的游戏安装目录。手动选择的路径只保存在本机的 `.pvz-assets.txt`。命令行参数和环境变量指定的目录无效时，程序会提示修正路径。`--headless` 会逐帧生成画面并在终端输出结果，适合检查配置。更换种子会改变出怪和对局结果。

两关使用[落点评分网络](../weights/day-preference.txt)和各自的六卡参数。每次决策时，引擎根据阳光、冷却与各路威胁推演后续种植，搜索深度为 5，每层最多保留 7 个分支。按推演结果选择当前动作后，引擎推进 0.5 秒，再按更新后的局面重新规划。

[显示程序](../pvz_rl/day_view.py)与回放共用同一套绘制逻辑。引擎从本地游戏资源绘制植物图标，并同步输出棋盘画面、格子坐标、操作评分和冷却计时。右栏将实际种下的卡片排在首位，其余卡片按评分排列。红色空心格标出备选落点，实心格标出本次种植位置。默认每隔 12 个游戏时钟单位取一帧，三倍显示时对应每秒 25 帧。

## 训练与评测的资源目录

~~~text
游戏目录/
    main.pak
    properties/
        …原有文件
~~~

`--assets` 优先于环境变量 `PVZ_ASSETS`。两者都省略时读取仓库的 `assets` 目录。已验证 PC 版的上述文件布局，其他版本可能存在资源差异。

## 复现对局

单步 PPO 与混合策略可运行 1-2 至 5-9 中除各章第 5、10 关之外的 39 关。用 `--level` 指定关卡，`--mult` 取 1 至 5，`--seed` 取 0 至 4294967295。序列 PPO 使用屋顶 5-9 的专用卡组和三倍配置。

| 命令参数 | 默认关卡、倍率与种子 | 参考输出 |
| --- | --- | --- |
| `--policy hybrid` | 2-7，五倍，27122803 | 第 8 秒阳光菇由第 2 路改到第 4 路，排序网络干预 1 次，通关 |
| `--policy single` | 1-4，一倍，2077496863 | 初始回报 0.49048，最终回报 2.36904 |
| `--policy sequence` | 5-9，三倍，2930073436 | 初始回报 11.04680，最终回报 15.08016 |

`pvz_rl.play --watch` 会打开原生游戏窗口。混合策略先加速完成对局，再按该局的操作和时间回放。两种 PPO 在对局中实时推理。关闭窗口可中断播放。

## 训练和加载

单步 PPO 每轮 25 局，默认四路并行，最多 100 轮。序列 PPO 每轮对 12 个种子各采样两次，默认两路并行，最多 12 轮。默认使用 CPU。安装支持 CUDA 的 PyTorch 后可选 `--device cuda`。训练时可用 `--slots 1` 降低内存占用。改变并行数会改变单步采样时随机数的分配，也会影响训练轨迹。

~~~powershell
.\.venv\Scripts\python.exe -m pvz_rl.train single --rounds 1 --out runs/single
.\.venv\Scripts\python.exe -m pvz_rl.play --policy single --weights runs/single/single-001.pt
.\.venv\Scripts\python.exe -m pvz_rl.train sequence --rounds 1 --out runs/roof
.\.venv\Scripts\python.exe -m pvz_rl.play --policy sequence --weights runs/roof/sequence-001.npz
~~~

`--out` 应指向新目录。单步初始权重含策略和价值网络，序列初始权重为 389 维输入的评分网络。两者分别从各自实验的第 0 轮启动。每轮保存推理权重、种子、平均回报、胜局数和 KL。导出的权重供评价使用，未保存优化器状态。

## 测试

安装训练依赖后可运行 10 项离线测试。另有 4 项原生测试，覆盖两关六卡演示、全关混合策略及两种 PPO。要运行全部测试，先设置好 `PVZ_ASSETS`，再运行下方后两条命令。

~~~powershell
.\.venv\Scripts\python.exe -m unittest discover -s tests -v
$env:PVZ_TEST_NATIVE = "1"
.\.venv\Scripts\python.exe -m unittest discover -s tests -v
~~~

[单步测试](../results/single.csv)对比同一批 100 局的第 0 轮与第 100 轮模型，[序列测试](../results/sequence.csv)在相同的 16 个独立种子上对比第 0 轮与第 12 轮模型。两种实验的关卡和奖励定义不同，平均回报应在各自实验内比较。[全关测试](../results/hybrid.csv)中五倍出怪的 780 局同时记录了纯规则和混合策略的结果。
