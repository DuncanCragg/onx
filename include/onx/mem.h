#ifndef MEM_H
#define MEM_H

#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>

void*   mem_alloc_fl(  char* func, int line, size_t n);
void    mem_free_fl(   char* func, int line, void* p);
char*   mem_strdup_fl( char* func, int line, const char* s);
void    mem_freestr_fl(char* func, int line, char* s);

#define mem_alloc(s)   mem_alloc_fl(  (char*)__FUNCTION__, __LINE__, s)
#define mem_alloc_p(s) mem_alloc_fl(  func, line, s)
#define mem_free(s)    mem_free_fl(   (char*)__FUNCTION__, __LINE__, s)
#define mem_strdup(s)  mem_strdup_fl ((char*)__FUNCTION__, __LINE__, s)
#define mem_freestr(s) mem_freestr_fl((char*)__FUNCTION__, __LINE__, s)

extern bool mem_fillin_up;

void     mem_strncpy(char* dst, const char* src, size_t count);
uint32_t mem_used();
void     mem_show_allocated(bool clear);


#endif
