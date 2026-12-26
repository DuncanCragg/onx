#ifndef HOST_SYNC_AND_MEM_H
#define HOST_SYNC_AND_MEM_H
#include <stdbool.h>
#include <stdint.h>
typedef int CRITICAL_SECTION;
#define COMPILER_BARRIER() __asm volatile("" ::: "memory")
#define CRITICAL_SECTION_INIT(cs) ((cs) = 0)
#define CRITICAL_SECTION_ENTER(cs) ((void)(cs))
#define CRITICAL_SECTION_EXIT(cs) ((void)(cs))
#define CRITICAL_SECTION_RETURN(cs, result) do { (void)(cs); return (result); } while (0)
static inline bool in_interrupt_context(void) { return false; }
#endif
