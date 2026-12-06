#ifndef GG_CURSOR_SHM_HPP
#define GG_CURSOR_SHM_HPP

#include <stdint.h>
#include <stdio.h>
#include <unistd.h>

#define GG_CURSOR_SHM_MAGIC   0x47474352u
#define GG_CURSOR_SHM_VERSION 1u
#define GG_CURSOR_RING_SIZE   512u
#define GG_CURSOR_RING_MASK   511u

#define GG_CUR_EV_MOVE     1u
#define GG_CUR_EV_BTN_DOWN 2u
#define GG_CUR_EV_BTN_UP   3u

typedef struct GGCursorEvent {
    uint8_t  type;
    uint8_t  button;
    int16_t  x;
    int16_t  y;
    uint16_t pad;
    uint64_t time_ms;
} GGCursorEvent;

typedef struct GGCursorShm {
    uint32_t      magic;
    uint32_t      version;
    uint64_t      write_seq;
    int32_t       cur_x;
    int32_t       cur_y;
    GGCursorEvent ring[GG_CURSOR_RING_SIZE];
} GGCursorShm;

static inline void gg_cursor_shm_path(char* buf, size_t len) {
    snprintf(buf, len, "/dev/shm/gg-cursor-%u", (unsigned)getuid());
}

#endif
