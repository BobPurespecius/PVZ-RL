# 代码、权重和数据来源

引擎基于 [PvZ-Portable](https://github.com/wszqkzqk/PvZ-Portable/tree/156f8ba3be2acf6edaa5063a443eb7368efeb6e6)。本项目对关卡初始化、出怪预算、小推车、观测与动作接口、战斗统计及策略调用做了修改。[引擎源文件](runtime/engine-src.zip)、[构建说明](runtime/README.md)及上游 [LGPL](runtime/licenses/PvZ-Portable/LICENSE) 和 [GPL](runtime/licenses/PvZ-Portable/COPYING) 文本随包提供。引擎及其修改沿用上游许可，第三方依赖按各自的许可提供。

游戏名称、图像、音乐及原始资源归相应权利人所有。仓库内的示例画面截自 1-8 的实时对局。运行需要使用者自行提供 PC 版游戏资源。程序不会下载原版游戏或读取个人进度。

两份单步权重来自平衡任务 PPO 的第 0 轮和第 100 轮。最终权重仅导出策略与价值网络。两份序列权重来自屋顶三倍出怪实验的第 0 轮和第 12 轮。[混合策略配置](pvz_rl/hybrid/strategy.json)包含各关评分参数与最终排序网络。白天六卡演示另附落点评分网络、两关参数和实时显示引擎。统计文件从逐轮和逐局记录中提取。除已有许可覆盖的部分外，项目尚未单独指定开源许可证。

## 运行库

Windows 构建使用 [LLVM-MinGW](https://github.com/mstorsjo/llvm-mingw/releases/tag/20261202) 和 [MSYS2 UCRT64 软件包](https://repo.msys2.org/mingw/ucrt64/)。各库许可文本见 [runtime/licenses](runtime/licenses/)。源代码与构建配方见 [MINGW-packages](https://github.com/msys2/MINGW-packages)、[GCC](https://gcc.gnu.org/releases/) 和 [MinGW-w64](https://www.mingw-w64.org/)。

| 依赖 | 配套版本 |
| --- | --- |
| SDL3、SDL3_mixer | 3.4.8-1、3.2.4-1 |
| libpng、libjpeg-turbo、zlib | 1.6.59-2、3.2.1-1、1.4-2 |
| libopenmpt、mpg123 | 0.8.9-1、1.34.1-1 |
| libogg、libvorbis、libiconv | 1.3.6-1、1.3.7-3、1.19.1-1 |

## 实现参考

游戏机制参考 [PlantsVsZombies-decompilation](https://github.com/ruslan831/PlantsVsZombies-decompilation)。PPO 实现参考 [OpenAI Spinning Up](https://spinningup.openai.com/en/latest/algorithms/ppo.html) 与 [PyTorch PPO 教程](https://docs.pytorch.org/tutorials/intermediate/reinforcement_ppo.html)。
