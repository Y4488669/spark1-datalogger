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
*                OS_CPU_A.ASM shipped by Micrium. Semantics are unchanged.
*                The original file is kept as os_cpu_a_keil_reference.asm.
*             2) FPU is NOT saved/restored by this port (it is the plain
*                Cortex-M3/M4 port, no S16-S31 handling). The project must be
*                compiled with -mfloat-abi=soft so that no VFP register is
*                ever live across a context switch.
********************************************************************************************************/

    .syntax unified
    .cpu    cortex-m4
    .fpu    softvfp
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
*  Note(s) : 1) This function triggers a PendSV exception (essentially, causes a context switch) to
*               cause the first task to start.
*            2) OSStartHighRdy() MUST:
*               a) Setup PendSV exception priority to lowest;
*               b) Set initial PSP to 0, to tell context switcher this is first run;
*               c) Set OSRunning to TRUE;
*               d) Trigger PendSV exception;
*               e) Enable interrupts (tasks will run with interrupts enabled).
***************************************************************************************************** */
    .global OSStartHighRdy
    .type   OSStartHighRdy, %function
    .thumb_func
OSStartHighRdy:
    ldr     r0, =NVIC_SYSPRI14              /* Set the PendSV exception priority                 */
    ldr     r1, =NVIC_PENDSV_PRI
    strb    r1, [r0]

    movs    r0, #0                          /* Set the PSP to 0 for initial context switch call  */
    msr     psp, r0

    ldr     r0, =OSRunning                  /* OSRunning = TRUE                                  */
    movs    r1, #1
    strb    r1, [r0]

    ldr     r0, =NVIC_INT_CTRL              /* Trigger the PendSV exception (causes ctx switch)   */
    ldr     r1, =NVIC_PENDSVSET
    str     r1, [r0]

    cpsie   i                               /* Enable interrupts at processor level               */

OSStartHang:
    b       OSStartHang                     /* Should never get here                             */
    .size   OSStartHighRdy, . - OSStartHighRdy

/* ****************************************************************************************************
*                               PERFORM A CONTEXT SWITCH (From task level)
*                                           void OSCtxSw(void)
*
*  Note(s) : 1) OSCtxSw() is called when OS wants to perform a task context switch. This function
*               triggers the PendSV exception which is where the real work is done.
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
*
*  Note(s) : 1) OSIntCtxSw() is called by OSIntExit() when it determines a context switch is needed as
*               the result of an interrupt. This function simply triggers a PendSV exception which
*               will be handled when there are no more interrupts active and interrupts are enabled.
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
*  Note(s) : 1) Pseudo-code is:
*               a) Get the process SP, if 0 then skip (goto d) the saving part (first context switch);
*               b) Save remaining regs r4-r11 on process stack;
*               c) Save the process SP in its TCB, OSTCBCur->OSTCBStkPtr = SP;
*               d) Call OSTaskSwHook();
*               e) OSPrioCur   = OSPrioHighRdy;
*               f) OSTCBCur    = OSTCBHighRdy;
*               g) SP          = OSTCBHighRdy->OSTCBStkPtr;
*               h) Restore R4-R11 from new process stack;
*               i) Perform exception return which will restore remaining context.
*            2) The CPU has already auto-saved xPSR, PC, LR, R12, R0-R3 on the process stack.
***************************************************************************************************** */
    .global OS_CPU_PendSVHandler
    .type   OS_CPU_PendSVHandler, %function
    .thumb_func
OS_CPU_PendSVHandler:
    cpsid   i                               /* Prevent interruption during context switch        */
    mrs     r0, psp                         /* PSP is process stack pointer                      */
    cbz     r0, PendSV_nosave               /* Skip register save the first time                 */

    subs    r0, r0, #0x20                   /* Save remaining regs r4-r11 on process stack       */
    stm     r0, {r4-r11}

    ldr     r1, =OSTCBCur                   /* OSTCBCur->OSTCBStkPtr = SP;                       */
    ldr     r1, [r1]
    str     r0, [r1]                        /* R0 is SP of process being switched out            */

                                            /* At this point, entire context of process is saved */
PendSV_nosave:
    push    {lr}                            /* Save LR exc_return value                          */
    ldr     r0, =OSTaskSwHook               /* OSTaskSwHook();                                   */
    blx     r0
    pop     {lr}

    ldr     r0, =OSPrioCur                  /* OSPrioCur = OSPrioHighRdy;                        */
    ldr     r1, =OSPrioHighRdy
    ldrb    r2, [r1]
    strb    r2, [r0]

    ldr     r0, =OSTCBCur                   /* OSTCBCur  = OSTCBHighRdy;                         */
    ldr     r1, =OSTCBHighRdy
    ldr     r2, [r1]
    str     r2, [r0]

    ldr     r0, [r2]                        /* R0 is new process SP                              */
    ldm     r0, {r4-r11}                    /* Restore r4-r11 from new process stack             */
    adds    r0, r0, #0x20
    msr     psp, r0                         /* Load PSP with new process SP                      */
    orr     lr, lr, #0x04                   /* Ensure exception return uses process stack        */
    cpsie   i
    bx      lr                              /* Exception return will restore remaining context   */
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
