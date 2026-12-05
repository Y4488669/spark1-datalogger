# 当前知识

| 什么时候读 | 正文 |
|---|---|
| 第一次接手：整体框架、启动顺序、任务与数据通路 | [项目说明书](manual.md) |
| 确认目标、边界、约束与设计原则 | [项目概述](overview.md) |
| 查 LED/按键/框架的需求条目 | [需求](requirements/uos-led-demo.md) |
| 查数据记录仪的需求与验收 | [数据记录仪需求](requirements/datalogger.md) |
| 准备修改代码、验证和交接 | [开发规范](standards/development.md) |
| 构建、烧写到板子、跑运行时自检 | [构建与烧写](guides/build-and-flash.md) |
| 程序不跑、调试器连不上、任务卡死 | [排障手册](guides/troubleshooting.md) |
| 理解为什么用硬件浮点、移植层怎么保存 FPU | [硬浮点决策](decisions/hard-float-abi.md) |
| 理解移植层与向量表的绑定方式 | [移植层与向量表决策](decisions/port-and-vector-table.md) |
| 理解 sensor 为什么只做 v1 | [sensor API 决策](decisions/sensor-api-v1.md) |

| 什么时候读 | 正文 |
|---|---|
| 新增外设、理解设备注册与分级初始化 | [device 模块](../device/README.md) |
| 设备框架的需求与验收条件 | [设备框架需求](requirements/device-framework.md) |
| 为什么用链接器段注册、放弃了哪些方案 | [设备框架决策](decisions/device-framework.md) |

这里维护当前知识导航；过程与进度见[开发入口](../dev/INDEX.md)。
