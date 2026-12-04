os_task.c：这个里面不涉及调度

关于ucos的线程优先级这一关，可以了解到一个任务只对应一个优先级，不存在同一优先级下的多个任务，一共有64个优先级，这64个任务可以通过OSTCBPrioTbl[OS_LOWEST_PRIO + 1u]; 这个链表进行查询
不过吗，分为了8组，一组8个，使用了位图

```
INT8U OS_TASKChangePrio(INIT8_U oldprio, INIT8Uprio); 这里的设计很巧妙，你可以看到并没有传入线程控制块TCB，但是因为每个线程都有唯一优先级的，所以根据这个就已经得出了对应的了，代码如下：


ptcb = OSTCBPrioTbl[oldprio];              // 1. 找出任务

OSTCBPrioTbl[oldprio] = (OS_TCB *)0;       // 2. 表：腾出旧格子
OSTCBPrioTbl[newprio] = ptcb;              //    占领新格子

if (任务就绪) {                             // 3. 就绪位图：搬到新的 y/x 位
    OSRdyTbl[y_old] &= ~bitx_old;
    OSRdyGrp        |= bity_new;
    OSRdyTbl[y_new] |= bitx_new;
}
if (任务正在等事件) {                       //    等待位图同样搬
    pevent->OSEventTbl[y_old] &= ~bitx_old;
    ...
}

ptcb->OSTCBPrio = newprio;                 // 4. TCB 里缓存的派生字段全更新
ptcb->OSTCBY    = y_new;
ptcb->OSTCBX    = x_new;
ptcb->OSTCBBitY = bity_new;
ptcb->OSTCBBitX = bitx_new;

OS_Sched();                                // 优先级变了，可能该换人了


typedef unsigned int   OS_STK;                   /* Each stack entry is 32-bit wide                    */
INT8U OSTaskCreate(void (*task)(void *p_arg), void *p_arg, OS_STK *ptos, INT8U prio);
其实就是填充了一下任务控制块(OS_TCBInit()),初始化栈空间（OS_TaskStkInit()）




INT8U  OSTaskCreateExt (void   (*task)(void *p_arg),
                        void    *p_arg,
                        OS_STK  *ptos,
                        INT8U    prio,
                        INT16U   id,
                        OS_STK  *pbos,
                        INT32U   stk_size,
                        void    *pext,
                        INT16U   opt)
和上面一样，不过多了一些功能

删除一个任务
INT8U  OSTaskDel (INT8U prio)
INT8U  OSTaskDelReq (INT8U prio)



INT8U  OSTaskNameGet (INT8U    prio,
                      INT8U  **pname,
                      INT8U   *perr)




void  OSTaskNameSet (INT8U   prio,
                     INT8U  *pname,
                     INT8U  *perr)


INT8U  OSTaskResume (INT8U prio)

* Description: This function is called to resume a previously suspended task.  This is the only call that
*              will remove an explicit task suspension.




检查一下某个任务的的的栈空间使用情况,一般不需要，调试的时候用

INT8U  OSTaskStkChk (INT8U         prio,
                     OS_STK_DATA  *p_stk_data









INT8U  OSTaskSuspend (INT8U prio)





不参与实际运行，只是诊断用的，就是是生成了一个快照
INT8U  OSTaskQuery (INT8U    prio,
                    OS_TCB  *p_task_data)
{
    OS_MemCopy((INT8U *)p_task_data, (INT8U *)ptcb, sizeof(OS_TCB));//就这一个核心
}
//下面都用的很少
INT32U  OSTaskRegGet (INT8U   prio,
                      INT8U   id,
                      INT8U  *perr)
void  OSTaskRegSet (INT8U    prio,
                    INT8U    id,
                    INT32U   value,
                    INT8U   *perr)
void  OS_TaskReturn (void)
//清理一个任务的栈空间
void  OS_TaskStkClr (OS_STK  *pbos,

                     INT32U   size,
                     INT16U   opt)




```







ipc相关
```
acacvav


OS_EVENT IPC通信共用的一个机制
typedef  INT8U    OS_PRIO;
#define  OS_EVENT_TBL_SIZE ((OS_LOWEST_PRIO) / 8u + 1u) /* Size of event table                         */
typedef struct os_event {
    INT8U    OSEventType;                    /* 事件控制块的类型（见 OS_EVENT_TYPE_xxxx） */
    void    *OSEventPtr;                     /* 指向消息本体或队列结构体 */
    INT16U   OSEventCnt;                     /* 信号量计数（其他类型不用） */
    OS_PRIO  OSEventGrp;                     /* 等待该事件的任务所在的组 */
    OS_PRIO  OSEventTbl[OS_EVENT_TBL_SIZE];  /* 等待该事件的任务位图 */  这个和当前的实际任务数量有关，并且呢一个任务对应着一个格子，这个是一个二元数组，分为OS_EVENT_TBL_SIZE行，8列，每个任务对应自己的位置，当然这是一个事件对应所有的任务啊
#if OS_EVENT_NAME_EN > 0u
    INT8U   *OSEventName;                    /* 事件名（调试用） */
#endif
} OS_EVENT;
/*这里可以体现这个共用
*********************************************************************************************************
*                                        OS_EVENT types
*********************************************************************************************************
*/
#define  OS_EVENT_TYPE_UNUSED           0u
#define  OS_EVENT_TYPE_MBOX             1u
#define  OS_EVENT_TYPE_Q                2u
#define  OS_EVENT_TYPE_SEM              3u
#define  OS_EVENT_TYPE_MUTEX            4u
#define  OS_EVENT_TYPE_FLAG             5u

#define  OS_TMR_TYPE                  100u  /* Used to identify Timers ...                             */
                                            /* ... (Must be different value than OS_EVENT_TYPE_xxx)    */

OS_EXT  OS_EVENT         *OSEventFreeList;          /* Pointer to list of free EVENT control blocks    */
OS_EXT  OS_EVENT          OSEventTbl[OS_MAX_EVENTS];/* Table of EVENT control blocks                   */


```



消息队列 os_q.c  消息队列是一个环形缓冲区，有两个全局通用的，
```
OS_EXT  OS_Q             *OSQFreeList;              /* Pointer to list of free QUEUE control blocks    */
OS_EXT  OS_Q              OSQTbl[OS_MAX_QS];        /* Table of QUEUE control blocks                   */
```

说明了一共有多少队列可以供给使用，以及还剩多少消息队列可以使用，消息队列之间都是用链表连接的


```
核心是这个 
typedef struct os_q {
    struct os_q  *OSQPtr;      /* 指向空闲队列控制块链表中的下一个 */
    void        **OSQStart;    /* 队列数据区的起始地址 */
    void        **OSQEnd;      /* 队列数据区的结束地址 */
    void        **OSQIn;       /* 下一条消息要插入的位置 */
    void        **OSQOut;      /* 下一条消息要被取出的位置 */
    INT16U        OSQSize;     /* 队列容量（最多能存几条） */
    INT16U        OSQEntries;  /* 队列里当前有几条消息 */
} OS_Q;//就是一个环形缓冲区的概念
typedef struct os_q_data {
    void    *OSMsg;                              /* 下一条将被取出的消息 */
    INT16U   OSNMsgs;                           /* 队列中消息条数 */
    INT16U   OSQSize;                            /* 队列容量 */
    OS_PRIO  OSEventTbl[OS_EVENT_TBL_SIZE];      /* 正在等这个队列的任务位图 */
    OS_PRIO  OSEventGrp;                         /* 上述位图的组标志 */
} OS_Q_DATA;//这个表其实实际是为了调试准备的


OS_EXT  OS_Q             *OSQFreeList;              /* Pointer to list of free QUEUE control blocks    */
OS_EXT  OS_Q              OSQTbl[OS_MAX_QS];        /* Table of QUEUE control blocks                   */
void  OS_QInit (void)
分为了，OS_MAX_QS = 1 与OS_MAX_QS >1 两个阵营
不过都是在OSQFreeList以及OSQTbl上面设初值罢了

OS_EVENT  *OSQCreate (void    **start,
                      INT16U    size)
从OSQFreeList里面取出一个OS_Q消息队列控制块


void  *OSQAccept (OS_EVENT  *pevent,
                  INT8U     *perr)







```
```








