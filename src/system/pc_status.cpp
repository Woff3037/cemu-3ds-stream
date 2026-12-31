#include "pc_status.hpp"
#include "../../libgamestream/client.h"
#include "dispatcher.hpp"
#include "font_bgr.h"
#include "pc_status_page.hpp"

#include <3ds.h>

#include <arpa/inet.h>
#include <atomic>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>

namespace pc_status {
namespace {

constexpr u64 ASK_EVERY = 1000;      // ms
constexpr u64 SILENT_AFTER = 4000;   // ms
constexpr u64 REALLY_WITHIN = 4000;  // ms, for the second tap
constexpr int TRIES = 4;             // to send an order
constexpr size_t STACK_SIZE = 0x10000; // signing needs some

Thread thread = nullptr;
std::atomic<bool> running{false};
std::atomic<bool> visible{false};
std::atomic<bool> falls_asleep{false};
char address[256];
int port;

LightLock lock; // for these three
View view;
char wanted_value;
u64 first_tap_at;

void post(MessageType what) {
    MessageDispatcher::get_instance()->post(
        std::make_shared<GenericEventMsg>(what));
}

int connect_to_pc() {
    hostent *host = gethostbyname(address);
    if (host == nullptr || host->h_addrtype != AF_INET) {
        return -1;
    }
    sockaddr_in pc = {};
    pc.sin_family = AF_INET;
    pc.sin_port = htons(port);
    memcpy(&pc.sin_addr, host->h_addr_list[0], sizeof(pc.sin_addr));

    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        return -1;
    }
    if (connect(sock, reinterpret_cast<sockaddr *>(&pc), sizeof(pc)) != 0 ||
        fcntl(sock, F_SETFL, fcntl(sock, F_GETFL, 0) | O_NONBLOCK) != 0) {
        close(sock);
        return -1;
    }
    return sock;
}

void send_order(int sock, const uint8_t *number, char order, char value) {
    std::string message(SIGNED);
    message.append(reinterpret_cast<const char *>(number), NUMBER_SIZE);
    message += order;
    message += value;
    unsigned char signature[512];
    size_t length =
        gs_sign(message.data(), message.size(), signature, sizeof(signature));
    if (length == 0) {
        return;
    }
    std::string packet(MAGIC, sizeof(MAGIC));
    packet += message.substr(strlen(SIGNED));
    packet.append(reinterpret_cast<const char *>(signature), length);
    send(sock, packet.data(), packet.size(), 0);
}

void loop(void *) {
    int sock = -1;
    u64 ask_at = 0, answer_at = 0, proved_at = 0;
    int tries = 0;
    char trying = 0;

    while (running) {
        u64 now = osGetTime();
        if (!visible) {
            if (sock >= 0) {
                close(sock);
                sock = -1;
            }
            trying = 0;
            svcSleepThread(100 * 1000 * 1000);
            continue;
        }
        if (sock < 0) {
            sock = connect_to_pc();
            ask_at = 0;
            answer_at = proved_at = now;
        }
        if (sock >= 0 && now >= ask_at) {
            send(sock, MAGIC, sizeof(MAGIC), 0);
            ask_at = now + ASK_EVERY;
        }

        uint8_t data[1024];
        ssize_t size = sock < 0 ? -1 : recv(sock, data, sizeof(data), 0);
        Answer answer;
        bool changed = false;
        char order = 0, value = 0;
        if (size > 0 && read_answer(data, size, answer)) {
            answer_at = now;
            LightLock_Lock(&lock);
            if (answer.full) {
                proved_at = now;
                view.state = View::OPEN;
                view.answer = answer;
                if (view.pending != trying) {
                    trying = view.pending;
                    tries = 0;
                }
                if (trying && (current_value(answer, trying) == wanted_value ||
                               tries >= TRIES)) {
                    view.pending = trying = 0;
                } else if (trying) {
                    order = trying;
                    value = wanted_value;
                    tries++;
                }
            } else {
                order = '?';
                value = '0';
                if (now > proved_at + SILENT_AFTER) {
                    view.state = View::REFUSED;
                }
            }
            changed = true;
            LightLock_Unlock(&lock);
            if (answer.full && answer.sleeps == '1') {
                falls_asleep = true;
                post(MessageType::EXIT_STREAM);
            } else if (order) {
                send_order(sock, answer.number, order, value);
            }
        }

        LightLock_Lock(&lock);
        if (now > answer_at + SILENT_AFTER && view.state != View::SILENT) {
            view.state = View::SILENT;
            view.pending = 0;
            changed = true;
        }
        if (view.really_sleep && now > first_tap_at + REALLY_WITHIN) {
            view.really_sleep = false;
            changed = true;
        }
        // A tap should not have to wait for the next question
        if (view.pending != 0 && view.pending != trying) {
            ask_at = 0;
        }
        LightLock_Unlock(&lock);
        if (changed && visible) {
            post(MessageType::PC_STATUS_CHANGED);
        }
        svcSleepThread(50 * 1000 * 1000);
    }
    if (sock >= 0) {
        close(sock);
    }
}

} // namespace

void show(bool now_visible) {
    LightLock_Lock(&lock);
    view = View();
    LightLock_Unlock(&lock);
    visible = now_visible;
    if (now_visible) {
        post(MessageType::PC_STATUS_CHANGED);
    }
}

bool tap(int x, int y) {
    const Button *button = button_at(x, y);
    if (button == nullptr) {
        return false;
    }
    if (button->order == 0) {
        return true;
    }
    LightLock_Lock(&lock);
    char value = next_value(view.answer, button->order);
    if (view.state == View::OPEN && view.pending == 0 && value != 0) {
        if (button->order == 'Z' && !view.really_sleep) {
            view.really_sleep = true;
            first_tap_at = osGetTime();
        } else {
            view.really_sleep = false;
            view.pending = button->order;
            wanted_value = value;
        }
    }
    LightLock_Unlock(&lock);
    post(MessageType::PC_STATUS_CHANGED);
    return false;
}

const uint8_t *picture() {
    static uint16_t pixels[WIDTH * HEIGHT];
    LightLock_Lock(&lock);
    View now = view;
    LightLock_Unlock(&lock);
    paint(now, pixels, reinterpret_cast<const uint16_t *>(font_bgr));
    return reinterpret_cast<const uint8_t *>(pixels);
}

bool pc_falls_asleep() { return falls_asleep; }

void start(const char *pc, int sunshine_port) {
    snprintf(address, sizeof(address), "%s", pc);
    port = (sunshine_port ? sunshine_port : PORT - PORT_OFFSET) + PORT_OFFSET;
    LightLock_Init(&lock);
    view = View();
    visible = falls_asleep = false;
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    running = true;
    thread = threadCreate(loop, nullptr, STACK_SIZE, priority, -1, false);
}

void stop() {
    if (thread != nullptr) {
        running = false;
        threadJoin(thread, U64_MAX);
        threadFree(thread);
        thread = nullptr;
    }
}

} // namespace pc_status
