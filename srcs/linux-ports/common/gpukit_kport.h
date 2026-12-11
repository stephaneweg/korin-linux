/*
 * gpukit_kport.h -- GpuKit (src/kits/gpukit/gpukit.c, la version C du PC) compile pour Linux, dans libkorin-emukit.so :
 * a la place de korin_kit.h. Les deux appels systeme dont le kit se sert (memoire) passent par kport_emu_sys
 * (emukit_kport.cpp) ; son rendu par le GPU arrive par gkgl.c (src/kits/gpukit/gl), lie dans la meme bibliotheque,
 * sur GlKit (glkit_egl.cpp : Mesa, V3D sur le Pi). Le N64 (n64emu, -DN64_GPUKIT) y rend ses images.
 */
#ifndef GPUKIT_KPORT_H
#define GPUKIT_KPORT_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* les numeros de la couche des ports (emukit_kport.h) */
enum { SYS_VM_MAP = 7, SYS_VM_UNMAP = 11 };
long kport_emu_sys (long n, long a, long b, long c, long d, long e, long f);
#define korin_sys2(n, a, b) kport_emu_sys ((n), (long) (a), (long) (b), 0, 0, 0, 0)
#define korin_sys4(n, a, b, c, d) kport_emu_sys ((n), (long) (a), (long) (b), (long) (c), (long) (d), 0, 0)

#ifndef PROT_READ
#define PROT_READ 1
#define PROT_WRITE 2
#endif

#ifdef __cplusplus
}
#endif
#endif
