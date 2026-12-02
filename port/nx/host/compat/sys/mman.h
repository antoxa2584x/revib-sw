/*
 * wasm2c's runtime includes it; the Switch has no mmap(), and the build
 * allocates the modules' memory with calloc() (WASM_RT_USE_MMAP=0).
 */
#ifndef NX_COMPAT_SYS_MMAN_H
#define NX_COMPAT_SYS_MMAN_H

#include <stddef.h>
#include <sys/types.h>

#define PROT_NONE 0
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_PRIVATE 2
#define MAP_ANONYMOUS 0x20
#define MAP_FAILED ((void*)-1)

static inline void* mmap(void* addr, size_t length, int prot, int flags, int fd, off_t offset) { return MAP_FAILED; }
static inline int munmap(void* addr, size_t length) { return -1; }
static inline int mprotect(void* addr, size_t length, int prot) { return -1; }

#endif
