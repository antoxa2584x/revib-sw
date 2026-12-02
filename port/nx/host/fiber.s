/*
 * The fibers' switch, on one thread: the registers a call must keep
 * (x19-x30, sp, d8-d15) saved in `from` and loaded from `to`.
 *   void nx_context_switch(NxContext* from, const NxContext* to);
 * A new context starts in nx_context_start with its argument in x19.
 */
    .text
    .global nx_context_switch
    .type nx_context_switch, %function
nx_context_switch:
    mov     x9, sp
    stp     x19, x20, [x0, #0]
    stp     x21, x22, [x0, #16]
    stp     x23, x24, [x0, #32]
    stp     x25, x26, [x0, #48]
    stp     x27, x28, [x0, #64]
    stp     x29, x30, [x0, #80]
    str     x9, [x0, #96]
    stp     d8, d9, [x0, #104]
    stp     d10, d11, [x0, #120]
    stp     d12, d13, [x0, #136]
    stp     d14, d15, [x0, #152]

    ldp     x19, x20, [x1, #0]
    ldp     x21, x22, [x1, #16]
    ldp     x23, x24, [x1, #32]
    ldp     x25, x26, [x1, #48]
    ldp     x27, x28, [x1, #64]
    ldp     x29, x30, [x1, #80]
    ldr     x9, [x1, #96]
    mov     sp, x9
    ldp     d8, d9, [x1, #104]
    ldp     d10, d11, [x1, #120]
    ldp     d12, d13, [x1, #136]
    ldp     d14, d15, [x1, #152]
    ret

    .global nx_context_start
    .type nx_context_start, %function
nx_context_start:
    mov     x0, x19
    mov     x29, #0
    bl      nx_fiber_main
    brk     #0
