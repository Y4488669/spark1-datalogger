# uC/OS-II 内核实现（逐函数）

以本工程为锚点，按源文件、按函数讲内部实现。每个函数给出：签名 → 实现摘录（带中文注释）→ 要点。
代码行号对应当前仓库，结构体偏移与 `app/os_cfg.h` 的开关组合绑定，改开关要重新核对。

**先看这张表**：哪些函数在本工程里真的被编译、被调用。

| 源文件 | 本工程启用 | 被谁调用 |
|---|---|---|
| `os_core.c` | 总是 | `main()` → `OSInit`/`OSStart`；各 API 内部调 `OS_Sched`、`OS_EventTask*` |
| `os_task.c` | 总是 | `main.c:40`、`sampler.c:565`、`ui.c:715` |
| `os_mutex.c` | `OS_MUTEX_EN=1` | `app.c:91`、`sampler.c:553`、`app.c:113`/`:206`、`sampler.c:161` |
| `os_q.c` | `OS_Q_EN=1` | `sampler.c:559`、`:199`、`:459` |
| `os_time.c` | 总是 | `sampler.c`、`ui.c`、`app.c` 的 `OSTimeDly` |
| `os_sem.c`/`os_mbox.c`/`os_mem.c`/`os_tmr.c`/`os_flag.c` | 全部 `0u` | 不编译进固件（`.obj` 为 0 字节） |

---

# 一、`os_core.c`

## 1.1 `OSInit()` — `os_core.c:570`

```c
void  OSInit (void)
{
#if OS_VERSION >= 20400u
    OSInitHookBegin();
#endif
    OS_InitMisc();              /* ① 全局变量清零 */
    OS_InitRdyList();           /* ② 就绪位图清零 */
    OS_InitTCBList();           /* ③ TCB 池 + 优先级表清零，串空闲链 */
    OS_InitEventList();         /* ④ 事件块池清零，串空闲链 */
#if (OS_FLAG_EN > 0u) ...
    OS_FlagInit();
#endif
#if (OS_MEM_EN > 0u) ...
    OS_MemInit();
#endif
#if (OS_Q_EN > 0u) && (OS_MAX_QS > 0u)
    OS_QInit();                 /* ⑤ 队列块池清零，串空闲链 */
#endif
    OS_InitTaskIdle();          /* ⑥ 建空闲任务，优先级 63 */
#if OS_TASK_STAT_EN > 0u
    OS_InitTaskStat();          /* ⑦ 建统计任务，优先级 62 */
#endif
#if OS_TMR_EN > 0u
    OSTmr_Init();
#endif
    OSInitHookEnd();
}
```

**顺序不能动**：⑥⑦ 要建任务，而建任务要摘 `OSTCBFreeList`、写 `OSTCBPrioTbl`，所以必须等 ③。
本工程 `OS_Q_EN=1`，所以 ⑤ 存在；`OS_SEM_EN=0`，信号量根本没有池（它只用事件块）。

本工程实际数量：TCB 池 22（20 + 2 系统）、事件块池 10、队列块池 4。

## 1.2 `OS_InitTCBList()` — `os_core.c:1522`

```c
OS_MemClr(&OSTCBTbl[0],     sizeof(OSTCBTbl));      /* 22 个 TCB 全清零 */
OS_MemClr(&OSTCBPrioTbl[0], sizeof(OSTCBPrioTbl));  /* 64 个优先级格子全 NULL */
for (ix = 0u; ix < (OS_MAX_TASKS + OS_N_SYS_TASKS - 1u); ix++) {
    ptcb1->OSTCBNext = ptcb2;                       /* 借 OSTCBNext 串空闲链 */
}
ptcb1->OSTCBNext = (OS_TCB *)0;                     /* 链尾 */
OSTCBList     = (OS_TCB *)0;                        /* 已用双链：空 */
OSTCBFreeList = &OSTCBTbl[0];                       /* 空闲链头 */
```

**模式**：空闲池用对象自己的某个指针字段串成单链，`OS_MemClr` 保证其余字段是 0。
`OSTCBPrioTbl` 全清成 `NULL`（不是 `OS_TCB_RESERVED`），表示"这个优先级没人用"。

## 1.3 `OS_InitEventList()` — `os_core.c:1275`

```c
OS_MemClr(&OSEventTbl[0], sizeof(OSEventTbl));
for (ix = 0u; ix < (OS_MAX_EVENTS - 1u); ix++) {
    pevent1->OSEventType = OS_EVENT_TYPE_UNUSED;    /* 0 = 未使用 */
    pevent1->OSEventPtr  = pevent2;                 /* 借 OSEventPtr 串空闲链 */
}
pevent1->OSEventPtr = (OS_EVENT *)0;
OSEventFreeList     = &OSEventTbl[0];
```

注意 `OS_EVENT` 的空闲链借的是 **`OSEventPtr`**，而 TCB 的空闲链借的是 `OSTCBNext`。
两处都用"通用指针字段"，因为空闲对象没有任何语义要用它。

## 1.4 `OSStart()` — `os_core.c:821`

```c
if (OSRunning == OS_FALSE) {
    OS_SchedNew();                                    /* 查位图 → OSPrioHighRdy */
    OSPrioCur    = OSPrioHighRdy;
    OSTCBHighRdy = OSTCBPrioTbl[OSPrioHighRdy];       /* 优先级号 → TCB */
    OSTCBCur     = OSTCBHighRdy;
    OSStartHighRdy();                                 /* 汇编，不返回 */
}
```

`OSStart()` 不检查"有没有建过任务"，它会假定至少有一个就绪任务（内核自己建的空闲任务 63 保证这点）。
**空闲任务就是这里的兜底**：即使一个用户任务都没有，`OSStart()` 也能跑起来。

## 1.5 `OS_SchedNew()` — `os_core.c:1672`

```c
static  void  OS_SchedNew (void)
{
    INT8U  y;
    y             = OSUnMapTbl[OSRdyGrp];             /* 组号：最低的非零位 */
    OSPrioHighRdy = (INT8U)((y << 3u) + OSUnMapTbl[OSRdyTbl[y]]);
}
```

两次表查，O(1)。`OSUnMapTbl`（`os_core.c:38`，256 字节常量表）的含义是"这个字节里最低的置位是第几位"，
`OSUnMapTbl[0x0C] == 2`。

**注意这版没有 `OSMapTbl`**（老教程里那张置位表）。置位不查表，直接用 TCB 里预算好的位：

```c
/* OS_TCBInit 里预算:  os_core.c:1963-1972 */
ptcb->OSTCBY    = (INT8U)(prio >> 3u);
ptcb->OSTCBX    = (INT8U)(prio & 0x07u);
ptcb->OSTCBBitY = (OS_PRIO)(1uL << ptcb->OSTCBY);
ptcb->OSTCBBitX = (OS_PRIO)(1uL << ptcb->OSTCBX);
```

所以之后所有位图操作都是 `OSRdyGrp |= ptcb->OSTCBBitY; OSRdyTbl[ptcb->OSTCBY] |= ptcb->OSTCBBitX;`。
这也是 `OSTaskChangePrio()` 必须同步这四个字段的原因。

## 1.6 `OS_Sched()` — `os_core.c:1630`

```c
OS_ENTER_CRITICAL();
if (OSIntNesting == 0u) {                 /* ① 不能在 ISR 里切（ISR 退出时由 OSIntExit 切） */
    if (OSLockNesting == 0u) {            /* ② OSSchedLock() 期间不许切 */
        OS_SchedNew();
        OSTCBHighRdy = OSTCBPrioTbl[OSPrioHighRdy];
        if (OSPrioHighRdy != OSPrioCur) { /* ③ 还是自己就不切，省一次 PendSV */
            OSTCBHighRdy->OSTCBCtxSwCtr++;
            OSCtxSwCtr++;
            OS_TASK_SW();                 /* = OSCtxSw()：触发 PendSV */
        }
    }
}
OS_EXIT_CRITICAL();
```

三个条件缺一不可。**这就是"可抢占"的全部实现**：每个会改变就绪状态的内核 API 末尾都调它
（`OSQPost`、`OSMutexPost`、`OSTimeDly`、`OSTaskCreate`…）。

## 1.7 `OSIntEnter()` / `OSIntExit()` — `os_core.c:635` / `:663`

```c
void  OSIntEnter (void)
{
    if (OSRunning == OS_TRUE) {
        if (OSIntNesting < 255u) { OSIntNesting++; }   /* 嵌套计数，防回绕 */
    }
}
```

```c
void  OSIntExit (void)
{
    if (OSRunning == OS_TRUE) {
        OS_ENTER_CRITICAL();
        if (OSIntNesting > 0u) { OSIntNesting--; }
        if (OSIntNesting == 0u) {                 /* 最外层中断退出了 */
            if (OSLockNesting == 0u) {
                OS_SchedNew();
                OSTCBHighRdy = OSTCBPrioTbl[OSPrioHighRdy];
                if (OSPrioHighRdy != OSPrioCur) {
                    OSCtxSwCtr++;
                    OSIntCtxSw();                 /* 中断级上下文切换，也是触发 PendSV */
                }
            }
        }
        OS_EXIT_CRITICAL();
    }
}
```

**这对函数必须成对**。本工程的 `SysTick_Handler`（`app/stm32f4xx_it.c:21`）就是标准三行：

```c
OSIntEnter();
OSTimeTick();
OSIntExit();
```

`OSIntExit` 里"嵌套到 0 才切"是中断能嵌套又不会切乱的关键。
`OSIntCtxSw` 和 `OSCtxSw` 内容一样（都只是置 PendSV 挂起位），因为真正的保存/恢复由 PendSV 做。

## 1.8 `OSTimeTick()` — `os_core.c:889`

```c
OSTimeTickHook();                       /* 用户钩子，可做低开销统计 */
OS_ENTER_CRITICAL(); OSTime++; OS_EXIT_CRITICAL();   /* 32 位系统时钟 */

if (OSRunning == OS_TRUE) {
    ptcb = OSTCBList;                             /* 遍历所有已创建任务（双链） */
    while (ptcb->OSTCBPrio != OS_TASK_IDLE_PRIO) {
        OS_ENTER_CRITICAL();
        if (ptcb->OSTCBDly != 0u) {
            ptcb->OSTCBDly--;
            if (ptcb->OSTCBDly == 0u) {           /* 到期了 */
                if ((ptcb->OSTCBStat & OS_STAT_PEND_ANY) != OS_STAT_RDY) {
                    ptcb->OSTCBStat     &= ~OS_STAT_PEND_ANY;
                    ptcb->OSTCBStatPend  = OS_STAT_PEND_TO;   /* 标记"超时" */
                } else {
                    ptcb->OSTCBStatPend  = OS_STAT_PEND_OK;   /* 纯延时到期 */
                }
                if ((ptcb->OSTCBStat & OS_STAT_SUSPEND) == OS_STAT_RDY) {
                    OSRdyGrp               |= ptcb->OSTCBBitY;    /* 放回就绪表 */
                    OSRdyTbl[ptcb->OSTCBY] |= ptcb->OSTCBBitX;
                }
            }
        }
        ptcb = ptcb->OSTCBNext;
        OS_EXIT_CRITICAL();
    }
}
```

三个细节容易看错：

1. **遍历条件是 `OSTCBPrio != OS_TASK_IDLE_PRIO`**，因为空闲任务的 `OSTCBDly` 永远是 0，没必要查。
   依赖 `OSTCBList` 是"按创建顺序"插入的链（新任务插在链头），空闲任务建得最早，所以在链尾。
2. **超时只改状态、把任务放回就绪表，不从等待表摘除**。摘除动作由 Pend 函数在任务重新跑起来之后自己做
   （见 4.5 `OSQPend` 的 `case OS_STAT_PEND_TO`）。这版**没有** `OS_EventTimeout()` 这个函数，
   网上许多教程按老版本讲"tick 里摘等待表"，在这里是错的。
3. **延时到期和等待超时走同一段代码**，区别只在 `OSTCBStat` 里有没有等待位，
   靠 `OSTCBStatPend` 让 Pend 函数知道该返回 `OS_ERR_NONE` 还是 `OS_ERR_TIMEOUT`。

## 1.9 事件等待的四个小函数

### `OS_EventWaitListInit(pevent)` — `os_core.c:1250`

```c
pevent->OSEventGrp = 0u;
for (i = 0u; i < OS_EVENT_TBL_SIZE; i++) { pevent->OSEventTbl[i] = 0u; }
```

创建任何事件时清等待位图。`OS_EVENT_TBL_SIZE = 8`（`63/8+1`）。

### `OS_EventTaskWait(pevent)` — `os_core.c:1103`

```c
OSTCBCur->OSTCBEventPtr = pevent;                              /* ① 记住我在等谁 */
pevent->OSEventTbl[OSTCBCur->OSTCBY] |= OSTCBCur->OSTCBBitX;   /* ② 进等待表 */
pevent->OSEventGrp                   |= OSTCBCur->OSTCBBitY;
OSRdyTbl[y] &= ~OSTCBCur->OSTCBBitX;                           /* ③ 从就绪表摘掉 */
if (OSRdyTbl[y] == 0u) { OSRdyGrp &= ~OSTCBCur->OSTCBBitY; }
```

**两个位图一进一出**。① 是后面超时/被 abort 时能找到"该从哪儿摘"的唯一线索。
注意它**不设 `OSTCBStat`、不设 `OSTCBDly`**，那是调用者（`OSQPend` 等）在调用前自己设的。

### `OS_EventTaskRdy(pevent, pmsg, msk, pend_stat)` — `os_core.c:1028`

```c
y    = OSUnMapTbl[pevent->OSEventGrp];          /* ① 找最高优先级的等待者 */
x    = OSUnMapTbl[pevent->OSEventTbl[y]];
prio = (INT8U)((y << 3u) + x);
ptcb = OSTCBPrioTbl[prio];
ptcb->OSTCBDly  = 0u;                           /* ② 取消超时 */
ptcb->OSTCBMsg  = pmsg;                         /* ③ 消息直接塞进 TCB */
ptcb->OSTCBStat &= (INT8U)~msk;
ptcb->OSTCBStatPend = pend_stat;
if ((ptcb->OSTCBStat & OS_STAT_SUSPEND) == OS_STAT_RDY) {
    OSRdyGrp         |= ptcb->OSTCBBitY;        /* ④ 放回就绪表 */
    OSRdyTbl[y]      |= ptcb->OSTCBBitX;
}
OS_EventTaskRemove(ptcb, pevent);               /* ⑤ 从等待表摘掉 */
return (prio);                                  /* 返回被唤醒的优先级 */
```

**"多个任务等同一个事件时，优先级高的先拿到"就实现 ① 这两行**。不是 FIFO。

③ 是"只存指针"策略的另一半：`pmsg` 存进 `ptcb->OSTCBMsg`，任务醒来后从自己 TCB 里取。
所以 `OSQPend` 拿到消息不是从队列里拿的，是从 TCB 里拿的——消息在 `OSQPost` 那一刻就已经出队了。

⑤ 与 ④ 顺序无关但都必须做：被唤醒的任务既要在就绪表，又不能在等待表留残留位。

### `OS_EventTaskRemove(ptcb, pevent)` — `os_core.c:1180`

```c
pevent->OSEventTbl[y] &= ~ptcb->OSTCBBitX;
if (pevent->OSEventTbl[y] == 0u) { pevent->OSEventGrp &= ~ptcb->OSTCBBitY; }
```

被 abort、超时、任务删除时都走它。**它不清 `ptcb->OSTCBEventPtr`**，调用方负责。

---

# 二、`os_task.c`

## 2.1 `OSTaskCreate()` — `os_task.c:207`

```c
INT8U  OSTaskCreate (void (*task)(void *p_arg), void *p_arg, OS_STK *ptos, INT8U prio)
{
    OS_ENTER_CRITICAL();
    if (OSIntNesting > 0u) { OS_EXIT_CRITICAL(); return (OS_ERR_TASK_CREATE_ISR); }  /* ① 不许在 ISR 里建 */
    if (OSTCBPrioTbl[prio] == (OS_TCB *)0) {         /* ② 这个优先级必须空着 */
        OSTCBPrioTbl[prio] = OS_TCB_RESERVED;        /* ③ 先占位（值 1，不是 NULL） */
        OS_EXIT_CRITICAL();
        psp = OSTaskStkInit(task, p_arg, ptos, 0u);  /* ④ 伪造栈帧 */
        err = OS_TCBInit(prio, psp, (OS_STK *)0, 0u, 0u, (void *)0, 0u);   /* ⑤ */
        if (err == OS_ERR_NONE) {
            if (OSRunning == OS_TRUE) { OS_Sched(); }    /* ⑥ 已在跑就检查是否该切 */
        } else {
            OS_ENTER_CRITICAL();
            OSTCBPrioTbl[prio] = (OS_TCB *)0;            /* ⑦ 失败回滚占位 */
            OS_EXIT_CRITICAL();
        }
        return (err);
    }
    OS_EXIT_CRITICAL();
    return (OS_ERR_PRIO_EXIST);                      /* ② 不成立 → 优先级已被占 */
}
```

**③ 的占位是必须的**：④ 要退出临界区（`OSTaskStkInit` 只是写内存，但为了不在关中断里做长活），
这期间如果别的任务拿同一优先级来建，会看到非 0 而返回 `OS_ERR_PRIO_EXIST`。
`OS_TCB_RESERVED` 定义是 `((OS_TCB *)1)`（`ucos_ii.h:95`）——**值 1 这个选择是为了能用一个
非零且不可能成为合法地址的值**。

`OS_ARG_CHK_EN=0`（本工程 `os_cfg.h:29`），所以 `prio > OS_LOWEST_PRIO` 的越界检查被编译掉了，
传 200 会直接越界写 `OSTCBPrioTbl[200]`。这是关参数检查的代价。

## 2.2 `OS_TCBInit()` — `os_core.c:1917`

```c
OS_ENTER_CRITICAL();
ptcb = OSTCBFreeList;                        /* ① 摘空闲链头 */
if (ptcb != (OS_TCB *)0) {
    OSTCBFreeList        = ptcb->OSTCBNext;  /*    链前移 */
    OS_EXIT_CRITICAL();
    ptcb->OSTCBStkPtr    = ptos;             /* ② 栈顶：切换时从这里恢复 */
    ptcb->OSTCBPrio      = prio;
    ptcb->OSTCBStat      = OS_STAT_RDY;
    ptcb->OSTCBStatPend  = OS_STAT_PEND_OK;
    ptcb->OSTCBDly       = 0u;
    ptcb->OSTCBStkSize   = stk_size;         /* ③ 仅 Ext 有意义 */
    ptcb->OSTCBStkBottom = pbos;
    ptcb->OSTCBOpt       = opt;
    ptcb->OSTCBId        = id;
    ptcb->OSTCBEventPtr  = (OS_EVENT *)0;
    ptcb->OSTCBDelReq    = OS_ERR_NONE;
    ptcb->OSTCBY = prio >> 3u;  ptcb->OSTCBX = prio & 0x07u;   /* ④ 预算位图字段 */
    ptcb->OSTCBBitY = 1uL << ptcb->OSTCBY;
    ptcb->OSTCBBitX = 1uL << ptcb->OSTCBX;
    OS_ENTER_CRITICAL();
    OSTCBPrioTbl[prio] = ptcb;               /* ⑤ 占位替换成真 TCB */
    ptcb->OSTCBNext    = OSTCBList;          /* ⑥ 插到已用双链的链头 */
    ptcb->OSTCBPrev    = (OS_TCB *)0;
    if (OSTCBList != (OS_TCB *)0) { OSTCBList->OSTCBPrev = ptcb; }
    OSTCBList          = ptcb;
    OSRdyGrp               |= ptcb->OSTCBBitY;   /* ⑦ 新任务立刻就绪 */
    OSRdyTbl[ptcb->OSTCBY] |= ptcb->OSTCBBitX;
    OSTaskCtr++;                             /* ⑧ 任务计数 +1 */
    OS_EXIT_CRITICAL();
    return (OS_ERR_NONE);
}
OS_EXIT_CRITICAL();
return (OS_ERR_TASK_NO_MORE_TCB);            /* TCB 池用完了 */
```

要点：

- **⑥ 插链头**，所以 `OSTCBList` 的顺序是"新建的在前"。空闲任务建得最早，因此在链尾，
  这就是 `OSTimeTick` 用 `while (OSTCBPrio != OS_TASK_IDLE_PRIO)` 遍历的前提。
- **⑦ 新任务无条件就绪**，`OSTaskCreate` 不提供"建好先挂起"的选项。
- `OS_ERR_TASK_NO_MORE_TCB` 只在 TCB 池（22 个）耗尽时出现，与优先级是否冲突无关。

## 2.3 `OSTaskStkInit()` — `Ports/os_cpu_c.c:219`

```c
OS_STK *stk = ptos;                                   /* 栈顶（高地址） */
*(stk)    = 0x01000000L;                             /* xPSR：Thumb 位 = 1 */
*(--stk)  = (INT32U)task;                             /* PC  = 任务入口 */
*(--stk)  = 0xFFFFFFFEL;                              /* LR  故意非法 */
*(--stk)  = 0x12121212L;                              /* R12 */
*(--stk)  = 0x03030303L;  ...  R1 = 0x01010101L;
*(--stk)  = (INT32U)p_arg;                            /* R0 = 任务参数 */
#if defined(__ARM_FP)
for (i = 0u; i < 16u; i++) { *(--stk) = 0L; }         /* S31..S16 全 0 */
#endif
*(--stk)  = 0x00000000L;                              /* 对齐字 */
*(--stk)  = 0xFFFFFFFDL;                              /* EXC_RETURN */
*(--stk)  = 0x11111111L;  ...  R4 = 0x04040404L;
return (stk);
```

- **硬件异常帧（8 字）**顺序由 Cortex-M 定死：R0-R3、R12、LR、PC、xPSR。
- **软件帧**是 PendSV 自己压/弹的：对齐字、`EXC_RETURN`、R4-R11、（硬浮点时）S16-S31。
- `EXC_RETURN = 0xFFFFFFFD`：返回 Thread 模式、用 PSP、**无浮点硬件帧**（FTYPE=1）。
  任务第一次执行浮点指令后，硬件才把它自己的 S0-S15/FPSCR 压进它的帧。
- LR 故意写成 `0xFFFFFFFE`（非法地址），任务如果 `return` 就会立刻进 HardFault → `OS_TaskReturn()`。

**写这个函数和改 `os_cpu_a.S` 是一对动作**：顺序、对齐字个数、S16-S31 是否存在，两边必须完全一致。
不一致的表现是"能编译、上板第一次切换就崩"。

## 2.4 `OSTaskDel()` — `os_task.c:427`

```c
if (OSIntNesting > 0u)  return (OS_ERR_TASK_DEL_ISR);      /* ① 不许在 ISR 里删 */
if (prio == OS_TASK_IDLE_PRIO) return (OS_ERR_TASK_DEL_IDLE);
if (prio == OS_PRIO_SELF) prio = OSTCBCur->OSTCBPrio;      /* ② SELF → 自己的优先级 */
ptcb = OSTCBPrioTbl[prio];
if (ptcb == (OS_TCB *)0)       return (OS_ERR_TASK_NOT_EXIST);
if (ptcb == OS_TCB_RESERVED)   return (OS_ERR_TASK_DEL);   /* 互斥量 PIP 占位，不是任务 */
OSRdyTbl[ptcb->OSTCBY] &= ~ptcb->OSTCBBitX;                /* ③ 摘就绪位图 */
if (ptcb->OSTCBEventPtr != (OS_EVENT *)0) {
    OS_EventTaskRemove(ptcb, ptcb->OSTCBEventPtr);          /* ④ 摘等待表 */
}
ptcb->OSTCBDly      = 0u;                                  /* ⑤ 别让 tick 再唤醒它 */
ptcb->OSTCBStat     = OS_STAT_RDY;
if (OSLockNesting < 255u) { OSLockNesting++; }             /* ⑥ 禁止切换！ */
OS_Dummy();                                                /*    保证紧接着才开中断 */
if (OSLockNesting > 0u)   { OSLockNesting--; }
OSTaskDelHook(ptcb);
OSTaskCtr--;
OSTCBPrioTbl[prio] = (OS_TCB *)0;                          /* ⑦ 放开优先级 */
/* ⑧ 从 OSTCBList 双链摘下 */
ptcb->OSTCBNext = OSTCBFreeList;                           /* ⑨ TCB 塞回空闲链 */
OSTCBFreeList = ptcb;
OS_Sched();
```

**⑥ 那段是"删自己"能工作的原因**：加锁 → 保证在把 TCB 还回空闲链的过程中不会被切走 →
然后再解锁。删自己时任务还跑在自己的栈上，栈一刻都还没被回收，所以不会崩。
但**任务的栈和资源不会被释放**——那本来就是静态数组，删了只是 TCB 被回收。

**⑦ 之后这个优先级就空了**，可以再建新任务。`tools/verify.sh` 查某个优先级是否为 NULL，
就是查"这个任务还在不在"。

## 2.5 `OSTaskDelReq()` — `os_task.c:573`

```c
if (prio == OS_TASK_IDLE_PRIO) return (OS_ERR_TASK_DEL_IDLE);
if (prio == OS_PRIO_SELF) {                     /* ① 目标任务来问"有人要我退出吗" */
    OS_ENTER_CRITICAL();
    stat = OSTCBCur->OSTCBDelReq;
    OS_EXIT_CRITICAL();
    return (stat);                              /*   返回 OS_ERR_TASK_DEL_REQ 或 OS_ERR_NONE */
}
ptcb = OSTCBPrioTbl[prio];
if (ptcb == (OS_TCB *)0)     return (OS_ERR_TASK_NOT_EXIST);
if (ptcb == OS_TCB_RESERVED) return (OS_ERR_TASK_DEL);
ptcb->OSTCBDelReq = OS_ERR_TASK_DEL_REQ;        /* ② 只置标志，不动任何链表 */
return (OS_ERR_NONE);
```

**它不删任何东西**，只写一个字节。目标任务必须在循环里查：

```c
if (OSTaskDelReq(OS_PRIO_SELF) == OS_ERR_TASK_DEL_REQ) {
    /* 关外设、OSMutexPost、OSFlagDel、OSMemPut ... */
    OSTaskDel(OS_PRIO_SELF);
}
```

区别：`OSTaskDel` 是"别人闯进来拆你的房子"，`OSTaskDelReq` 是"敲门让你自己收拾东西走"。
前者不会释放资源，后者能。

## 2.6 `OSTaskChangePrio()` — `os_task.c:51`

```c
if (OSTCBPrioTbl[newprio] != (OS_TCB *)0) return (OS_ERR_PRIO_EXIST);  /* ① 新优先级必须空 */
if (oldprio == OS_PRIO_SELF) oldprio = OSTCBCur->OSTCBPrio;
ptcb = OSTCBPrioTbl[oldprio];                    /* ② 优先级 = 身份，这里就"定位到任务"了 */
if (ptcb == (OS_TCB *)0)     return (OS_ERR_PRIO);
if (ptcb == OS_TCB_RESERVED) return (OS_ERR_TASK_NOT_EXIST);
y_new = newprio >> 3u;  x_new = newprio & 0x07u;
bity_new = 1uL << y_new;  bitx_new = 1uL << x_new;
OSTCBPrioTbl[oldprio] = (OS_TCB *)0;             /* ③ 表：搬格子 */
OSTCBPrioTbl[newprio] = ptcb;
if ((OSRdyTbl[y_old] & bitx_old) != 0u) {        /* ④ 就绪位图：搬位（只在真就绪时） */
    OSRdyTbl[y_old] &= ~bitx_old;
    OSRdyGrp        |= bity_new;
    OSRdyTbl[y_new] |= bitx_new;
}
if (pevent != (OS_EVENT *)0) {                   /* ⑤ 等待位图：搬位（只在等事件时） */
    pevent->OSEventTbl[y_old] &= ~bitx_old;
    pevent->OSEventGrp        |= bity_new;
    pevent->OSEventTbl[y_new] |= bitx_new;
}
ptcb->OSTCBPrio = newprio;                       /* ⑥ TCB 里的派生字段全更新 */
ptcb->OSTCBY = y_new;  ptcb->OSTCBX = x_new;
ptcb->OSTCBBitY = bity_new;  ptcb->OSTCBBitX = bitx_new;
OS_Sched();
```

**四件事一处都不能漏**：优先级表、就绪位图、等待位图、TCB 派生字段。
漏第 ⑤ 项时，任务超时后被 `OS_EventTaskRemove` 用**旧的** `OSTCBBitX/Y` 去摘，
摘到的是别人那一位——这就是"改优先级引起的神秘死锁"的常见来源。

④ 里先用 `OSRdyTbl[y_old] & bitx_old` 判断，是因为任务可能在延时/等事件（不在就绪表），
这时不能往新位置写就绪位。

## 2.7 `OSTaskSuspend()` / `OSTaskResume()`

```c
/* OSTaskSuspend 关键段 */
ptcb->OSTCBStat |= OS_STAT_SUSPEND;              /* 挂起只是加一个状态位 */
if (ptcb->OSTCBPrio == OSTCBCur->OSTCBPrio) {    /* 挂自己 */
    OSRdyTbl[y] &= ~ptcb->OSTCBBitX;             /* 必须摘就绪位，否则自己回不来 */
    OS_Sched();
}
```

```c
/* OSTaskResume 关键段 */
if ((ptcb->OSTCBStat & OS_STAT_SUSPEND) != OS_STAT_SUSPEND) return (OS_ERR_TASK_NOT_SUSPENDED);
ptcb->OSTCBStat &= (INT8U)~OS_STAT_SUSPEND;      /* 清位 */
if (ptcb->OSTCBStat == OS_STAT_RDY) {            /* 没有别的等待位，才真的能跑 */
    if (ptcb->OSTCBDly == 0u) {
        OSRdyGrp |= ptcb->OSTCBBitY;             /* 放回就绪表 */
        OSRdyTbl[ptcb->OSTCBY] |= ptcb->OSTCBBitX;
    }
}
```

**挂起是"叠加"的**：`OS_STAT_SUSPEND` 和 `OS_STAT_Q` 可以同时成立。
所以恢复时必须同时检查"没有别的等待位"且"没有延时"，否则会出现任务在就绪表里却还在等事件。

本工程没用这两个 API——所有任务都是常驻的。

## 2.8 `OSTaskQuery()` — `os_task.c:1020`

```c
OS_ENTER_CRITICAL();
if (prio == OS_PRIO_SELF) prio = OSTCBCur->OSTCBPrio;
ptcb = OSTCBPrioTbl[prio];
if (ptcb == (OS_TCB *)0)     { OS_EXIT_CRITICAL(); return (OS_ERR_PRIO); }
if (ptcb == OS_TCB_RESERVED) { OS_EXIT_CRITICAL(); return (OS_ERR_TASK_NOT_EXIST); }
OS_MemCopy((INT8U *)p_task_data, (INT8U *)ptcb, sizeof(OS_TCB));   /* 就这一句 */
OS_EXIT_CRITICAL();
```

临界区内整块拷贝，所以拿到的是**一致快照**。注意错误码不统一：任务不存在返回 `OS_ERR_PRIO`，
优先级被互斥量占着才返回 `OS_ERR_TASK_NOT_EXIST`。

## 2.9 其余小函数

| 函数 | 实现要点 |
|---|---|
| `OSTaskStkChk(prio, &data)` | 从 `OSTCBStkBottom` 起数连续为 **0** 的字，`OSFree = n*4`，`OSUsed = (size-n)*4`。要求建任务时带 `OS_TASK_OPT_STK_CHK`，否则 `OS_ERR_TASK_OPT`。本工程全用 `OSTaskCreate`，所以调了只会返回错误 |
| `OSTaskRegGet/Set(prio, id, ...)` | 一句 `ptcb->OSTCBRegTbl[id]`，加临界区。`OS_ARG_CHK_EN=0` 时 `id` 越界不检查，会越界读写 TCB 之后的内存 |
| `OS_TaskReturn()` | 任务函数意外返回时的兜底：`OSTaskReturnHook()` → `OSTaskDel(OS_PRIO_SELF)`。**应用不该主动调** |
| `OS_TaskStkClr()` | 把栈区写 0，`OSTaskCreateExt` 的 `OS_TASK_OPT_STK_CLR` 用它，也是 `OSTaskStkChk` 能工作的前提 |

---

# 三、`os_mutex.c`

## 3.1 互斥量怎么复用 `OS_EVENT`

```c
pevent->OSEventType = OS_EVENT_TYPE_MUTEX;                                  /* = 4 */
pevent->OSEventCnt  = (INT16U)((INT16U)prio << 8u) | OS_MUTEX_AVAILABLE;    /* 高字节 PIP，低字节 0xFF */
pevent->OSEventPtr  = (void *)0;                                            /* 持锁 TCB，NULL = 空闲 */
```

```
OSEventCnt 的布局：
   bit15..8   PIP（优先级继承优先级，创建时定死，永不改变）
   bit7..0    0xFF = 没人持有
              否则 = 当前持有者的"原优先级"（被继承时用它在解锁时还原）
```

**一个 `INT16U` 存了两件事**。`OS_MUTEX_AVAILABLE` 就是 `0x00FF`（`os_mutex.c:39`）。

## 3.2 `OSMutexCreate()` — `os_mutex.c:170`

```c
if (prio >= OS_LOWEST_PRIO) { *perr = OS_ERR_PRIO_INVALID; return ((OS_EVENT *)0); }
OS_ENTER_CRITICAL();
if (OSTCBPrioTbl[prio] != (OS_TCB *)0) {          /* ① PIP 位置必须空 */
    OS_EXIT_CRITICAL();
    *perr = OS_ERR_PRIO_EXIST;                    /*    有任务/别的互斥量占着 */
    return ((OS_EVENT *)0);
}
OSTCBPrioTbl[prio] = OS_TCB_RESERVED;             /* ② 长期占位：这个优先级被"预定"了 */
pevent = OSEventFreeList;                         /* ③ 摘事件块 */
if (pevent == (OS_EVENT *)0) {
    OSTCBPrioTbl[prio] = (OS_TCB *)0;             /*    失败回滚 ② */
    *perr = OS_ERR_PEVENT_NULL;
    return (pevent);
}
OSEventFreeList = (OS_EVENT *)OSEventFreeList->OSEventPtr;
OS_EXIT_CRITICAL();
pevent->OSEventType = OS_EVENT_TYPE_MUTEX;
pevent->OSEventCnt  = (INT16U)((INT16U)prio << 8u) | OS_MUTEX_AVAILABLE;
pevent->OSEventPtr  = (void *)0;
OS_EventWaitListInit(pevent);
```

**② 是"PIP 不能和任务优先级重复"这条规则的来源**：这里把那个优先级格长期占成
`OS_TCB_RESERVED`，之后任何 `OSTaskCreate(..., pip)` 都会拿到 `OS_ERR_PRIO_EXIST`。
注意它和 `OSTaskCreate` 的临时占位是同一个技巧，区别是这里**永不释放**（直到 `OSMutexDel`）。

**为什么创建时检测不出 PIP 配错**：创建时还不知道谁会来抢锁。所以
`OS_ERR_PIP_LOWER` 只能在 `Pend/Post` 的运行时才发现——本工程因此加了编译期 `#error`。

## 3.3 `OSMutexAccept()` — `os_mutex.c:84`

```c
pip = (INT8U)(pevent->OSEventCnt >> 8u);
if ((pevent->OSEventCnt & OS_MUTEX_KEEP_LOWER_8) == OS_MUTEX_AVAILABLE) {
    pevent->OSEventCnt &= OS_MUTEX_KEEP_UPPER_8;        /* ① 低字节清 0 */
    pevent->OSEventCnt |= OSTCBCur->OSTCBPrio;          /* ② 低字节 = 自己的原优先级 */
    pevent->OSEventPtr  = (void *)OSTCBCur;             /* ③ 记下持有者 */
    if (OSTCBCur->OSTCBPrio <= pip) {                   /* ④ PIP 配错检测 */
        *perr = OS_ERR_PIP_LOWER;                       /*    但锁已经给出去了！ */
    } else {
        *perr = OS_ERR_NONE;
    }
    return (OS_TRUE);
}
*perr = OS_ERR_MUTEX_OWNER;                             /* 已被占用（或自己已持有） */
return (OS_FALSE);
```

**④ 是那个著名陷阱**：`OSTCBCur->OSTCBPrio <= pip` 时，锁**已经**记在自己名下了
（②③ 已经执行），函数却返回 `OS_ERR_PIP_LOWER`。调用者若只看 `err == OS_ERR_NONE`，
就不会 `Post`，锁永远在自己手里 → 自锁死。

`<=` 里的"等于"也中招：PIP 和任务优先级相同时同样返回错误。

## 3.4 `OSMutexPend()` — `os_mutex.c:414`

```c
pevent->OSEventCnt &= OS_MUTEX_KEEP_UPPER_8;            /* ① 低字节清 0 */
pevent->OSEventCnt |= OSTCBCur->OSTCBPrio;              /*   记下原优先级 */
pevent->OSEventPtr  = (void *)OSTCBCur;                 /*   记下持有者 */
if (OSTCBCur->OSTCBPrio <= pip) {                       /* ② 同样的陷阱 */
    *perr = OS_ERR_PIP_LOWER;
    ...
}
```

拿不到锁时的阻塞路径和队列完全一样：

```c
OSTCBCur->OSTCBStat |= OS_STAT_MUTEX;
OSTCBCur->OSTCBStatPend = OS_STAT_PEND_OK;
OSTCBCur->OSTCBDly = timeout;                /* 0 = 永久等 */
OS_EventTaskWait(pevent);                    /* 进等待表、出就绪表 */
OS_EXIT_CRITICAL();
OS_Sched();
/* 醒来后按 OSTCBStatPend 判断是拿到锁、被 abort 还是超时 */
```

## 3.5 `OSMutexPost()` — `os_mutex.c:572`

```c
pip  = (INT8U)(pevent->OSEventCnt >> 8u);                        /* 高字节 = PIP */
prio = (INT8U)(pevent->OSEventCnt & OS_MUTEX_KEEP_LOWER_8);      /* 低字节 = 持有者原优先级 */
if (OSTCBCur != (OS_TCB *)pevent->OSEventPtr) {                  /* ① 只有持有者能解锁 */
    return (OS_ERR_NOT_MUTEX_OWNER);
}
if (OSTCBCur->OSTCBPrio == pip) {
    OSMutex_RdyAtPrio(OSTCBCur, prio);                           /* ② 还原本任务优先级 */
}
OSTCBPrioTbl[pip] = OS_TCB_RESERVED;                             /* ③ 把 PIP 格子重新占住 */
if (pevent->OSEventGrp != 0u) {                                  /* ④ 有人在等 */
    prio = OS_EventTaskRdy(pevent, (void *)0, OS_STAT_MUTEX, OS_STAT_PEND_OK);
    pevent->OSEventCnt &= OS_MUTEX_KEEP_UPPER_8;                 /* ⑤ 新持有者的原优先级 */
    pevent->OSEventCnt |= prio;
    pevent->OSEventPtr  = OSTCBPrioTbl[prio];                    /*    新持有者 TCB */
    if (prio <= pip) {                                           /* ⑥ 又一个 PIP 配错点 */
        OS_Sched();
        return (OS_ERR_PIP_LOWER);
    }
    OS_Sched();
    return (OS_ERR_NONE);
}
pevent->OSEventCnt |= OS_MUTEX_AVAILABLE;                        /* ⑦ 没人等，标记空闲 */
pevent->OSEventPtr  = (void *)0;
```

**②③ 是对称的一对**：`Pend` 时若发生继承，本任务优先级被临时改成 `pip`、`OSTCBPrioTbl[pip]`
指向自己；解锁时必须先还原，再**把 `OSTCBPrioTbl[pip]` 重新占成 `OS_TCB_RESERVED`**，
否则那个格子会空着，别的任务就能抢走 PIP 号。

**⑤⑥ 是"锁直接转交给下一个等待者"**：不是先释放再让别人抢，而是当场指定下一个持有者，
所以不存在"释放瞬间被别人插队"的问题。这也是 `OSMutexPost` 内部要读 `OSTCBPrioTbl[prio]` 的原因。

## 3.6 `OSMutex_RdyAtPrio()` — `os_mutex.c:705`

```c
y = ptcb->OSTCBY;
OSRdyTbl[y] &= ~ptcb->OSTCBBitX;                 /* ① 先从"PIP 位"上摘掉 */
if (OSRdyTbl[y] == 0u) { OSRdyGrp &= ~ptcb->OSTCBBitY; }
ptcb->OSTCBPrio = prio;                          /* ② 改回原优先级 */
OSPrioCur      = prio;                           /* ③ 当前执行任务的优先级也改 */
ptcb->OSTCBY = prio >> 3u;  ptcb->OSTCBX = prio & 0x07u;
ptcb->OSTCBBitY = 1uL << ptcb->OSTCBY;
ptcb->OSTCBBitX = 1uL << ptcb->OSTCBX;
OSRdyGrp               |= ptcb->OSTCBBitY;       /* ④ 在"原优先级位"上重新就绪 */
OSRdyTbl[ptcb->OSTCBY] |= ptcb->OSTCBBitX;
OSTCBPrioTbl[prio]         = ptcb;               /* ⑤ 优先级表：原格子指向自己 */
```

这其实是 `OSTaskChangePrio` 的"特化版本"（只在自己身上用，且不碰等待位图）。
**③ `OSPrioCur = prio` 容易被忽略**：不更新它，`OS_Sched` 里
`OSPrioHighRdy != OSPrioCur` 的判断就会出错，可能漏掉一次该发生的切换。

## 3.7 `OSMutexDel()` — `os_mutex.c:271`

```c
if (opt == OS_DEL_NO_PEND && pevent->OSEventGrp != 0u) return OS_ERR_TASK_WAITING;
while (pevent->OSEventGrp != 0u) {                 /* ALWAYS 模式下把所有等待者唤醒 */
    OS_EventTaskRdy(pevent, (void *)0, OS_STAT_MUTEX, OS_STAT_PEND_ABORT);
}
OSTCBPrioTbl[pip] = (OS_TCB *)0;                   /* ① 释放 PIP 占位 */
pevent->OSEventType = OS_EVENT_TYPE_UNUSED;        /* ② 块标记未使用 */
pevent->OSEventPtr  = OSEventFreeList;             /* ③ 塞回事件块空闲链 */
OSEventFreeList     = pevent;
OS_Sched();
```

删互斥量时**不会**把锁"还给"某个持有者——所以只在确定没人持有、没人在等时才该删。

---

# 四、`os_q.c`

## 4.1 `OS_QInit()` — `os_q.c:865`

```c
OS_MemClr(&OSQTbl[0], sizeof(OSQTbl));               /* 4 个队列块清零 */
for (ix = 0u; ix < (OS_MAX_QS - 1u); ix++) {
    pq1->OSQPtr = pq2;                               /* 借 OSQPtr 串空闲链 */
}
pq1->OSQPtr = (OS_Q *)0;
OSQFreeList = &OSQTbl[0];
```

和 TCB/事件块完全同一个模式。注意 `sizeof(OSQTbl)` 是 4 个块的总字节数，
所以 `OS_MemClr` 之后每个块的 `OSQPtr` 都是 0，再逐个赋成下一个块地址。

## 4.2 `OSQCreate()` — `os_q.c:125`

```c
if (size == 0u) { *perr = OS_ERR_Q_SIZE; return ((OS_EVENT *)0); }
OS_ENTER_CRITICAL();
pevent = OSEventFreeList;                            /* ① 先要事件块 */
if (OSEventFreeList != (OS_EVENT *)0) {
    OSEventFreeList = (OS_EVENT *)OSEventFreeList->OSEventPtr;
}
OS_EXIT_CRITICAL();
if (pevent != (OS_EVENT *)0) {
    OS_ENTER_CRITICAL();
    pq = OSQFreeList;                                /* ② 再要队列块 */
    if (pq != (OS_Q *)0) {
        OSQFreeList    = OSQFreeList->OSQPtr;
        OS_EXIT_CRITICAL();
        pq->OSQStart   = start;                      /* ③ 填环形缓冲 */
        pq->OSQEnd     = &start[size];               /*    末尾 = start + size（注意不是 size-1） */
        pq->OSQIn      = start;
        pq->OSQOut     = start;
        pq->OSQSize    = size;
        pq->OSQEntries = 0u;
        pevent->OSEventType = OS_EVENT_TYPE_Q;
        pevent->OSEventCnt  = 0u;
        pevent->OSEventPtr  = pq;                    /* ④ 事件块指向队列块 */
        OS_EventWaitListInit(pevent);
    } else {                                         /* ② 失败 */
        pevent->OSEventPtr = (void *)OSEventFreeList; /*   把事件块还回去 */
        OSEventFreeList    = pevent;
        OS_EXIT_CRITICAL();
        pevent = (OS_EVENT *)0;
    }
}
return (pevent);
```

**两级池串联**：`OS_EVENT` 管"谁在等"，`OS_Q` 管"数据在哪儿"。两个都要拿到才能建成功，
失败的路径必须回滚先拿到的那个（`os_q.c:170-175` 那四行）。

`OSQEnd = &start[size]` —— 注意指向的是**最后一个元素的下一格**，所以判越界用
`if (pq->OSQIn == pq->OSQEnd)`，不是 `== &start[size-1]`。

## 4.3 `OSQAccept()` — `os_q.c:61`（不阻塞取）

```c
if (pevent->OSEventType != OS_EVENT_TYPE_Q) { *perr = OS_ERR_EVENT_TYPE; return ((void *)0); }
OS_ENTER_CRITICAL();
pq = (OS_Q *)pevent->OSEventPtr;
if (pq->OSQEntries > 0u) {
    pmsg = *pq->OSQOut++;                  /* ① 取队首，游标前进 */
    pq->OSQEntries--;
    if (pq->OSQOut == pq->OSQEnd) {        /* ② 绕回 */
        pq->OSQOut = pq->OSQStart;
    }
    *perr = OS_ERR_NONE;
} else {
    *perr = OS_ERR_Q_EMPTY;                /* ③ 空：返回 NULL，不阻塞、不进等待表 */
    pmsg  = (void *)0;
}
OS_EXIT_CRITICAL();
return (pmsg);
```

**`Accept` 系列不碰等待位图**。这就是本工程 `s_sample_q` 的 `OSEventTbl` 永远全 0 的原因。

## 4.4 `OSQPost()` / `OSQPostOpt()` — `os_q.c:594` / `:729`

`OSQPost(pevent, pmsg)` 就是 `OSQPostOpt(pevent, pmsg, OS_POST_OPT_NONE)`。

```c
OS_ENTER_CRITICAL();
if (pevent->OSEventGrp != 0x00u) {                 /* ① 有人在等 → 直接交给等待者 */
    if ((opt & OS_POST_OPT_BROADCAST) != 0x00u) {
        while (pevent->OSEventGrp != 0u) {
            (void)OS_EventTaskRdy(pevent, pmsg, OS_STAT_Q, OS_STAT_PEND_OK);
        }
    } else {
        (void)OS_EventTaskRdy(pevent, pmsg, OS_STAT_Q, OS_STAT_PEND_OK);  /* 最高优先级那个 */
    }
    OS_EXIT_CRITICAL();
    if ((opt & OS_POST_OPT_NO_SCHED) == 0u) { OS_Sched(); }
    return (OS_ERR_NONE);
}
pq = (OS_Q *)pevent->OSEventPtr;                   /* ② 没人等 → 入队 */
if (pq->OSQEntries >= pq->OSQSize) {
    OS_EXIT_CRITICAL();
    return (OS_ERR_Q_FULL);                        /*    满了，直接失败，不阻塞 */
}
*pq->OSQIn++ = pmsg;                               /* ③ 写到入队位置 */
if (pq->OSQIn == pq->OSQEnd) { pq->OSQIn = pq->OSQStart; }   /* ④ 绕回 */
pq->OSQEntries++;
OS_EXIT_CRITICAL();
return (OS_ERR_NONE);
```

**两个关键点**：

1. **有人在等时，消息不进队列**，直接塞进等待者的 `OSTCBMsg`（③④ 被跳过）。
   所以"队列深度"只在消费者不阻塞（如 `Accept`）时才有意义。
2. **`OSQPost` 从不阻塞**。满了返回 `OS_ERR_Q_FULL`。本工程的采样任务正是靠这点不被拖住
   （`sampler.c:179` 的注释）。

`OSQPostFront` 从队头插（`--OSQOut`），`OSQPostOpt` 的 `OS_POST_OPT_BROADCAST` 一次唤醒所有等待者，
`OS_POST_OPT_NO_SCHED` 跳过 `OS_Sched`（批量投递时减少切换）。

## 4.5 `OSQPend()` — `os_q.c:401`（阻塞取）

```c
if (OSIntNesting > 0u)   { *perr = OS_ERR_PEND_ISR;    return ((void *)0); }
if (OSLockNesting > 0u)  { *perr = OS_ERR_PEND_LOCKED; return ((void *)0); }
OS_ENTER_CRITICAL();
pq = (OS_Q *)pevent->OSEventPtr;
if (pq->OSQEntries > 0u) {                          /* ① 有现成消息，直接取走，不阻塞 */
    pmsg = *pq->OSQOut++;
    pq->OSQEntries--;
    if (pq->OSQOut == pq->OSQEnd) pq->OSQOut = pq->OSQStart;
    OS_EXIT_CRITICAL();
    *perr = OS_ERR_NONE;
    return (pmsg);
}

OSTCBCur->OSTCBStat    |= OS_STAT_Q;                 /* ② 标记"我在等队列" */
OSTCBCur->OSTCBStatPend = OS_STAT_PEND_OK;
OSTCBCur->OSTCBDly      = timeout;                   /* ③ 0 = 永久等，不是"不等待" */
OS_EventTaskWait(pevent);                            /* ④ 进等待表、出就绪表 */
OS_EXIT_CRITICAL();
OS_Sched();                                          /* ⑤ 切走 */
OS_ENTER_CRITICAL();
switch (OSTCBCur->OSTCBStatPend) {
    case OS_STAT_PEND_OK:    pmsg = OSTCBCur->OSTCBMsg; *perr = OS_ERR_NONE;        break;
    case OS_STAT_PEND_ABORT: pmsg = (void *)0;          *perr = OS_ERR_PEND_ABORT;  break;
    case OS_STAT_PEND_TO:                                                          /* ⑥ */
    default:                 OS_EventTaskRemove(OSTCBCur, pevent);                 /*   超时：这里才摘等待表 */
                             pmsg = (void *)0;          *perr = OS_ERR_TIMEOUT;    break;
}
OSTCBCur->OSTCBStat     = OS_STAT_RDY;               /* ⑦ 清干净 */
OSTCBCur->OSTCBStatPend = OS_STAT_PEND_OK;
OSTCBCur->OSTCBEventPtr = (OS_EVENT *)0;
OSTCBCur->OSTCBMsg      = (void *)0;
OS_EXIT_CRITICAL();
return (pmsg);
```

**⑥ 是这版一个容易误解的地方**：超时时 `OSTimeTick` 只把状态位改成 `OS_STAT_PEND_TO`
并把任务放回就绪表，**不摘等待表**；摘除由这里的 `OS_EventTaskRemove` 完成。
所以"tick 里把任务从等待表删掉"这种说法在这版是错的。

**③ `timeout = 0` 是永久等**。本工程 `sampler.c:456` 的注释专门提醒这一点，
所以消费者用 `OSQAccept` 而不是 `OSQPend`。

**⑦ 的清理不能省**：`OSTCBEventPtr` 不清，下次超时会去摘一个已经不对的事件。

## 4.6 其余

| 函数 | 实现要点 |
|---|---|
| `OSQFlush(pevent)` | `OSQIn = OSQOut = OSQStart; OSQEntries = 0`，不通知任何人 |
| `OSQPendAbort(pevent, opt, perr)` | 把等待者用 `OS_EventTaskRdy(..., OS_STAT_PEND_ABORT)` 唤醒，区别是它们拿到 `OS_ERR_PEND_ABORT` |
| `OSQDel(pevent, opt, perr)` | `NO_PEND` 有人在等就拒绝；`ALWAYS` 先 abort 所有等待者再还块 |
| `OSQQuery(pevent, &data)` | 在临界区里拷 `OSQEntries/OSQSize/OSMsg` 和等待位图，快照 |

---

# 五、`os_time.c`

## 5.1 `OSTimeDly(ticks)` — `os_time.c:44`

```c
if (OSIntNesting > 0u)  return;                     /* ① ISR 里不能延时 */
if (OSLockNesting > 0u) return;                     /* ② 锁调度时不能延时 */
if (ticks > 0u) {                                   /* ③ 传 0 什么也不做 */
    OS_ENTER_CRITICAL();
    y = OSTCBCur->OSTCBY;
    OSRdyTbl[y] &= ~OSTCBCur->OSTCBBitX;            /* ④ 摘就绪位 */
    if (OSRdyTbl[y] == 0u) { OSRdyGrp &= ~OSTCBCur->OSTCBBitY; }
    OSTCBCur->OSTCBDly = ticks;                     /* ⑤ 交给 tick 递减 */
    OS_EXIT_CRITICAL();
    OS_Sched();                                     /* ⑥ 切走 */
}
```

**④ 只摘自己的就绪位、不做任何链表操作**。`OSTimeTick` 扫描的是 `OSTCBList`（全部 TCB），
不是就绪表，所以延时中的任务不需要挂在任何"延时链"上。

`OSTaskSuspend` 里的"挂自己"是同一段代码的手写版——因为 `OS_Sched()` 之后自己不会再回来执行
剩下的语句。

## 5.2 `OSTimeDlyHMSM(h, m, s, ms)` — `os_time.c:99`

```c
if (OSIntNesting > 0u) return (OS_ERR_TIME_DLY_ISR);
if (minutes > 59u)  return (OS_ERR_TIME_INVALID_MINUTES);
if (seconds > 59u)  return (OS_ERR_TIME_INVALID_SECONDS);
if (ms > 999u)      return (OS_ERR_TIME_INVALID_MS);
ticks = ((INT32U)hours * 3600uL + (INT32U)minutes * 60uL + (INT32U)seconds)
        * (INT32U)OS_TICKS_PER_SEC + (INT32U)OS_TICKS_PER_SEC * ((INT32U)ms + 500uL) / 1000uL;
                                                     /* ① 毫秒四舍五入到 tick */
if (ticks > 0u) { OSTimeDly(ticks); return (OS_ERR_NONE); }
return (OS_ERR_TIME_ZERO_DLY);
```

**① 那个 `+500` 是四舍五入**：`OS_TICKS_PER_SEC=1000` 时 `ms` 正好等于 tick 数；
如果 tick 频率是 100 Hz，`HMSM(0,0,0,4)` 会算成 0 tick 并返回 `OS_ERR_TIME_ZERO_DLY`。

## 5.3 `OSTimeDlyResume(prio)` — `os_time.c:162`

```c
ptcb = OSTCBPrioTbl[prio];
if (ptcb == (OS_TCB *)0)     return (OS_ERR_TASK_NOT_EXIST);
if (ptcb == OS_TCB_RESERVED) return (OS_ERR_TASK_NOT_EXIST);
if (ptcb->OSTCBDly == 0u)    return (OS_ERR_TIME_NOT_DLY);   /* ① 不在延时 */
ptcb->OSTCBDly = 0u;
if ((ptcb->OSTCBStat & OS_STAT_PEND_ANY) != OS_STAT_RDY) {
    ptcb->OSTCBStat     &= ~OS_STAT_PEND_ANY;
    ptcb->OSTCBStatPend  = OS_STAT_PEND_TO;                  /* ② 当作"超时"处理 */
} else {
    ptcb->OSTCBStatPend  = OS_STAT_PEND_OK;
}
if ((ptcb->OSTCBStat & OS_STAT_SUSPEND) == OS_STAT_RDY) {
    OSRdyGrp               |= ptcb->OSTCBBitY;               /* ③ 放回就绪表 */
    OSRdyTbl[ptcb->OSTCBY] |= ptcb->OSTCBBitX;
    OS_Sched();
}
```

**②** 说明这个函数也能"提前结束别人对事件的等待"，而且用 `OS_STAT_PEND_TO` 让对方的
`OSQPend` 走到超时分支（进而自己摘等待表）。这是个被低估的调试手段：任务卡在等队列上时，
可以 `OSTimeDlyResume` 把它踢下来。

## 5.4 `OSTimeGet()` / `OSTimeSet()`

```c
INT32U OSTimeGet (void) { OS_ENTER_CRITICAL(); ticks = OSTime; OS_EXIT_CRITICAL(); return ticks; }
void   OSTimeSet (INT32U ticks) { OS_ENTER_CRITICAL(); OSTime = ticks; OS_EXIT_CRITICAL(); }
```

32 位、1 kHz，约 49.7 天回绕。本工程的时间戳不用它——采样任务用 DWT 周期计数器
（`DWT_NowUs()`），精度比 1 ms tick 高，且不受任务被抢占影响。

---

# 六、移植层

## 6.1 `OS_CPU_SR_Save()` / `OS_CPU_SR_Restore()` — `os_cpu_a.S:79` / `:88`

```asm
OS_CPU_SR_Save:                          /* 返回旧 PRIMASK，同时关中断 */
    mrs  r0, primask
    cpsid i
    bx   lr

OS_CPU_SR_Restore:                       /* 恢复 PRIMASK */
    msr  primask, r0
    bx   lr
```

`OS_CRITICAL_METHOD 3`（`Ports/os_cpu.h:75`）：`OS_ENTER_CRITICAL()` 展开成
`{cpu_sr = OS_CPU_SR_Save();}`，`OS_EXIT_CRITICAL()` 展开成 `{OS_CPU_SR_Restore(cpu_sr);}`。
**保存旧值**才能支持临界区嵌套。

注意这是"关中断"，不是"关调度"。`OSSchedLock` 才是关调度。

## 6.2 `OSStartHighRdy()` — `os_cpu_a.S:102`

```asm
OSStartHighRdy:
    ldr r0, =NVIC_SYSPRI14 ; ldr r1, =NVIC_PENDSV_PRI ; strb r1,[r0]  /* ① PendSV 优先级设最低 */
    movs r0, #0 ; msr psp, r0                                        /* ② PSP = 0：首次切换标记 */
    ldr r0, =OSRunning ; movs r1, #1 ; strb r1,[r0]                  /* ③ OSRunning = TRUE */
    ldr r0, =NVIC_INT_CTRL ; ldr r1, =NVIC_PENDSVSET ; str r1,[r0]   /* ④ 触发 PendSV */
    cpsie i
OSStartHang:
    b OSStartHang                                                    /* 永不返回 */
```

② 是关键设计：PendSV 里用 `cbz r0, PendSV_restore` 判断"没有旧任务要保存"，
**第一切换和后续切换共用同一段代码**。

## 6.3 `OSCtxSw()` / `OSIntCtxSw()` — `os_cpu_a.S:129` / `:143`

```asm
OSCtxSw:
OSIntCtxSw:
    ldr r0, =NVIC_INT_CTRL ; ldr r1, =NVIC_PENDSVSET ; str r1,[r0]
    bx  lr
```

两个函数内容完全一样，只是命名区分为"任务级"和"中断级"。**它们只置挂起位**，
不保存任何寄存器——真正的保存/恢复在 PendSV 里做。

这是 Cortex-M 上的标准做法：任务级和中断级的切换差别只在于"中断退出时硬件已经入过栈"，
而 PendSV 反正也要用 PSP 重新定位，所以不需要两套代码。

## 6.4 `OS_CPU_PendSVHandler()` — `os_cpu_a.S:164`

```asm
    cpsid i                                 /* ① 切换期间关中断 */
    mrs   r0, psp
    cbz   r0, PendSV_restore                /* ② 首次切换直接去恢复 */
#if defined(__ARM_FP)
    vstmdb r0!, {s16-s31}                   /* ③ 保存 callee-saved 的 VFP 寄存器 */
#endif
    subs  r0, r0, #4                        /* ④ 对齐字 */
    stmdb r0!, {r4-r11, lr}                 /*    保存 R4-R11 + EXC_RETURN */
    ldr   r1, =OSTCBCur ; ldr r1,[r1]
    str   r0, [r1]                          /* ⑤ OSTCBCur->OSTCBStkPtr = SP */

PendSV_restore:
    push  {lr} ; ldr r0,=OSTaskSwHook ; blx r0 ; pop {lr}   /* ⑥ 钩子，用 push/pop 保护 EXC_RETURN */
    ldr   r0,=OSPrioCur ; ldr r1,=OSPrioHighRdy ; ldrb r2,[r1] ; strb r2,[r0]   /* ⑦ */
    ldr   r0,=OSTCBCur ; ldr r1,=OSTCBHighRdy ; ldr r2,[r1] ; str  r2,[r0]
    ldr   r0, [r2]                          /* ⑧ 新任务的栈顶（指向 R4） */
    ldmia r0!, {r4-r11, lr}                 /*    恢复 R4-R11，同时取到该任务的 EXC_RETURN */
    adds  r0, r0, #4                        /*    跳过对齐字 */
#if defined(__ARM_FP)
    vldmia r0!, {s16-s31}                   /* ⑨ 恢复 S16-S31 */
#endif
    msr   psp, r0
    cpsie i
    bx    lr                                /* ⑩ 异常返回，硬件按 lr 的 FTYPE 恢复剩下部分 */
```

保存顺序（高 → 低地址）：S16-S31 → 对齐字 → `{R4-R11, lr}`。
**恢复顺序必须完全对称**：`{R4-R11, lr}` → 跳过对齐字 → S16-S31。

③ 固定保存 S16-S31、不判断 `EXC_RETURN.FTYPE` 的原因：判断分支要在"还不知道 incoming 任务
帧里有没有 S16-S31 段"的情况下先定位 R4-R11，而这个位置本身取决于有没有那一段——
逻辑上绕不开。固定保存的代价是软浮点/无浮点任务多存 64 字节。

⑩ `bx lr` 里 `lr` 装的是**被恢复的那个任务的** `EXC_RETURN`，所以硬件知道该不该额外恢复
S0-S15/FPSCR（任务跑过浮点后，它的 FTYPE 会变成 0）。

## 6.5 SysTick：`app/stm32f4xx_it.c:21`

```c
void SysTick_Handler(void)
{
    HAL_IncTick();      /* 让 HAL_GetTick/HAL_Delay 还能用（本项目很少用） */
    OSIntEnter();
    OSTimeTick();
    OSIntExit();        /* 里面判断是否触发 PendSV */
}
```

`Ports/os_cpu_c.c:355` 那个 `OS_CPU_SysTickHandler` 被 `#if 0` 掉了，实际由工程自己的
中断文件提供。`PendSV_Handler` 由 `os_cpu_a.S` 的强符号 `OS_CPU_PendSVHandler` 接管，
所以 `stm32f4xx_it.c` 里不再定义。

---

# 七、`os_dbg.c`：给调试器用的常量表

`OSDebugEn = 0`（`os_cfg.h:33`）时 `os_dbg.c` 里所有变量都还是编译进去的常量
（`OS_COMPILER_OPT const`），作用是**给 uC/OS-View 或你的调试器提供结构体大小和偏移**：

```c
INT16U const OSRdyTblSize  = OS_RDY_TBL_SIZE;          /* 就绪表字节数 */
INT16U const OSTCBPrioTblMax = OS_LOWEST_PRIO + 1;     /* 优先级表项数 */
INT32U const OSTCBSize     = sizeof(OS_TCB);           /* TCB 字节数 */
INT16U const OSTCBTblSize  = OS_MAX_TASKS + OS_N_SYS_TASKS;
```

本工程没用 uC/OS-View，所以这些常量只是白占几十字节 Flash。
`tools/verify.sh` 走的是另一条路：直接从 map/ELF 里取符号地址，再按硬编码偏移读字段。

---

# 八、本工程的调用链总表

把上面这些函数串起来，就是本工程实际运行的路径：

```
启动
  Board_Init → [EARLY..PRE_KERNEL_2] 各 SYS_INIT 条目
  OSInit
     ├─ OS_InitTCBList / OS_InitEventList / OS_QInit    建池
     └─ OS_InitTaskIdle / OS_InitTaskStat               建 63 / 62
  sys_init_run_level(POST_KERNEL)
     ├─ app_ctrl_init  → OSMutexCreate(5)   [app.c:91]
     ├─ Sampler_Init   → OSMutexCreate(1) + OSQCreate(32) + 4×OSTaskCreate  [sampler.c:553]
     └─ Ui_Init        → OSTaskCreate(5) + OSTaskCreate(7)                 [ui.c:715]
  OSStart
     ├─ OS_SchedNew → OSTCBPrioTbl[] → OSStartHighRdy（PSP=0）→ PendSV
     └─ PendSV 恢复采样任务（优先级 2）开始跑

运行中
  采样任务 2/3/4：OSMutexPend(1) → 传感器 → OSMutexPost(1) → OSQPost
  输出任务 8：  OSTimeDly(50) → OSQAccept 抽干 → 打印
  LED/按键：    OSMutexPend(5) → 拷 s_ctrl → OSMutexPost(5)
  SysTick 每 1 ms：OSIntEnter → OSTimeTick（递减所有 OSTCBDly）→ OSIntExit
```

## 会"能编译、一上板就崩"的清单

| 约束 | 违反后果 | 位置 |
|---|---|---|
| PendSV 保存 S16-S31 ↔ `OSTaskStkInit` 预留 16 字 | 栈错位，HardFault | `os_cpu_a.S` ↔ `os_cpu_c.c:239` |
| 软件帧要有对齐字、8 字节栈对齐 | 浮点指令访问未对齐栈，异常 | `os_cpu_c.c:252` |
| 初始 `EXC_RETURN = 0xFFFFFFFD` | 切进去就崩 | `os_cpu_c.c:253` |
| PIP 必须比所有使用者优先级高、且不与任务优先级重复 | `OS_ERR_PIP_LOWER` → 锁泄漏 → 自锁死 | `app.c:32`、`sampler.c:44-60` |
| `OSIntEnter/OSIntExit` 成对、`OSIntNesting` 归零才切 | 切换时机错乱 | `stm32f4xx_it.c:21` |
| 互斥量/队列必须在 `OSInit()` 之后创建 | `OS_ERR_PEVENT_NULL`，句柄是 NULL | `app.c:98`、`sampler.c:590` |
| `OSQPost` 只存指针，不能投递栈变量地址 | 消息内容随机 | `sampler.c:141` |
| `timeout = 0` 是永久等 | 消费者永久阻塞 | `sampler.c:456` |
| `OSTaskStkChk` 需要 `OSTaskCreateExt` + `OS_TASK_OPT_STK_CHK` | 只返回 `OS_ERR_TASK_OPT` | `os_task.c:900` |
| `SYS_INIT` 的 `level`/`prio` 写法固定 | 不报错，条目被链接脚本漏掉 | `device/README.md` |
