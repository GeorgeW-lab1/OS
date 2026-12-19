#if defined(__linux__)
/* On a real Linux host the system already has a complete, correct
 * <linux/types.h> (needed transitively by modern glibc's
 * <bits/statx.h> for __u64/__s64/etc). This 2003-era stub predates
 * that dependency; it used to define the SAME include guard
 * (_LINUX_TYPES_H) as the real header without providing those
 * typedefs, which made the real header effectively unreachable
 * (its own guard already looked "claimed") and left __u64 etc.
 * undefined. Fix: let the real header claim its own guard via
 * #include_next FIRST, then add bochs's extra BSD-style aliases
 * below under a different guard so we never collide again. */
#include_next <linux/types.h>
#endif

#ifndef _BX_LINUX_TYPES_STUB_H
#define _BX_LINUX_TYPES_STUB_H

#ifndef __ASSEMBLY__

#define u_char bx_u_char
#define u_short bx_u_short
#define u_int bx_u_int
#define u_long bx_u_long
#define unchar bx_unchar
#define ushort bx_ushort
#define uint bx_uint
#define ulong bx_ulong

/* bsd */
typedef unsigned char           u_char;
typedef unsigned short          u_short;
typedef unsigned int            u_int;
typedef unsigned long           u_long;

/* sysv */
typedef unsigned char           unchar;
typedef unsigned short          ushort;
typedef unsigned int            uint;
typedef unsigned long           ulong;

#ifndef NULL
#define NULL ((void *) 0)
#endif

#endif

#endif /* _BX_LINUX_TYPES_STUB_H */
