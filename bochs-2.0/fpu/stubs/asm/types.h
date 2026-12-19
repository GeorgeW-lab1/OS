#ifndef _I386_TYPES_H
#define _I386_TYPES_H

#ifndef __ASSEMBLY__
#if defined(__linux__)
/* Same issue as fpu/stubs/linux/types.h: this 2003-era empty stub
 * shadows the real system <asm/types.h> (which defines __u64/__s64/
 * etc) via -I./stubs coming before the system include path. Fall
 * through to the real header instead of silently providing nothing. */
#include_next <asm/types.h>
#endif
#endif

#endif  /* _I386_TYPES_H */
