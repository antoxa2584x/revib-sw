/*
 * Included before wasm2c's runtime and the modules it made (-include): what
 * the Switch's newlib lacks. Traps jump back with setjmp() and longjmp().
 */
#ifndef NX_COMPAT_WASM_NX_H
#define NX_COMPAT_WASM_NX_H

#include <setjmp.h>

#ifndef sigsetjmp
#define sigsetjmp(buf, save) setjmp(buf)
#define siglongjmp(buf, val) longjmp(buf, val)
#endif

#endif
