os_task.c

关于ucos的线程优先级这一关，可以了解到一个任务只对应一个优先级，不存在同一优先级下的多个任务，一共有64个优先级，这64个任务可以通过OSTCBPrioTbl[OS_LOWEST_PRIO + 1u]; 这个链表进行查询


```
OS_TASKChangePrio(INIT8_U oldprio, INIT8Uprio)



```
