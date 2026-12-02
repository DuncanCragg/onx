
#include <string.h>

#include <sync-and-mem.h>

#include <onx/mem.h>
#include <onx/log.h>

#ifndef LOG_MEM
#define LOG_MEM 0
#endif

bool mem_fillin_up=false;

static void* bot_alloc=0;
static void* top_alloc=0;

#define NO_GRIND_THE_MEM // DO_GRIND_THE_MEM

#ifdef  DO_GRIND_THE_MEM
#define MEMGRIND_ENTRIES 2048
static void*    memgrind_pntr[MEMGRIND_ENTRIES];
static char*    memgrind_func[MEMGRIND_ENTRIES];
static uint16_t memgrind_line[MEMGRIND_ENTRIES];
static uint16_t memgrind_size[MEMGRIND_ENTRIES];
static uint16_t memgrind_top=0;
static uint32_t memgrind_tot=0;
#endif

static void memgrind_alloc(void* pntr, char* func, uint16_t line, uint16_t size){
  if(in_interrupt_context()) log_write("mem_alloc INT CTXT!!\n");
  if(!bot_alloc) bot_alloc=pntr;
  if(pntr > top_alloc){
    top_alloc=pntr;
    if(top_alloc - bot_alloc > 70000) mem_fillin_up = true;
  }
#ifdef DO_GRIND_THE_MEM
  if(memgrind_top==MEMGRIND_ENTRIES) return;
  uint16_t i=0;
  while(i<memgrind_top && memgrind_pntr[i]) i++;
  if(i==memgrind_top){
    memgrind_top++;
    if(memgrind_top==MEMGRIND_ENTRIES){
      log_write("***** memgrind full!\n");
      return;
    }
  }
  memgrind_pntr[i]=pntr;
  memgrind_func[i]=func;
  memgrind_line[i]=line;
  memgrind_size[i]=size;

  memgrind_tot += memgrind_size[i];
#endif
}

static void memgrind_free(void* pntr){
  if(in_interrupt_context()) log_write("mem_free INT CTXT!!\n");
#ifdef DO_GRIND_THE_MEM
  for(uint16_t i=0; i<memgrind_top; i++){
    if(memgrind_pntr[i]==pntr){
      memgrind_tot -= memgrind_size[i];
      memgrind_pntr[i]=0;
      return;
    }
  }
  if(memgrind_top!=MEMGRIND_ENTRIES){
    log_write("***** freeing but not allocated? %p %s\n", pntr, pntr);
  }
#endif
}

uint32_t mem_used(){
  return top_alloc - bot_alloc;
}

void mem_show_allocated(bool clear){
#ifdef DO_GRIND_THE_MEM
  for(uint16_t i=0; i<memgrind_top; i++){
    if(memgrind_pntr[i]){
      bool suppress =
                      (!strcmp(memgrind_func[i], "new_object"          )) ||
                      (!strcmp(memgrind_func[i], "new_shell"           )) ||
                      (!strcmp(memgrind_func[i], "onn_un_cache"        )) ||
                      (!strcmp(memgrind_func[i], "properties_new_"     )) ||
                      (!strcmp(memgrind_func[i], "main"                )) ||
                      (!strcmp(memgrind_func[i], "onp_init"            )) ||
                      (!strcmp(memgrind_func[i], "persistence_init"    )) ||
                      (!strcmp(memgrind_func[i], "persist_init"        )) ||
                      (!strcmp(memgrind_func[i], "add_to_cache"        )) ||
                      (!strcmp(memgrind_func[i], "onn_set_evaluators"  )) ||
                      (!strcmp(memgrind_func[i], "properties_set"      )) ||
                      (!strcmp(memgrind_func[i], "list_new"            )) ||
                      (!strcmp(memgrind_func[i], "value_new"           )) ||
                      (!strcmp(memgrind_func[i], "chunkbuf_new"        )) ||
                      (!strcmp(memgrind_func[i], "log_write_mode"      )) ||
                      (!strcmp(memgrind_func[i], "set_pending_obs"     )) ||
                      false;
      if(suppress) continue;
      log_write("%p@%s:%ld=%d ", memgrind_pntr[i],
                                 memgrind_func[i],
                                 memgrind_line[i],
                                 memgrind_size[i]);
    }
    if(clear) memgrind_pntr[i]=0; // REVISIT: may warn about freeing unalloc'd
  }
  log_write(".\n");
  log_write("memgrind_top=%d tot=%ld\n", memgrind_top, memgrind_tot);
#endif
  log_write("mem used %ld\n", mem_used());
}

// --------------------

void* mem_alloc_conf(size_t size, mem_region_t region, size_t align, uint32_t flags){
  return mem_alloc_fl("-", 1, size);
}

void* mem_alloc_fl(char* func, int line, size_t n) {
  if(!n) return 0;
  void* p=calloc(1,n);
  if(LOG_MEM) log_write("mem_alloc   %p %lu %s:%d\n", p, n, func, line);
  memgrind_alloc(p, func, line, n);
  return p;
}

void mem_free_fl(char* func, int line, void* p) {
  if(!p) return;
  if(LOG_MEM) log_write("mem_free    %p %lu %s:%d\n", p, (size_t)0, func, line);
  free(p);
  memgrind_free(p);
}

char* mem_strdup_fl(char* func, int line, const char* s) {
  if(!s) return 0;
  size_t n=strlen(s)+1;
  void* p=malloc(n);
  if(p) memcpy(p,s,n);
  if(LOG_MEM) log_write("mem_strdup  %p %lu [%.20s] %s:%d\n", p, n, p, func, line);
  memgrind_alloc(p, func, line, n);
  return (char*)p;
}

void mem_freestr_fl(char* func, int line, char* p) {
  if(!p) return;
  if(LOG_MEM) log_write("mem_freestr %p %lu [%.20s] %s:%d\n", p, strlen(p)+1, p, func, line);
  free(p);
  memgrind_free(p);
}

void mem_strncpy(char* dst, const char* src, size_t count) {
  if(count < 1) return;
  strncpy(dst, src, count);
  dst[count-1] = 0;
}


