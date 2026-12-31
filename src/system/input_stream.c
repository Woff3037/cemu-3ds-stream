/*
 * Moonlight's own input code, plus one repair. The Makefile leaves out the
 * original file, because this one contains it.
 *
 * It remembers the controller message that still waits to be sent, to update it
 * in place. If the connection breaks at that moment, the message is freed but
 * still remembered, and the next stream writes into memory that belongs to
 * something else by then. That crashed the app after the Wi-Fi was gone.
 */
#define initializeInputStream initialize_and_remember
#include "../../third_party/moonlight-common-c/src/InputStream.c"
#undef initializeInputStream

int initializeInputStream(void) {
    memset(currentQueuedControllerPacket, 0,
           sizeof(currentQueuedControllerPacket));
    return initialize_and_remember();
}
