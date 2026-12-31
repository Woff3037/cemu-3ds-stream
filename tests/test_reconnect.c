// Moonlight's input code, when a stream ends with a controller message that
// was never sent, and the next one starts. run.sh compiles it with -Dfree=clear,
// so that a message which was freed is empty, and using it gets noticed.
#include "Limelight-internal.h"
#include <malloc.h>
#include <stdio.h>
#include <unistd.h>

STREAM_CONFIGURATION StreamConfig;
CONNECTION_LISTENER_CALLBACKS ListenerCallbacks;
int AppVersionQuad[4] = {7, 1, 431, -1}; // as Sunshine
uint32_t SunshineFeatureFlags = LI_FF_CONTROLLER_TOUCH_EVENTS;
struct sockaddr_storage RemoteAddr;
SOCKADDR_LEN AddrLen;

static volatile int sent, broken;

void clear(void *memory) {
    if (memory != NULL) {
        memset(memory, 0, malloc_usable_size(memory));
    }
}

int sendInputPacketOnControlStream(unsigned char *data, int length,
                                   uint8_t channel, uint32_t flags, bool more) {
    if (broken) {
        usleep(100 * 1000); // so that more messages pile up
        return -1;
    }
    if (length == sizeof(NV_MULTI_CONTROLLER_PACKET)) { // and nothing else
        sent++;
    }
    return 0;
}
void flushInputOnControlStream(void) {}
bool isControlDataInTransit(void) { return false; }
static void terminated(int code) {}
static void message(const char *format, ...) {}

static void begin(void) {
    initializeInputStream();
    startInputStream();
}
static void end(void) {
    stopInputStream();
    destroyInputStream();
}
static void move(int x) {
    LiSendMultiControllerEvent(0, 3, 0, 0, 0, x, 0, 0, 0);
}

int main(void) {
    ListenerCallbacks.connectionTerminated = terminated;
    ListenerCallbacks.logMessage = message;

    begin();
    broken = 1;
    move(1);
    usleep(20 * 1000);
    move(2); // waits, and never gets sent
    end();

    broken = 0;
    begin();
    sent = 0;
    move(3);
    usleep(50 * 1000);
    int arrived = sent;
    end();
    printf("%s  reconnect: the controller works after a broken stream\n",
           arrived ? "PASS" : "FAIL");
    return !arrived;
}
