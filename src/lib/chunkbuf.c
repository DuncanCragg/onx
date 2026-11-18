#include <stdio.h>
#include <string.h>

#include <onx/mem.h>
#include <onx/log.h>
#include <sync-and-mem.h>

#include <onx/chunkbuf.h>

typedef struct chunkbuf {
  uint16_t          buf_size;
  char*             buffer;
  volatile uint16_t current_write;
  volatile uint16_t current_read;
  bool              checksumming;
} chunkbuf;

chunkbuf* chunkbuf_new(uint16_t buf_size, bool checksumming){
  if(buf_size < 2) return 0;
  chunkbuf* cb=(chunkbuf*)mem_alloc(sizeof(chunkbuf)); if(!cb) return 0;
  cb->buffer=(char*)mem_alloc(buf_size); if(!cb->buffer){ mem_free(cb); return 0; }
  cb->buf_size=buf_size;
  cb->current_write=0;
  cb->current_read=0;
  cb->checksumming=checksumming;
  return cb;
}

static uint16_t size_from_read_point(chunkbuf* cb, uint16_t cr){
  uint16_t cw = cb->current_write;
  return (cw >= cr)? (uint16_t)(cw - cr): (uint16_t)(cw + cb->buf_size - cr);
}

uint16_t chunkbuf_current_size(chunkbuf* cb){
  return size_from_read_point(cb, cb->current_read);
}

bool chunkbuf_writable(chunkbuf* cb, uint16_t len, int8_t delim){
  uint32_t s = (uint32_t)len + (delim < 0? 0: (cb->checksumming? 2: 1));
  return s <= (uint32_t)((cb->buf_size-1) - chunkbuf_current_size(cb));
}

#define IS_NL_DELIM(d,c) (((d)=='\r' || (d)=='\n') && ((c)=='\r' || (c)=='\n'))
#define IS_DELIM(d,c)    ((uint8_t)(c)==(uint8_t)(d) || IS_NL_DELIM(d,c))

void chunkbuf_write(chunkbuf* cb, char* buf, uint16_t len, int8_t delim){

  if(!chunkbuf_writable(cb, len, delim)) return; // shoulda checked with chunkbuf_writable()!

  uint16_t cw = cb->current_write;
  char checksum = 0;

  for(uint16_t i=0; i<len; i++){
    cb->buffer[cw] = buf[i]; if(++cw == cb->buf_size) cw = 0;
    checksum ^= buf[i];
  }
  if(delim >= 0){
    if(cb->checksumming){
      if(IS_DELIM(delim,checksum)) checksum ^= (uint8_t)0x80;
      cb->buffer[cw] = checksum; if(++cw == cb->buf_size) cw = 0;
    }
    cb->buffer[cw] = delim; if(++cw == cb->buf_size) cw = 0;
  }

  COMPILER_BARRIER();
  cb->current_write = cw;
}

uint16_t chunkbuf_readable(chunkbuf* cb, int8_t delim){
  uint16_t avail=chunkbuf_current_size(cb);
  if(!avail) return 0;
  if(delim < 0) return avail;
  uint16_t cr = cb->current_read;
  for(uint16_t s=0; s<avail; s++){
    char c=cb->buffer[cr]; if(++cr==cb->buf_size) cr=0;
    if(IS_DELIM(delim,c)){
      if(s+1<avail && IS_NL_DELIM(delim,cb->buffer[cr])) continue;
      return s+1; // including checksum and all delims
    }
  }
  return 0; // either nothing to read or delim not found in readable
}

int16_t chunkbuf_read(chunkbuf* cb, char* buf, uint16_t len, int8_t delim){

  if(!len) return CHUNKBUF_ERR_ZERO_LEN;
  if(len > INT16_MAX) len=INT16_MAX;

  uint16_t avail=chunkbuf_current_size(cb);
  if(!avail){
    if(delim >= 0) buf[0]=0;
    return 0;
  }

  uint16_t cr = cb->current_read;
  uint16_t i, num_delims=0;
  for(i=0; i<len && i<avail; i++){

    buf[i]=cb->buffer[cr]; if(++cr==cb->buf_size) cr=0;

    if(delim < 0) continue;

    if(IS_DELIM(delim,buf[i])){
      buf[i]=0; num_delims++;
      if(i+1<len && i+1<avail && IS_NL_DELIM(delim,cb->buffer[cr])) continue;
      i++;
      break;
    }
  }

  COMPILER_BARRIER();
  cb->current_read = cr;

  if(delim < 0) return i; // and assume no checksum either

  if(!num_delims){
    // consumed whole chunkbuf or filled whole buf but no delim!
    buf[i-1]=0;
    return CHUNKBUF_ERR_CHECK_READABLE_FIRST;
  }
  if(!cb->checksumming) return i-num_delims;

  if(i == 1+num_delims){ buf[0]=0; return CHUNKBUF_ERR_NO_DATA_OR_CHECKSUM; }
  if(i ==   num_delims){ buf[0]=0; return CHUNKBUF_ERR_NO_DATA_NO_CHECKSUM; }

  char checksum=0;
  uint16_t j; for(j=0; j < i-1-num_delims; j++) checksum ^= buf[j];
  if(IS_DELIM(delim,checksum)) checksum ^= 0x80;
  bool ok = (checksum==buf[j]);
  buf[j]=0;
  return ok? j: CHUNKBUF_ERR_CHECKSUM_FAILED;
}

#define BUFLENDUMP 512
void chunkbuf_dump(chunkbuf* cb){
  uint16_t avail=chunkbuf_current_size(cb);
  if(!avail){
    log_write("chunkbuf:[]\n");
    return;
  }
  int8_t delim='\n';
  char b[BUFLENDUMP]; uint16_t n=0;
  bool full=false;
  uint16_t cr = cb->current_read;
  for(uint16_t k=0; k<avail && !full; k++){
    char c=cb->buffer[cr]; if(++cr==cb->buf_size) cr=0;
    char piece[16];
    if(c>=' ' && c<=126) snprintf(piece, sizeof(piece), "%c",       c);
    else                 snprintf(piece, sizeof(piece), "<0x%02x>", (unsigned)(uint8_t)c);
    if(IS_NL_DELIM(delim,c)) strcat(piece, "]\n[");
    size_t pl=strlen(piece);
    if(n+pl >= BUFLENDUMP - 2){ full=true; break; }
    memcpy(b+n, piece, pl); n+=pl;
  }
  if(full) b[n++]='#';
  b[n]=0;
  log_write("chunkbuf:[%s]\n",b);
}

void chunkbuf_clear(chunkbuf* cb){
  cb->current_read = cb->current_write;
}

void chunkbuf_free(chunkbuf* cb){
  if(!cb) return;
  mem_free(cb->buffer);
  mem_free(cb);
}



