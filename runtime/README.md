# Windows 原生引擎

日常运行直接使用 [win-x64](win-x64/) 中的文件，无需编译。每个进程按行接收指令，启动时核对 PvZ-Portable 版本，退出后清理临时存档。仓库内的权重、动态库和引擎配套使用。

| 用途 | 文件 | 主要接口 |
| --- | --- | --- |
| 白天六卡实时演示 | `day-live.exe` | `NET50` 装载落点评分网络，`TV_RUN` 启动对局，`PVZ_LIVE=1` 同步输出评分、冷却和像素数据 |
| 多关卡单步 PPO | `pvz-adventure-fixed.exe` | `MATCH` 初始化关卡，`TURN50` 推进半秒 |
| 屋顶序列 PPO | `tides.exe`、`roof_rolling.dll` | 读取飞行物、可种格与铲除信息，经[预测适配器](../pvz_rl/sequence/forecast.py)调用 `solve_layers` |
| 混合策略 | `arena34.exe` | `TV_PARAMS` 设置关卡规则，`NET34` 装载排序网络，`TV_RUN` 完成对局 |

## 源码

[engine-src.zip](engine-src.zip) 将公共源码保存在 `common` 下，四个子目录分别保存对应的桥接和引擎变更。编译需要的内置规则分支与引擎一起保留。常用规则、排序头和屋顶预测源码可直接在 [native](../native/) 阅读。

下列命令把公共源码与指定版本的差异合并到新目录。将 `hybrid` 换成 `day`、`single` 或 `sequence` 可以查看其余版本。六卡策略与帧传输分别位于 `day/src/WorldHead.inc`、`day/src/PvzRlBridge.cpp` 和 `day/src/SexyAppFramework/graphics/GLInterface.cpp`。

~~~powershell
python runtime/build_engine.py hybrid --out build/source-hybrid
~~~

## 可选构建

采用 LLVM-MinGW 的 Windows x64 UCRT 工具链、CMake、Ninja 和 MSYS2 UCRT64 开发包。在 PowerShell 中把工具链的 `bin` 目录加入 PATH，并安装 [依赖清单](../NOTICE.md) 所列库的开发文件。将下方示例路径替换为包含 `include`、`lib` 的 UCRT64 目录。每次构建使用新目录。

~~~powershell
python runtime/build_engine.py hybrid --ucrt C:/msys64/ucrt64 --out build/hybrid
.\.venv\Scripts\python.exe -m pvz_rl.play --engine build/hybrid/arena34.exe
~~~

重新构建六卡引擎时，将 `hybrid` 换成 `day`，使用 `.\Play-1-8.cmd --engine build/day/day-live.exe` 验证。

添加 `--configure-only` 可仅生成 Ninja 工程。若只需重新构建屋顶预测库，使用 LLVM-MinGW 在仓库根目录运行以下命令。先在新目录验证编译结果，再自行切换运行库。

~~~powershell
New-Item -ItemType Directory -Force build
clang++ -std=c++17 -O3 -static -shared native/roof_rolling.cpp -o build/roof_rolling.dll
~~~

不同编译器版本、浮点实现或图形驱动可能影响运行结果。验证时请保持引擎、资源、倍率、种子和权重一致。
