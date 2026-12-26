#include "microphone.hpp"
#include "../system/dispatcher.hpp"

#include <3ds.h>

#include <arpa/inet.h>
#include <atomic>
#include <fcntl.h>
#include <malloc.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

namespace microphone {
namespace {

constexpr char MAGIC[] = {'3', 'M', 'I', 'C'};
constexpr u32 BUFFER_SIZE = 0x4000;  // half a second
constexpr u32 PACKET_SIZE = 512;     // 16 ms
constexpr u64 ASK_EVERY = 500;       // ms
constexpr u64 ANSWER_LASTS = 2000;   // ms
constexpr u8 GAIN = 43;              // 32 dB, as Nintendo's own software has it

Thread thread = nullptr;
std::atomic<bool> running{false};
std::atomic<bool> on{false};
std::atomic<bool> answers{true};
bool direct_link = false;
char address[256];
int port;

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

class Recorder {
  public:
    ~Recorder() { off(); }

    bool on() {
        if (buffer != nullptr) {
            return true;
        }
        buffer = static_cast<u8 *>(memalign(0x1000, BUFFER_SIZE));
        if (buffer == nullptr) {
            return false;
        }
        if (R_FAILED(micInit(buffer, BUFFER_SIZE))) {
            free(buffer);
            buffer = nullptr;
            return false;
        }
        size = micGetSampleDataSize() & ~1u;
        position = 0;
        MICU_SetGain(GAIN);
        MICU_SetClamp(true);
        if (R_FAILED(MICU_StartSampling(MICU_ENCODING_PCM16_SIGNED,
                                        MICU_SAMPLE_RATE_16360, 0, size,
                                        true))) {
            off();
            return false;
        }
        return true;
    }

    void off() {
        if (buffer != nullptr) {
            MICU_StopSampling();
            micExit();
            free(buffer);
            buffer = nullptr;
        }
    }

    // Copies the next PACKET_SIZE bytes, once there are that many
    bool read(u8 *target) {
        u32 end = micGetLastSampleOffset() & ~1u;
        if (buffer == nullptr || end >= size ||
            (end + size - position) % size < PACKET_SIZE) {
            return false;
        }
        for (u32 i = 0; i < PACKET_SIZE; i++) {
            target[i] = buffer[(position + i) % size];
        }
        position = (position + PACKET_SIZE) % size;
        return true;
    }

  private:
    u8 *buffer = nullptr;
    u32 size = 0;
    u32 position = 0;
};

// An empty packet asks whether a game listens. The answer is one byte, 0 or 1,
// or none at all while the switch on the PC is off. Packets with sound have a
// number, so that the PC can drop late ones.
void loop(void *) {
    int sock = -1;
    Recorder recorder;
    u8 packet[sizeof(MAGIC) + 2 + PACKET_SIZE];
    memcpy(packet, MAGIC, sizeof(MAGIC));
    u16 number = 0;
    u64 ask_at = 0;
    u64 wanted_until = 0;
    u64 answers_until = osGetTime() + ANSWER_LASTS;
    Page shown = current_page();

    while (running) {
        u64 now = osGetTime();
        if (!on) {
            if (sock >= 0) {
                close(sock);
                sock = -1;
            }
            ask_at = wanted_until = 0;
            answers_until = now + ANSWER_LASTS; // once it is on
        } else if (sock < 0) {
            sock = connect_to_pc();
        }

        if (sock >= 0 && now >= ask_at) {
            send(sock, packet, sizeof(MAGIC), 0);
            ask_at = now + ASK_EVERY;
        }
        u8 answer[sizeof(MAGIC) + 1];
        while (sock >= 0 &&
               recv(sock, answer, sizeof(answer), 0) == sizeof(answer)) {
            if (memcmp(answer, MAGIC, sizeof(MAGIC)) == 0) {
                wanted_until = answer[sizeof(MAGIC)] ? now + ANSWER_LASTS : 0;
                answers_until = now + ANSWER_LASTS;
            }
        }

        bool recording = now < wanted_until && recorder.on();
        if (!recording) {
            recorder.off();
            wanted_until = 0;
        }
        while (recording && on &&
               recorder.read(packet + sizeof(MAGIC) + 2)) {
            memcpy(packet + sizeof(MAGIC), &number, 2);
            number++;
            send(sock, packet, sizeof(packet), 0);
        }

        answers = now < answers_until;
        if (current_page() != shown) {
            shown = current_page();
            MessageDispatcher::get_instance()->post(
                std::make_shared<GenericEventMsg>(
                    MessageType::MICROPHONE_CHANGED));
        }
        svcSleepThread((recording ? 8 : 100) * 1000 * 1000);
    }
    if (sock >= 0) {
        close(sock);
    }
}

} // namespace

void set(bool switched_on) { on = switched_on; }

bool is_on() { return on; }

Page current_page() { return page(on, direct_link, answers); }

void start(const char *pc, int sunshine_port, bool switched_on, bool direct) {
    snprintf(address, sizeof(address), "%s", pc);
    port = (sunshine_port ? sunshine_port : PORT - PORT_OFFSET) + PORT_OFFSET;
    on = switched_on;
    direct_link = direct;
    answers = true;
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    running = true;
    thread = threadCreate(loop, nullptr, 0x4000, priority, -1, false);
}

void stop() {
    if (thread != nullptr) {
        running = false;
        threadJoin(thread, U64_MAX);
        threadFree(thread);
        thread = nullptr;
    }
}

} // namespace microphone
