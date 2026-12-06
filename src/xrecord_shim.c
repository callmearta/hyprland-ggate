#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <X11/Xlib.h>
#include <X11/Xproto.h>
#include <X11/extensions/record.h>

#include "CursorShm.hpp"

static unsigned long g_active_ctx = 0;
static int g_running = 0;
static const XRecordInterceptData *g_synth_rec_ptr = NULL;

static uint64_t gg_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull;
}

static void gg_emit_motion(XRecordInterceptProc callback, XPointer closure, int32_t x, int32_t y, uint64_t now_ms) {
    xEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.u.u.type = MotionNotify;
    ev.u.keyButtonPointer.time = (CARD32)now_ms;
    ev.u.keyButtonPointer.rootX = (INT16)x;
    ev.u.keyButtonPointer.rootY = (INT16)y;

    XRecordInterceptData rec;
    memset(&rec, 0, sizeof(rec));
    rec.category = XRecordFromServer;
    rec.data = (unsigned char *)&ev;
    rec.data_len = (unsigned long)(sizeof(xEvent) / 4);
    rec.server_time = (unsigned long)now_ms;
    g_synth_rec_ptr = &rec;
    callback(closure, &rec);
    g_synth_rec_ptr = NULL;
}

Status XRecordEnableContext(Display *dpy, XRecordContext context, XRecordInterceptProc callback, XPointer closure) {
    char path[128];
    gg_cursor_shm_path(path, sizeof(path));
    int fd = open(path, O_RDONLY);
    const GGCursorShm *shm = NULL;
    if (fd >= 0) {
        void *ptr = mmap(NULL, sizeof(GGCursorShm), PROT_READ, MAP_SHARED, fd, 0);
        if (ptr != MAP_FAILED) {
            const GGCursorShm *cand = (const GGCursorShm *)ptr;
            if (__atomic_load_n(&cand->magic, __ATOMIC_ACQUIRE) == GG_CURSOR_SHM_MAGIC &&
                __atomic_load_n(&cand->version, __ATOMIC_RELAXED) == GG_CURSOR_SHM_VERSION) {
                shm = cand;
            } else {
                munmap(ptr, sizeof(GGCursorShm));
            }
        }
        close(fd);
    }

    if (!shm) {
        Status (*real_fn)(Display *, XRecordContext, XRecordInterceptProc, XPointer) =
            (Status (*)(Display *, XRecordContext, XRecordInterceptProc, XPointer))dlsym(RTLD_NEXT, "XRecordEnableContext");
        return real_fn ? real_fn(dpy, context, callback, closure) : 0;
    }

    __atomic_store_n(&g_active_ctx, (unsigned long)context, __ATOMIC_RELEASE);
    __atomic_store_n(&g_running, 1, __ATOMIC_RELEASE);

    uint64_t read_seq = __atomic_load_n(&shm->write_seq, __ATOMIC_ACQUIRE);

    XRecordInterceptData start_rec;
    memset(&start_rec, 0, sizeof(start_rec));
    start_rec.category = XRecordStartOfData;
    start_rec.server_time = (unsigned long)gg_now_ms();
    g_synth_rec_ptr = &start_rec;
    callback(closure, &start_rec);
    g_synth_rec_ptr = NULL;

    uint64_t last_emit_ms = gg_now_ms();
    gg_emit_motion(callback, closure,
                   __atomic_load_n(&shm->cur_x, __ATOMIC_RELAXED),
                   __atomic_load_n(&shm->cur_y, __ATOMIC_RELAXED),
                   last_emit_ms);

    while (__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) {
        uint64_t wseq = __atomic_load_n(&shm->write_seq, __ATOMIC_ACQUIRE);
        if (wseq - read_seq > GG_CURSOR_RING_SIZE) {
            read_seq = wseq - GG_CURSOR_RING_SIZE;
        }
        while (read_seq < wseq) {
            GGCursorEvent e = shm->ring[read_seq & GG_CURSOR_RING_MASK];
            read_seq++;
            xEvent ev;
            memset(&ev, 0, sizeof(ev));
            if (e.type == GG_CUR_EV_BTN_DOWN) ev.u.u.type = ButtonPress;
            else if (e.type == GG_CUR_EV_BTN_UP) ev.u.u.type = ButtonRelease;
            else ev.u.u.type = MotionNotify;
            ev.u.u.detail = e.button;
            ev.u.keyButtonPointer.time = (CARD32)e.time_ms;
            ev.u.keyButtonPointer.rootX = (INT16)e.x;
            ev.u.keyButtonPointer.rootY = (INT16)e.y;

            XRecordInterceptData rec;
            memset(&rec, 0, sizeof(rec));
            rec.category = XRecordFromServer;
            rec.data = (unsigned char *)&ev;
            rec.data_len = (unsigned long)(sizeof(xEvent) / 4);
            rec.server_time = (unsigned long)e.time_ms;
            g_synth_rec_ptr = &rec;
            callback(closure, &rec);
            g_synth_rec_ptr = NULL;
            last_emit_ms = gg_now_ms();
        }

        uint64_t now = gg_now_ms();
        if (now - last_emit_ms >= 250) {
            gg_emit_motion(callback, closure,
                           __atomic_load_n(&shm->cur_x, __ATOMIC_RELAXED),
                           __atomic_load_n(&shm->cur_y, __ATOMIC_RELAXED),
                           now);
            last_emit_ms = now;
        }
        usleep(4000);
    }

    XRecordInterceptData end_rec;
    memset(&end_rec, 0, sizeof(end_rec));
    end_rec.category = XRecordEndOfData;
    end_rec.server_time = (unsigned long)gg_now_ms();
    g_synth_rec_ptr = &end_rec;
    callback(closure, &end_rec);
    g_synth_rec_ptr = NULL;

    __atomic_store_n(&g_active_ctx, 0ul, __ATOMIC_RELEASE);
    munmap((void *)shm, sizeof(GGCursorShm));
    return 1;
}

Status XRecordGetContext(Display *dpy, XRecordContext context, XRecordState **state_return) {
    if (__atomic_load_n(&g_running, __ATOMIC_ACQUIRE) &&
        (unsigned long)context == __atomic_load_n(&g_active_ctx, __ATOMIC_ACQUIRE)) {
        XRecordState *st = (XRecordState *)calloc(1, sizeof(XRecordState));
        if (!st) return 0;
        st->enabled = True;
        *state_return = st;
        return 1;
    }
    Status (*real_fn)(Display *, XRecordContext, XRecordState **) =
        (Status (*)(Display *, XRecordContext, XRecordState **))dlsym(RTLD_NEXT, "XRecordGetContext");
    return real_fn ? real_fn(dpy, context, state_return) : 0;
}

Status XRecordDisableContext(Display *dpy, XRecordContext context) {
    if (__atomic_load_n(&g_running, __ATOMIC_ACQUIRE) &&
        (unsigned long)context == __atomic_load_n(&g_active_ctx, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&g_running, 0, __ATOMIC_RELEASE);
        return 1;
    }
    Status (*real_fn)(Display *, XRecordContext) =
        (Status (*)(Display *, XRecordContext))dlsym(RTLD_NEXT, "XRecordDisableContext");
    return real_fn ? real_fn(dpy, context) : 0;
}

void XRecordFreeData(XRecordInterceptData *data) {
    if (data && data == g_synth_rec_ptr) return;
    void (*real_fn)(XRecordInterceptData *) =
        (void (*)(XRecordInterceptData *))dlsym(RTLD_NEXT, "XRecordFreeData");
    if (real_fn) real_fn(data);
}
