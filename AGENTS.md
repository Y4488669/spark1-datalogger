# 项目开发约束

本工程是星火一号（STM32F407ZGTx）上的 uC/OS-II LED 与按键演示，学习用途，不是产品。

**仓库有两条长期分支，不要提错：**

- `main`：自己的项目，长期演进的功能与设计。
- `lab`：学校实验课，按实验指导书做的演示与验证代码。实验课代码不回合并 `main`。

共享部分（`uCOS-II/Ports/`、`board/`、`device/`、构建脚本）在 `main` 上改，再合进 `lab`。
判断当前分支用 `git branch --show-current`；提交前先确认它在预期的那条分支上。
详细边界见 [开发规范](docs/standards/development.md)。

- `docs/` 保存当前需求、原则与设计；`dev/` 保存路线图与待处理项；`archive/` 保存历史。
  按任务检索历史，不把历史正文直接当作当前规范。
- **`uCOS-II/Source/` 是 Micrium 内核，不改。** 适配板子只动 `uCOS-II/Ports/`、`board/`、
  `device/`、`app/` 与构建脚本。确实要改内核时先改需求条目 UOS-06 并说明理由。
- **全工程 `-mfloat-abi=hard -mfpu=fpv4-sp-d16`，移植层保存 S16-S31。** 编译选项与
  移植层是一对：PendSV 无条件保存/恢复 `S16-S31`，`OSTaskStkInit` 必须为每个任务预留
  那 16 字并写好初始 `EXC_RETURN`（0xFFFFFFFD），软件帧还要带一个对齐字。只改其中一处
  会得到能编译、一上板就崩的固件。任务代码里不用 `double`。
  理由与验证方式见 [硬浮点决策](docs/decisions/hard-float-abi.md)。
- **默认数值只写在配置头。** 任务优先级与栈大小在 `app/app_cfg.h`，内核开关在 `app/os_cfg.h`，
  编译选项在 `cmake/arm-none-eabi.cmake`；不要在调用处写死。
- **互斥量的 PIP 必须比所有使用它的任务优先级高（数值更小）**：I²C 锁用 1 号，
  使用者是优先级 2/3/4 的三个采样任务。否则 `OSMutexPend()` 交出锁却返回
  `OS_ERR_PIP_LOWER`，只在 `err == OS_ERR_NONE` 时才 `OSMutexPost()` 会导致锁泄漏与自锁死。
  `app/sampler.c` 开头有编译期检查。
- **对象的创建顺序固定**：`OSInit()`（`PRE_KERNEL_1` 级，优先级 5，在节拍启动之前）→
  创建互斥量与事件、`OSTaskCreate()`（`APPLICATION` 级）→ `OSStart()`。`OSMutexCreate()` 早于 `OSInit()` 会失败，OS 不会启动（这正是 App 的互斥量注册在
  `POST_KERNEL` 级别的原因）。
- 引脚与有效电平只写在 `board/devices.c`、`board/key.h`：LED 共阳低电平点亮，按键按下为低电平。
  改接线时改这两处，不要改驱动或调用处的极性。仓库没有 `BSP/` 层。
- **初始化顺序靠注册，不靠调用次序。** 每一步初始化用 `SYS_INIT()` 或 `DEVICE_DEFINE()`
  注册，级别与优先级决定先后；`level` 只接受 `EARLY`/`PRE_KERNEL_1`/`PRE_KERNEL_2`/
  `POST_KERNEL`/`APPLICATION` 五个单词，`prio` 必须是不带后缀的整数。写错不会编译报错，
  条目会被链接脚本漏掉。规则见 [device/README.md](device/README.md)。
- 调试器读运行中的目标必须用 `STM32_Programmer_CLI -c port=SWD mode=HotPlug`；
  默认连接会先复位再 halt，读到的是上次运行的 RAM 残留。方法见
  [排障手册](docs/guides/troubleshooting.md)。
- 文档开发流程默认遵循 `scripts/wiki/workflow.md`；已有流程不自动优先，也不把两套要求默认叠加。
- 稳定知识面向人类阅读，写清具体对象、适用条件和行为，避免 AI 套话、翻译腔与未解释的内部简称。
- 新建文档路径不得含空格、`#`、`%` 或括号；复制模板后改成具体主题名。
- 整页归档到 `archive/<原相对路径>`，保持文件名与目录；目标已存在时停止，不覆盖。
  用 `python3 scripts/wiki/wiki.py archive <路径> --root .` 预览，再加
  `--apply --expect <plan_sha256>` 执行，不手工移动文件和改链接。
- 状态行、核对行、需求条目、审查问题和待处理项的写法，以及需求编号怎么分配，
  以 `scripts/wiki/formats.md` 为准；配置与规则名按名称在 `scripts/wiki/reference.md` 里搜索，
  不整篇读。
- 开发流程规则——需求到验证的顺序、决策或设计变化时同步哪些文档、排障经验写到哪里、
  什么时候归档——以 `scripts/wiki/workflow.md` 为准，本文件不重抄。
- 核对人、作者、负责人写成 `human:<名字>` 或 `agent:<名字>`。Agent 只能写 `agent:`，
  不得写 `human:`。知识页核对后在标题下写 `核对：agent:<名字>，YYYY-MM-DD。`，
  会过期的页面同时写 `复核期限：YYYY-MM-DD。`（`docs/guides/*` 已在配置里要求复核期限）。
- AI 工具生成的计划、报告、调研和草稿放进 `dev/`，不能写进 `docs/`。
- 发现问题但拿不准放哪里时，写进 `dev/inbox/<类型>/<主题>.md`，写状态、来源、观察与处置去向；
  不要直接改 `docs/`。处理完写明去向，状态改为“已完成”，再用 `archive` 归档。
- 只暂存本次工作相关的文件，不还原或清理其他人和其他 Agent 的未提交改动。合并时做三方合并。
- 按改动范围运行 `python3 scripts/wiki/wiki.py verify --root .`。命令只登记在
  `docs/wiki.json` 的 `verify` 里，任一命令退出码不为 0 就是失败。改板级行为时另外接板子跑
  `./tools/verify.sh`，它以实际寄存器读数为准。
- 当前知识有变化时原位更新对应正文；普通修订由 Git 保留历史。不因每次提交机械新建计划。
- 新功能和行为变化在同一次改动中更新需求条目，并在 `tools/verify.sh` 的对应检查项注释里写验收编号。
  能写测试的验收条目写测试；只有命令证明不了的才标“（人工验证）”并写验收核对记录。
  普通修复不新建需求，引用已有编号即可。
- 采用、替代或废止决策记录，或设计、接口行为变化时，在同一次改动中更新仍描述旧结论的需求、
  设计、模块入口和本文件条目；按链接和关键词两种方式查找。
- 开始任务时运行 `python3 scripts/wiki/wiki.py remind --root .`；提交时 Git 钩子也会输出提醒。
  单次 `docs-not-updated` 是 `[info]` 提示，未达累计阈值时不要求复核；已知正文失实时仍须当次更新。
  看到累计复核的 `[agent]` 提醒，核对后更新文档，或在提交信息最后一段写
  `Docs-Reviewed: <名称> <理由>`。看到 `[user]` 提醒，除非用户已要求这项修改，否则先确认并报告。
  不得用 `--no-verify` 跳过钩子。
- 日常检索通过 `.ignore` 排除根 `archive/`；需要历史时定向搜索，`grep -R` 不读 `.ignore`。

按本项目的实际任务读取技能，不把它们作为每次任务或提交的必做步骤；按路径读取不代表宿主已原生安装技能。

| 任务 | 本地技能路径 |
|---|---|
| 补齐未完成的 ProjectWiki 接入 | `scripts/wiki/skills/adopt-projectwiki/SKILL.md` |
| 对照实现审查指定文档 | `scripts/wiki/skills/review-docs/SKILL.md` |
| 整理指定范围的文档 | `scripts/wiki/skills/organize-docs/SKILL.md` |
| 沉淀开发经验、排障技巧或已确认结论 | `scripts/wiki/skills/capture-knowledge/SKILL.md` |
| 用户要求同步文档并提交、收尾提交 | `scripts/wiki/skills/sync-docs-and-commit/SKILL.md` |

需要模板或完整接入指南时使用本次接入已定位的 ProjectWiki 源仓库。

知识与阅读条件见 [知识入口](docs/INDEX.md)。详细开发规范见 [开发规范](docs/standards/development.md)。
接续已有任务时先读 [开发入口](dev/INDEX.md)。
