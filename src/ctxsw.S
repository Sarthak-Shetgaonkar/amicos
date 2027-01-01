/* PendSV context switch for Cortex-M0+. Hardware stacks r0-r3, r12, lr, pc,
 * xPSR; this saves r4-r11 underneath them on the task's own stack (PSP). */
.syntax unified
.cpu cortex-m0plus
.thumb
.section .text.isr_pendsv, "ax"
.global isr_pendsv
.type isr_pendsv, %function
.thumb_func
isr_pendsv:
    mrs   r0, psp
    subs  r0, r0, #32
    mov   r1, r0
    stmia r1!, {r4-r7}
    mov   r4, r8
    mov   r5, r9
    mov   r6, r10
    mov   r7, r11
    stmia r1!, {r4-r7}
    push  {r3, lr}              /* keep MSP 8-byte aligned */
    bl    kernel_switch         /* r0 = old sp -> r0 = new sp */
    pop   {r2, r3}              /* r3 = EXC_RETURN */
    adds  r0, r0, #16
    ldmia r0!, {r4-r7}
    mov   r8, r4
    mov   r9, r5
    mov   r10, r6
    mov   r11, r7
    msr   psp, r0
    subs  r0, r0, #32
    ldmia r0!, {r4-r7}
    bx    r3
