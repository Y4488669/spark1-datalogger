# 开发入口

- 方向与先后：[路线图](roadmap.md)。
- 当前没有活跃计划。未决问题按需写进 `dev/inbox/<类型>/<主题>.md`，处理完归档。
- 已结束的过程材料归档到根 `archive/dev/` 下的原相对路径。

计划、待处理项与状态行的写法见 `scripts/wiki/formats.md`。任务开始前运行
`python3 scripts/wiki/wiki.py remind --root .` 查看文档与代码是否已经脱节。

## 接续要点

接手本工程时按顺序读：[项目概述](../docs/overview.md) 了解模块与设计，
[需求](../docs/requirements/uos-led-demo.md) 了解已实现的行为与验收条件，
[构建与烧写](../docs/guides/build-and-flash.md) 拿到可执行的命令。
现象与已知故障对应放在[排障手册](../docs/guides/troubleshooting.md)，遇到问题先查它。
