# 39关实际调用的规则评分代码

| 场景 | 关卡 | 评分函数 |
|---|---|---|
| 泳池、草地 | 1-2、1-3、1-4、1-6、1-7、1-8、1-9、3-1、3-2、3-3、3-4、3-6、3-7、3-8、3-9 | [SunSurge](SunSurge.inc) |
| 夜间 | 2-1、2-2、2-3、2-4、2-8 | [DarkLow](DarkLow.inc) |
| 夜间 | 2-6、2-7、2-9 | [NightSurge](NightSurge.inc) |
| 浓雾 | 4-1 | [FogDuo](FogDuo.inc) |
| 浓雾 | 4-2、4-3、4-6、4-7 | [FogShade](FogShade.inc) |
| 浓雾 | 4-4 | [FogTide](FogTide.inc) |
| 浓雾 | 4-8 | [FogNet](FogNet.inc) |
| 浓雾 | 4-9 | [FogHarvest](FogHarvest.inc) |
| 屋顶 | 5-1、5-2 | [RoofSurge](RoofSurge.inc) |
| 屋顶 | 5-3 | [RoofBudget](RoofBudget.inc) |
| 屋顶 | 5-4 | [RoofDuo](RoofDuo.inc) |
| 屋顶 | 5-6 | [RoofGrove](RoofGrove.inc) |
| 屋顶 | 5-7 | [RoofShelter](RoofShelter.inc) |
| 屋顶 | 5-8 | [RoofLine](RoofLine.inc) |
| 屋顶 | 5-9 | [RoofSites](RoofSites.inc) |

按最终关卡配置中的场景和评分函数编号筛选。草地与泳池共用 SunSurge。每个文件都在项目的原生桥接环境中使用，依赖游戏引擎的 Board、卡组、动作编码和通用辅助函数。DarkLow 和 RoofSurge 使用最终构建时的命名空间。原生构建包含 DarkLow 时取消定义 PVZ_FOG_CONTROL，包含 RoofSurge 时取消定义 PVZ_FLOW。
