/*
 * ENet's own function for this, in enet/unix.c, does not include <3ds.h>. So
 * the compiler does not know that svcSleepThread() takes 64 bits and only sets
 * half of them. Instead of a microsecond, the thread for the control stream
 * then sleeps for 4.3 seconds or a multiple of that, and leaving a stream has
 * to wait for it. The Makefile redirects all calls to the function below.
 */
#include <3ds.h>
#include <enet/enet.h>
#include <poll.h>

// Each look takes time away from receiving the picture
#define MS_BETWEEN_LOOKS 10

int __wrap_enet_socket_wait(ENetSocket socket, enet_uint32 *condition,
                            enet_uint32 timeout) {
    struct pollfd look = {.fd = socket};
    if (*condition & ENET_SOCKET_WAIT_SEND) {
        look.events |= POLLOUT;
    }
    if (*condition & ENET_SOCKET_WAIT_RECEIVE) {
        look.events |= POLLIN;
    }
    *condition = ENET_SOCKET_WAIT_NONE;

    u64 start = osGetTime();
    int found;
    // With a timeout, poll() would not return early on the 3DS
    while ((found = poll(&look, 1, 0)) == 0) {
        u64 waited = osGetTime() - start;
        if (waited >= timeout) {
            return 0;
        }
        s64 left = timeout - waited;
        s64 ms = left < MS_BETWEEN_LOOKS ? left : MS_BETWEEN_LOOKS;
        svcSleepThread(ms * 1000 * 1000);
    }
    if (found < 0) {
        return -1;
    }

    if (look.revents & POLLOUT) {
        *condition |= ENET_SOCKET_WAIT_SEND;
    }
    if (look.revents & POLLIN) {
        *condition |= ENET_SOCKET_WAIT_RECEIVE;
    }
    return 0;
}
