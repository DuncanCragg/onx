#ifndef CHUNKBUF_H
#define CHUNKBUF_H

#include <stdint.h>
#include <stdbool.h>

// A ring buffer of bytes, optionally framed as delimited, checksummed messages.
//
// Thread/interrupt safety: lock-free for exactly ONE producer (chunkbuf_write,
// chunkbuf_writable) and ONE consumer (chunkbuf_read, chunkbuf_readable,
// chunkbuf_current_size, chunkbuf_clear), which may be main and an ISR in
// either order. Each index has a single writer, and each side advances its
// index ONCE per call, after its bytes are written (producer) or copied out
// (consumer). Anything else (two producers, free while in use) needs a lock.

#define CHUNKBUF_ERR_ZERO_LEN               -1
#define CHUNKBUF_ERR_CHECK_READABLE_FIRST   -2
#define CHUNKBUF_ERR_NO_DATA_OR_CHECKSUM    -3
#define CHUNKBUF_ERR_NO_DATA_NO_CHECKSUM    -4
#define CHUNKBUF_ERR_CHECKSUM_FAILED        -5

typedef struct chunkbuf chunkbuf;

chunkbuf* chunkbuf_new(uint16_t buf_size, bool checksumming);
void      chunkbuf_write(chunkbuf* cb, char* buf, uint16_t len, int8_t delim);

// The checksum+delims are consumed but zero'd out, so the buffer needs to be
// big enough for maybe 3 more zeroes
int16_t   chunkbuf_read( chunkbuf* cb, char* buf, uint16_t len, int8_t delim);

uint16_t  chunkbuf_current_size(chunkbuf* cb);
bool      chunkbuf_writable(chunkbuf* cb, uint16_t len, int8_t delim);

// The length including the checksum and every delimiter of a whole message,
// ie. the buffer size chunkbuf_read() needs, 0 if there is no complete message
uint16_t  chunkbuf_readable(chunkbuf* cb, int8_t delim);

void      chunkbuf_dump(chunkbuf* cb);

// Safe from the consumer's side even while a producer is writing: it just
// catches the read index up with the write index. Don't call it from the
// producer's side while a consumer might be running.
void      chunkbuf_clear(chunkbuf* cb);

void      chunkbuf_free(chunkbuf* cb);

#endif
