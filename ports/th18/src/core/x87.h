#pragma once

// Native x86 FINIT: wait, reset the control/status/tag words and empty the
// x87 stack. SSE arithmetic keeps its independent MXCSR environment.
inline void x87_reset() {
#if defined(_MSC_VER)
    __asm { fwait }
    __asm { fninit }
#else
    __asm__ volatile("finit" ::: "memory", "st", "st(1)", "st(2)", "st(3)",
                     "st(4)", "st(5)", "st(6)", "st(7)");
#endif
}
