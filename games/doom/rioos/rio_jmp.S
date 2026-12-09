// MIT License - Copyright (c) 2026 Rio okta kusuma
//
// setjmp / longjmp for the Doom port (the engine's exit() and I_Error() jump back to the app side). Saves the callee saved integer
// registers x19..x30 and sp: the kernel and the engine are built without floating point, so d8..d15 are never live.
//   int  rio_setjmp(uint64_t buf[13])          returns 0, and again with `val` after rio_longjmp
//   void rio_longjmp(uint64_t buf[13], int val)  val 0 is returned as 1
    .text
    .balign 4
    .global rio_setjmp
    .type rio_setjmp, %function
rio_setjmp:
    stp x19, x20, [x0, #0]
    stp x21, x22, [x0, #16]
    stp x23, x24, [x0, #32]
    stp x25, x26, [x0, #48]
    stp x27, x28, [x0, #64]
    stp x29, x30, [x0, #80]
    mov x2, sp
    str x2, [x0, #96]
    mov x0, #0
    ret
    .size rio_setjmp, . - rio_setjmp

    .global rio_longjmp
    .type rio_longjmp, %function
rio_longjmp:
    ldp x19, x20, [x0, #0]
    ldp x21, x22, [x0, #16]
    ldp x23, x24, [x0, #32]
    ldp x25, x26, [x0, #48]
    ldp x27, x28, [x0, #64]
    ldp x29, x30, [x0, #80]
    ldr x2, [x0, #96]
    mov sp, x2
    cmp w1, #0
    csinc w0, w1, wzr, ne
    ret
    .size rio_longjmp, . - rio_longjmp
