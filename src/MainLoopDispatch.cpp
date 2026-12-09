#include "MainLoopDispatch.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <wayland-server-core.h>

#include <atomic>
#include <cerrno>
#include <deque>
#include <mutex>
#include <sys/eventfd.h>
#include <unistd.h>

namespace {

std::mutex s_mtx;
std::deque<std::function<void()>> s_queue;
wl_event_source* s_source = nullptr;
int s_eventFd = -1;
bool s_active = false;
bool s_signaled = false;
std::atomic<bool> s_activeAtom{false};

int onEventFdReadable(int fd, uint32_t, void*) {
    uint64_t v = 0;
    while (::read(fd, &v, sizeof(v)) > 0) {}

    std::deque<std::function<void()>> batch;
    {
        std::lock_guard<std::mutex> lk(s_mtx);
        s_signaled = false;
        if (!s_active) return 0;
        batch.swap(s_queue);
    }

    for (auto& fn : batch) {
        if (!s_activeAtom.load(std::memory_order_acquire)) break;
        if (fn) {
            try {
                fn();
            } catch (...) {}
        }
    }
    return 0;
}

} // namespace

void initMainLoopDispatch() {
    {
        std::lock_guard<std::mutex> lk(s_mtx);
        if (s_active) return;
    }
    if (!g_pCompositor || !g_pCompositor->m_wlEventLoop) return;

    int fd = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (fd < 0) return;

    wl_event_source* src = wl_event_loop_add_fd(
        g_pCompositor->m_wlEventLoop, fd, WL_EVENT_READABLE, onEventFdReadable, nullptr);
    if (!src) {
        ::close(fd);
        return;
    }

    {
        std::lock_guard<std::mutex> lk(s_mtx);
        s_eventFd = fd;
        s_source = src;
        s_signaled = false;
        s_active = true;
        s_queue.clear();
        s_activeAtom.store(true, std::memory_order_release);
    }
}

void shutdownMainLoopDispatch() {
    wl_event_source* src = nullptr;
    int fd = -1;
    {
        std::lock_guard<std::mutex> lk(s_mtx);
        s_activeAtom.store(false, std::memory_order_release);
        s_active = false;
        s_signaled = false;
        s_queue.clear();
        src = s_source;
        s_source = nullptr;
        fd = s_eventFd;
        s_eventFd = -1;
    }

    if (src) wl_event_source_remove(src);
    if (fd >= 0) ::close(fd);
}

bool postToMainLoop(std::function<void()> fn) {
    if (!fn) return false;
    std::lock_guard<std::mutex> lk(s_mtx);
    if (!s_active || s_eventFd < 0) return false;

    s_queue.push_back(std::move(fn));
    if (!s_signaled) {
        uint64_t one = 1;
        ssize_t n = ::write(s_eventFd, &one, sizeof(one));
        if (n == static_cast<ssize_t>(sizeof(one)) || (n < 0 && errno == EAGAIN)) {
            s_signaled = true;
        }
    }
    return true;
}

void postDamageMonitor() {
    postToMainLoop([]() {
        if (Desktop::focusState() && g_pHyprRenderer) {
            if (auto m = Desktop::focusState()->monitor()) {
                g_pHyprRenderer->damageMonitor(m);
            }
        }
    });
}
