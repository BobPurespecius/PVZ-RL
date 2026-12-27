# PvZ RL

本项目在《植物大战僵尸》中实现了两种近端策略优化（PPO）方法，分别是**基于原子动作的 PPO**（以下简称“单步策略”）和**基于可中断宏动作的 PPO**（以下简称“序列策略”）。

以两次相互配合的种植为例，单步策略先确定第一次种植的卡片和落点，第二次种植留到后续决策时再确定。序列策略在第一次种植前就能比较不同的种植顺序、时间间隔和落点。若战况变化使原计划不再合适，程序会中断计划，由模型重新选择序列。

最终用于全关测试的**混合策略**在离线训练时推演多步操作，实际对局中每隔 0.5 秒根据最新战况重新决策。在五倍出怪、取消小推车的条件下，混合策略覆盖草地、夜间、泳池、浓雾和屋顶共 **39 关，通关 698/780 局（89.49%）**。

![白天1-8](docs/day.png)

白天1-8

## 下载与启动

1. **[下载 PVZ-RL 压缩包](https://github.com/BobPurespecius/PVZ-RL/archive/refs/heads/main.zip)** 并完整解压。包内已包含基于 [PvZ-Portable](https://github.com/wszqkzqk/PvZ-Portable/tree/156f8ba3be2acf6edaa5063a443eb7368efeb6e6) 编译的 Windows x64 游戏引擎、运行库、关卡配置和模型权重。
2. **安装 [Python 3.12](https://www.python.org/downloads/release/python-31210/#files)**。选择 `Windows installer (64-bit)`，勾选 `Add python.exe to PATH`。已安装 64 位 Python 3.12 可跳过。
3. **准备游戏资源**。本项目演示使用的资源来自 [PopCap 官方 PC 试玩版安装包（互联网档案馆存档，EXE）](https://web.archive.org/web/20160328095439id_/http://static-www.ec.popcap.com/binaries/popcap_downloads/PlantsVsZombiesSetup.exe)。首次启动时，选择同时包含 `main.pak` 和 `properties` 文件夹的资源目录。
4. **双击 `Play-1-8.cmd` 或 `Play-1-9.cmd`**，程序会自动开始对应关卡的五倍出怪对局。首次启动会自动安装[显示依赖](requirements-demo.txt)。

| 双击启动 | 初始种子 | 本机完整对局 | 配置 |
| --- | ---: | --- | --- |
| [Play-1-8.cmd](Play-1-8.cmd) | 577008002 | 通关，10 波，击杀 76 个僵尸 | [1-8 卡组与参数](pvz_rl/day8.json) |
| [Play-1-9.cmd](Play-1-9.cmd) | 577009540 | 通关，20 波，击杀 222 个僵尸 | [1-9 卡组与参数](pvz_rl/day9.json) |

**空格**暂停或继续，**1、3、6** 切换显示速度，**Esc** 退出。默认以三倍速度显示。五倍出怪指每波的出怪点数预算乘以 5，切换速度只影响观看节奏。

## 复现实验

要运行全关混合策略或训练 PPO，在项目根目录打开 PowerShell，将下方路径改为包含 `main.pak` 和 `properties` 的目录。以下命令使用单独的 Python 环境安装训练依赖，并运行十卡配置的草地 1-8。

~~~powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r requirements.txt
$env:PVZ_ASSETS = "D:\Games\Plants vs. Zombies"
.\.venv\Scripts\python.exe -m pvz_rl.play --level 1-8 --mult 5 --seed 2779913011
~~~

对局默认使用最终权重。给 PPO 对局加上 `--weights initial` 可测试第 0 轮模型。下列命令依次运行两种 PPO 策略，并从各自的初始权重训练一轮。训练产生的权重和指标保存在 `runs` 下的新目录中。

~~~powershell
.\.venv\Scripts\python.exe -m pvz_rl.play --policy single
.\.venv\Scripts\python.exe -m pvz_rl.play --policy sequence
.\.venv\Scripts\python.exe -m pvz_rl.train single --rounds 1
.\.venv\Scripts\python.exe -m pvz_rl.train sequence --rounds 1
~~~

没有游戏资源时，运行 `python -m pvz_rl.verify` 即可用 Python 标准库根据[实验记录](results/)复算各项指标。更多用法见[训练参数与测试](docs/training.md)。

## 单步策略如何选择卡片与落点

[原生引擎](runtime/README.md)每 0.5 秒返回一次可见战局和合法动作。为让陆地与泳池共用一个模型，[状态编码器](pvz_rl/single/campaign_net.py)将棋盘统一表示为 6 行 9 列，并标记不可用的行。卷积网络提取植物分层、僵尸位置与血量等局部信息，Transformer 再结合各路特征、卡片冷却、阳光和波次，判断当前最需要支援的位置。

### 分层动作分布

Bergdahl 等人在《植物大战僵尸》中用 PPO 选择进攻、防守等战术，再由脚本决定如何种植（[IEEE CoG 2024](https://ieeexplore.ieee.org/document/10645621/)）。为让模型直接决定植物种类和位置，单步策略将卡片与落点作为同一**原子动作**的两个参数。模型先选卡片，再确定合法落点，引擎收到完整的种植指令后才推进一个环境步。类似地，AlphaStar 在《星际争霸Ⅱ》中也用操作类型和目标位置等参数表示一次操作（[Nature 2019](https://www.nature.com/articles/s41586-019-1724-z)）。

等待、10 张卡片的种植位置、铲除位置及玉米加农炮的瞄准位置共有 $1+10\times54+54+54=649$ 个动作编号。[策略网络](pvz_rl/single/adaptive_net.py)先用合法动作掩码排除不可执行的操作，再分别计算卡片和落点的概率。对卡片 $c$ 和落点 $x$，有

$$
\pi_\theta(c,x\mid s)=\pi_\theta(c\mid s)\cdot \pi_\theta(x\mid s,c).
$$

假设两张卡片各有 8 个和 2 个合法落点，且所有组合得分相同。若直接对组合归一化，前一张卡片的选择概率会是后一张的 4 倍。分别在每张卡片内部归一化后，落点数量就不会直接放大选卡概率。等待和每个铲除位置各自作为独立选项参与选择。

### 从奖励到优势估计

单步策略需要同时衡量眼前的伤害和整局的防守效果。[奖励函数](pvz_rl/single/adventure_ppo.py)按相邻两帧计数器的增量计分。记击杀数、有效伤害和连续清波数的增量为 $\Delta K_t,\Delta D_t,\Delta C_t$，总波数为 $W$，通关当步 $I_t=1$，其余时刻 $I_t=0$。

$$
r_t=0.035\cdot \Delta K_t+0.00004\cdot \Delta D_t+0.2\cdot \frac{\Delta C_t}{W}+I_t.
$$

新种下的植物可能要过几秒才造成伤害。为把后续收益计入当前操作，独立的价值网络估计从状态 $s_t$ 到终局的期望累计回报 $V_\phi(s_t)$。单步实验取折扣因子 $\gamma=1$，令终局价值为零，沿轨迹反向计算时序差分误差和广义优势估计（GAE）。

$$
\delta_t=r_t+V_\phi(s_{t+1})-V_\phi(s_t),\qquad
\hat A_t=\delta_t+0.99\cdot \hat A_{t+1}.
$$

其中 0.99 是 GAE 的衰减系数。价值网络以 $V_\phi(s_t)+\hat A_t$ 为训练目标。若某一步只能等待，该步仍参与回报和价值计算，策略网络则只在存在选择的时刻更新。

### 多任务训练与 PPO 裁剪

不同场景的对局长度和回报尺度相差很大。[训练程序](pvz_rl/single/balanced_ppo.py)将五个场景各分为一至四倍与五倍两组，共 10 个任务。每个任务在小批次损失中占 10%，避免平均对局较长的任务仅凭样本多就主导梯度。策略网络在各任务内分别标准化优势。价值网络则用 PopArt 处理不同任务的回报尺度（[NeurIPS 2016](https://proceedings.neurips.cc/paper_files/paper/2016/hash/5227b6aaf294f5f027273aebf16015f2-Abstract.html)）。

设任务 $j$ 的价值目标均值和标准差为 $\mu_j,\sigma_j$，输出层给出的标准化估计为 $w_j^\top h+b_j$。还原到原始回报尺度后，价值估计为

$$
V_j(s)=\sigma_j\left(w_j^\top h(s)+b_j\right)+\mu_j.
$$

更新统计量时，程序同步调整输出层的权重与偏置，使同一状态的原始价值估计保持不变。这样，归一化尺度的变化就不会被误计为战局价值的变化。

策略更新时，用新策略与采样策略选择同一动作的概率比 $\rho_t$ 衡量这次更新改变了多少选择概率。两种策略都通过最大化以下裁剪目标更新参数，其中 $A_t$ 表示各自处理后的优势。

$$
\rho_t=\frac{\pi_\theta(a_t\mid s_t)}{\pi_{\mathrm{old}}(a_t\mid s_t)}
$$

$$
L_{\mathrm{clip}}=\mathbb{E}_t\left[\min\left(\rho_t A_t,\min(1.15,\max(0.85,\rho_t))A_t\right)\right].
$$

当优势为正时，将概率比从 1.15 继续提高已不能增加该样本的目标值。单步策略还在每个小批次上估计 KL 散度，超过 0.018 时停止本轮余下的策略更新。

[单步训练](results/training.csv)共进行 100 轮，完成 2,500 局、864,326 个环境步，其中 864,265 步存在两个及以上合法动作。

## 序列策略如何比较后续安排

面对巨人僵尸，先用倭瓜攻击后，可以立即用樱桃炸弹补足伤害，也可以等待邻路的僵尸进入爆炸范围。两种安排首步相同，单步策略只能在后续决策中区分它们。屋顶 5-9 的序列策略把带有执行时间和落点的操作序列作为一个**宏动作**（[NeurIPS 1998](https://proceedings.neurips.cc/paper/1998/hash/8f19793b2671094e63a15ab883d50137-Abstract.html)），并用 PPO 训练模型在多条序列中作出选择（[ACM TELO 2022](https://dl.acm.org/doi/10.1145/3514260)）。这样，模型在第一次攻击前就能比较两种时机的收益。

### 预测与计划复核

[原生预测模块](native/roof_rolling.cpp)根据当前战局推演阳光收支、卡片冷却、各路火力和预计失守时间。每条序列最多包含 5 次种植。[预测适配器](pvz_rl/sequence/forecast.py)把 176 维首步特征与 213 维序列特征拼成 389 维输入。即使首步完全相同，评分网络仍能根据后续安排给出不同分数。

一条序列可能跨越多个环境步。为使后续种植能适应战况变化，序列策略采用**可中断宏动作**（[Artificial Intelligence 1999](https://www.sciencedirect.com/science/article/pii/S0004370299000521)）。若出现新威胁、损失关键植物、阳光增加或有卡片重新可用，程序就按规则[复核待执行的计划](pvz_rl/sequence/plan_contract_safe_rolling.py)，必要时提前结束原计划，重新选择序列。

在[一局三倍出怪的屋顶胜局](results/roof_case.json)中，模型原计划第 608 秒在第 3 路第 5 列使用樱桃炸弹。第 602.5 秒复核时，第 4 路已有巨人僵尸，第 5 路又出现了新的威胁。若保持落点并立即使用，网络评分会从 52.23 升至 104.58。把落点移至第 5 路第 3 列，评分进一步升至 158.91。模型随即在该格使用樱桃炸弹，比原计划提前 5.5 秒。

### 在选择序列的时刻计算回报

训练时，[序列评分网络](pvz_rl/sequence/plan_contract_policy.py)从可行方案中保留至多 4 条供采样。设可选集合为 $\mathcal C$，序列 $\omega$ 的得分为 $z_\omega$。采样时用温度 12 平滑分布，再加入 15% 的均匀探索。独立测试时选择得分最高的序列。

$$
\pi_\theta(\omega\mid s,\mathcal C)
=0.85\cdot \frac{\exp(z_\omega/12)}{\sum_{u\in\mathcal C}\exp(z_u/12)}
+\frac{0.15}{|\mathcal C|}.
$$

执行已选序列期间，引擎仍每 0.5 秒推进一次。只有模型在多条序列之间作出选择时，程序才[记录一条策略样本](pvz_rl/sequence/rollout.py)。设第 $i$ 次选择发生在环境步 $\tau_i$，整局共有 $T$ 步。序列实验按击杀、有效伤害和通关计分，从选择时刻一直累加到终局，得到蒙特卡洛回报。

$$
G_i=\sum_{k=\tau_i}^{T-1}
\left(0.035\cdot \Delta K_k+0.00004\cdot \Delta D_k+I_k\right).
$$

为了判断某次选择是否优于相似局面的平均表现，每轮对 12 个随机种子各采样两局。评价种子 $e$ 的两局时，[岭回归基线](pvz_rl/sequence/replan_reward_value.py)只用其余 11 个种子的样本拟合。输入 $x_i$ 由可选序列隐藏特征的均值、最大值和局内时间组成，按拟合样本的统计量标准化。设 $\mathcal D_{-e}$ 为拟合样本集，样本数为 $N$。拟合时只惩罚权重，截距不参与正则化。

$$
(\hat w_{-e},\hat b_{-e})=\arg\min_{w,b}
\left[\frac{1}{N}\sum_{j\in\mathcal D_{-e}}(G_j-w^\top x_j-b)^2+0.02\lVert w\rVert_2^2\right].
$$

将预测值限制在 0 到 30 之间，再从实际回报中减去该基线，得到这次选择的优势。

$$
\hat A_i=G_i-\min(30,\max(0,\hat w_{-e}^{\top}x_i+\hat b_{-e})).
$$

[序列策略的更新程序](pvz_rl/sequence/plan_contract_fit.py)将优势除以其批次均方根（分母下限为 0.1）后，在采样时保存的同一组序列上重算概率比。若更新后的平均 KL 散度超过 0.018，程序就逐次减半参数改变量，必要时撤销本次更新。12 轮中每轮接受一次更新，更新后的平均 KL 散度介于 0.00523 与 0.01695 之间。

[序列训练](results/training.csv)共完成 288 局、282,294 个环境步，其中 120,334 次选择进入 PPO 更新。其余环境步产生的奖励仍计入此前选择的累计回报。

## 全关混合策略如何利用多步推演

全关测试采用单步决策。为了让系统既能估计一次操作对后续防守的影响，又能在下一次决策时立即响应新战况，训练阶段从同一局面推演不同分支，用分支间的收益差训练排序网络。实际对局中只需计算当前操作的得分。

### 按整局表现筛选规则权重

[规则评分程序](native/rules/)综合阳光收支、各路火力和僵尸威胁。由于一组权重会连续影响整局的资源分配，项目以整局通关表现筛选参数。[草地 1-9 的配对实验](results/search19.csv)中，三倍出怪下的通关数由 23/32 增至 30/32，四倍下则由 5/32 增至 6/32。选参收益随出怪强度变化，因此全关策略直接在五倍条件下[逐关筛选 100 项权重](pvz_rl/hybrid/boost34.py)。

每关先用 8 个种子评价 10 组扰动权重，选出表现最好的两组。再用另外 42 个种子比较这两组、两者的均值与原权重。确定配置后，另取独立种子测试通关率。

### 从分支收益差学习动作排序

[离线训练](pvz_rl/hybrid/calibrate34.py)从同一状态分别尝试两种首步操作，再比较各自下一步的选择。已经结束的分支使用实际回报，尚未结束的分支则结合已获奖励与预测失守风险估计剩余收益。记两个首步的分支估值为 $Q_1,Q_2$。训练时以平滑 L1 损失拟合两种操作的分差，目标为

$$
f(s,a_2)-f(s,a_1) \approx \tanh\left(0.85(Q_2-Q_1)\right).
$$

训练完成后，用训练集上预测分差的第 94.5 百分位数校准改变首选操作的门槛。实际对局时，[原生评分模块](native/Head34.inc)从规则得分与最高分相差不超过 2 分的操作中保留至多 3 项，组成集合 $\mathcal C(s)$。若存在多个选项，网络将 60 维战局特征与 40 维动作特征拼接，通过 24 个隐藏单元计算校准后的网络分数 $f_\psi$。将规则分记为 $B(s,a)$，从[关卡配置](pvz_rl/hybrid/strategy.json)读取修正系数 $g_\ell$，最终选择为

$$
a^\star=\arg\max_{a\in\mathcal C(s)}
\left[B(s,a)+g_\ell\tanh\left(f_\psi(s,a)\right)\right].
$$

[夜间 2-7 的对局记录](results/night_case.json)展示了这一步的作用。第 8 秒，在第 2、3、4 路第 1 列种植阳光菇的规则分均为 8.1058。纯规则策略按候选顺序选中第 2 路，最终失守。启用排序后，系统改选第 4 路并通关。这是该局唯一一次排序改变首选操作。在仓库根目录运行 `.\.venv\Scripts\python.exe -m pvz_rl.play` 即可复现这组对照。

---

[引擎源码与构建](runtime/README.md) · [来源与许可](NOTICE.md) · [文件校验](MANIFEST.md)
