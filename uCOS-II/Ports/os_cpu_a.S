/********************************************************************************************************
*                                               uC/OS-II
*                                         The Real-Time Kernel
*
*                               (c) Copyright 1992-2006, Micrium, Weston, FL
*                                          All Rights Reserved
*
*                                        ARM Cortex-M4 (ARMv7-M) Port
*
* File      : os_cpu_a.S
* Version   : V2.86
* By        : Jean J. Labrosse / Brian Nagel
*
* For       : ARMv7-M Cortex-M4 (also valid for Cortex-M3)
* Mode      : Thumb2
* Toolchain : GNU arm-none-eabi-gcc (GAS syntax)
*
* Note(s)   : 1) This file is the GNU as translation of the original IAR/Keil
*                OS_CPU_A.ASM shipped by Micrium.
*             2) 浮点上下文：编译选项决定是否需要保存 VFP 寄存器。
*                -mfloat-abi=hard（__ARM_FP 已定义）时，软件帧里固定保存 S16-S31。
*                S0-S15 与 FPSCR 由硬件在异常入栈时自动保存（见下面 PendSV 的说明）。
*
* --------------------------------------------------------------------------------------------------------
* 每个任务栈的布局（低地址在上，栈向低地址生长）：
*
*   -mfloat-abi=hard 时：
*       [ R4-R11  :  8 字 ]   ← 本文件的 PendSV 保存/恢复（最低地址）
*       [ EXC_RETURN : 1 字]  ← 该任务自己的 EXC_RETURN，恢复时装回 LR
*       [ 对齐字   :  1 字 ]  ← 让软件帧为偶数个字，保持 8 字节栈对齐（AAPCS 要求）
*       [ S16-S31 : 16 字 ]   ← 本文件的 PendSV 保存/恢复（callee-saved 的 VFP 寄存器）
*       ---- 以下为硬件异常帧 ----
*       [ R0 R1 R2 R3 R12 LR PC xPSR : 8 字 ]
*       [ S0-S15 + FPSCR + 保留 : 18 字 ]  ← 仅当该任务的 EXC_RETURN.FTYPE=0（用过浮点）
*
*   保存顺序：vstmdb {s16-s31} → 预留对齐字 → stmdb {r4-r11, lr}
*   恢复顺序：ldmia {r4-r11, lr} → 跳过对齐字 → vldmia {s16-s31}（与保存对称）
*
*   -mfloat-abi=soft 时没有 S16-S31 那 16 字，其余相同。
*
* 为什么固定保存 S16-S31、不判断 EXC_RETURN.FTYPE：
*   判断分支需要在"还不知道 incoming 任务帧里有没有 S16-S31 区"的情况下先定位 R4-R11，
*   容易写错且在无板环境下无法验证。固定布局没有分支，代价只是每个任务 64 字节栈、
*   每次切换多 16 次 VFP 存取（约 100 ns @168MHz）。
********************************************************************************************************/

    .syntax unified
    .cpu    cortex-m4
#if defined(__ARM_FP)
    .fpu    fpv4-sp-d16
#else
    .fpu    softvfp
#endif
    .thumb

/* ****************************************************************************************************
*                                              EQUATES
***************************************************************************************************** */
    .equ    NVIC_INT_CTRL,   0xE000ED04     /* Interrupt control state register                  */
    .equ    NVIC_SYSPRI14,   0xE000ED22     /* System priority register (PendSV = exception 14)  */
    .equ    NVIC_PENDSV_PRI, 0xFF           /* PendSV priority value (lowest)                    */
    .equ    NVIC_PENDSVSET,  0x10000000     /* Value to trigger PendSV exception                 */

/* ****************************************************************************************************
*                                      CODE GENERATION DIRECTIVES
***************************************************************************************************** */
    .text
    .align  2

/* ****************************************************************************************************
*                                   CRITICAL SECTION METHOD 3 FUNCTIONS
*
*  Prototypes :     OS_CPU_SR  OS_CPU_SR_Save(void);
*                   void       OS_CPU_SR_Restore(OS_CPU_SR cpu_sr);
***************************************************************************************************** */
    .global OS_CPU_SR_Save
    .type   OS_CPU_SR_Save, %function
    .thumb_func
OS_CPU_SR_Save:
    mrs     r0, primask                     /* Set prio int mask to mask all (except faults)     */
    cpsid   i
    bx      lr
    .size   OS_CPU_SR_Save, . - OS_CPU_SR_Save

    .global OS_CPU_SR_Restore
    .type   OS_CPU_SR_Restore, %function
    .thumb_func
OS_CPU_SR_Restore:
    msr     primask, r0
    bx      lr
    .size   OS_CPU_SR_Restore, . - OS_CPU_SR_Restore

/* ****************************************************************************************************
*                                          START MULTITASKING
*                                       void OSStartHighRdy(void)
*
*  Note(s) : 1) 触发 PendSV，让第一次上下文切换走与后续完全相同的代码路径。
***************************************************************************************************** */
    .global OSStartHighRdy
    .type   OSStartHighRdy, %function
    .thumb_func
OSStartHighRdy:
    ldr     r0, =NVIC_SYSPRI14              /* Set the PendSV exception priority                 */
    ldr     r1, =NVIC_PENDSV_PRI
    strb    r1, [r0]

    movs    r0, #0                          /* PSP = 0 告诉 PendSV 这是第一次切换                 */
    msr     psp, r0

    ldr     r0, =OSRunning                  /* OSRunning = TRUE                                  */
    movs    r1, #1
    strb    r1, [r0]

    ldr     r0, =NVIC_INT_CTRL              /* Trigger the PendSV exception                      */
    ldr     r1, =NVIC_PENDSVSET
    str     r1, [r0]

    cpsie   i                               /* Enable interrupts at processor level               */

OSStartHang:
    b       OSStartHang                     /* Should never get here                             */
    .size   OSStartHighRdy, . - OSStartHighRdy

/* ****************************************************************************************************
*                               PERFORM A CONTEXT SWITCH (From task level)
*                                           void OSCtxSw(void)
***************************************************************************************************** */
    .global OSCtxSw
    .type   OSCtxSw, %function
    .thumb_func
OSCtxSw:
    ldr     r0, =NVIC_INT_CTRL              /* Trigger the PendSV exception                      */
    ldr     r1, =NVIC_PENDSVSET
    str     r1, [r0]
    bx      lr
    .size   OSCtxSw, . - OSCtxSw

/* ****************************************************************************************************
*                             PERFORM A CONTEXT SWITCH (From interrupt level)
*                                         void OSIntCtxSw(void)
***************************************************************************************************** */
    .global OSIntCtxSw
    .type   OSIntCtxSw, %function
    .thumb_func
OSIntCtxSw:
    ldr     r0, =NVIC_INT_CTRL              /* Trigger the PendSV exception                      */
    ldr     r1, =NVIC_PENDSVSET
    str     r1, [r0]
    bx      lr
    .size   OSIntCtxSw, . - OSIntCtxSw

/* ****************************************************************************************************
*                                         HANDLE PendSV EXCEPTION
*                                     void OS_CPU_PendSVHandler(void)
*
*  Note(s) : 1) 保存顺序（栈向低地址长）：S16-S31 → R4-R11 → EXC_RETURN → 对齐字
*             2) 恢复顺序相反；EXC_RETURN 从帧里取，所以浮点任务与非浮点任务可以混跑：
*                FTYPE=0 的任务硬件帧含 S0-S15/FPSCR，FTYPE=1 的不含，由各自的 EXC_RETURN 决定。
*             3) 硬件已经在入栈时保存了 xPSR/PC/LR/R12/R0-R3，以及（必要时）S0-S15/FPSCR。
***************************************************************************************************** */
    .global OS_CPU_PendSVHandler
    .type   OS_CPU_PendSVHandler, %function
    .thumb_func
OS_CPU_PendSVHandler:
    cpsid   i                               /* Prevent interruption during context switch        */
    mrs     r0, psp                         /* PSP is process stack pointer                      */
    cbz     r0, PendSV_restore              /* 第一次切换：没有内容要保存                         */

#if defined(__ARM_FP)
    vstmdb  r0!, {s16-s31}                  /* 固定保存 callee-saved 的 VFP 寄存器               */
#endif
    subs    r0, r0, #4                      /* 对齐字（保持软件帧为偶数个字）                     */
    stmdb   r0!, {r4-r11, lr}               /* 软件帧：R4-R11 + EXC_RETURN                       */

    ldr     r1, =OSTCBCur                   /* OSTCBCur->OSTCBStkPtr = SP                        */
    ldr     r1, [r1]
    str     r0, [r1]

PendSV_restore:
    push    {lr}                            /* 保护当前 EXC_RETURN 不被 hook 破坏                 */
    ldr     r0, =OSTaskSwHook               /* OSTaskSwHook();                                   */
    blx     r0
    pop     {lr}

    ldr     r0, =OSPrioCur                  /* OSPrioCur = OSPrioHighRdy                         */
    ldr     r1, =OSPrioHighRdy
    ldrb    r2, [r1]
    strb    r2, [r0]

    ldr     r0, =OSTCBCur                   /* OSTCBCur  = OSTCBHighRdy                          */
    ldr     r1, =OSTCBHighRdy
    ldr     r2, [r1]
    str     r2, [r0]

    ldr     r0, [r2]                        /* R0 = 新任务的栈指针（指向 R4）                     */
    ldmia   r0!, {r4-r11, lr}               /* 先恢复 R4-R11，并把该任务自己的 EXC_RETURN 取到 LR */
    adds    r0, r0, #4                      /* 跳过对齐字                                        */
#if defined(__ARM_FP)
    vldmia  r0!, {s16-s31}                  /* 再恢复 S16-S31                                    */
#endif
    msr     psp, r0                         /* Load PSP with new process SP                      */
    cpsie   i
    bx      lr                              /* 异常返回：硬件按 LR 的 FTYPE 恢复剩下的上下文     */
    .size   OS_CPU_PendSVHandler, . - OS_CPU_PendSVHandler

/* ----------------------------------------------------------------------------------------------------
*  向量表第 14 项（PendSV）直接指向 OS_CPU_PendSVHandler。
*  startup_stm32f407xx.s 里的 PendSV_Handler 是 weak 符号，这里给出强定义把它替换掉，
*  这样启动文件不用改。
* -------------------------------------------------------------------------------------------------- */
    .global PendSV_Handler
    .weak   PendSV_Handler
    .thumb_set PendSV_Handler, OS_CPU_PendSVHandler

    .end
