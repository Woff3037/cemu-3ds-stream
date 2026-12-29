#include "../src/audio/microphone_switch.hpp"
#include "../src/input/motion.hpp"
#include "../src/system/lid.hpp"
#include "../src/system/open_game.hpp"
#include "../src/system/stream_profile.hpp"
#include "../src/system/wifi_link.hpp"
#include "../src/wiiu_layout.hpp"
#include <cstdio>
#include <vector>

static int failures = 0;
static void check(bool ok, const char *what) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    failures += !ok;
}
static bool near(float a, float b, float tolerance) {
    return std::fabs(a - b) <= tolerance;
}

// A console with up to three saved networks
struct FakeWifi {
    std::vector<std::string> slots;
    std::vector<std::string> in_range;
    int first_bit = 0; // which bit the console uses for the first slot
    std::string network = "";
    bool cancel = false;
    int appears = 0; // the hotspot is only there from this attempt on
    std::string falls_back = ""; // joins this by itself after a failure
    int attempts = 0, disconnects = 0;

    std::string current() { return network; }
    std::string saved(int i) { return i < (int)slots.size() ? slots[i] : ""; }
    void disconnect() {
        network = "";
        disconnects++;
    }
    wifi_link::Attempt connect(unsigned mask) {
        attempts++;
        if (cancel) {
            return wifi_link::Attempt::CANCELLED;
        }
        for (size_t i = 0; network.empty() && i < slots.size(); i++) {
            for (auto &name : in_range) {
                if ((mask >> (i + first_bit) & 1) && name == slots[i] &&
                    (name != wifi_link::NETWORK || attempts >= appears)) {
                    network = name;
                }
            }
        }
        if (network.empty()) {
            network = falls_back;
            return wifi_link::Attempt::TIMED_OUT;
        }
        return wifi_link::Attempt::FINISHED;
    }
};

static void test_wifi_link() {
    using wifi_link::join;
    using wifi_link::Result;
    const std::string pc = wifi_link::NETWORK;

    FakeWifi there{{"Home", pc}, {"Home", pc}};
    there.network = pc;
    check(join(there) == Result::CONNECTED && there.attempts == 0,
          "link: nothing to do when already connected");

    bool all = true;
    for (int first_bit : {0, 1}) {
        for (int slot = 0; slot < 3; slot++) {
            FakeWifi wifi{{"Home", "Work", "Cafe"}, {"Home", "Work", "Cafe", pc}};
            wifi.slots[slot] = pc;
            wifi.first_bit = first_bit;
            wifi.network = slot == 0 ? "Work" : "Home";
            all &= join(wifi) == Result::CONNECTED && wifi.network == pc;
        }
    }
    check(all, "link: leaves another network, for any slot and numbering");

    FakeWifi offline{{"Home", pc}, {pc}};
    check(join(offline) == Result::CONNECTED && offline.disconnects == 0,
          "link: does not restart the radio when offline");

    FakeWifi unknown{{"Home"}, {"Home", pc}};
    unknown.network = "Home";
    check(join(unknown) == Result::NOT_SAVED && unknown.network == "Home",
          "link: stays on the old network when the hotspot is not saved");

    FakeWifi off{{"Home", pc}, {"Home"}};
    off.network = "Home";
    check(join(off) == Result::NOT_FOUND &&
              off.attempts == wifi_link::ATTEMPTS,
          "link: gives up in the end when the hotspot is off");

    all = true;
    for (int first_bit : {0, 1}) {
        for (int appears = 1; appears <= wifi_link::ATTEMPTS - 2; appears++) {
            for (const char *back : {"", "Home"}) {
                FakeWifi late{{"Home", pc, "Cafe"}, {"Home", pc, "Cafe"}};
                late.first_bit = first_bit;
                late.appears = appears;
                late.falls_back = back;
                all &= join(late) == Result::CONNECTED && late.network == pc &&
                       late.attempts <= appears + 2;
            }
        }
    }
    check(all, "link: waits for a hotspot that starts later");

    FakeWifi woken{{"Home", pc}, {"Home", pc}};
    check(join(woken, "Home") == Result::CONNECTED && woken.network == "Home",
          "link: finds any other saved network again after sleep mode");

    FakeWifi cancelled{{"Home", pc}, {"Home", pc}};
    cancelled.cancel = true;
    check(join(cancelled) == Result::CANCELLED && cancelled.attempts == 1,
          "link: B cancels at once");

    using wifi_link::in_use;
    FakeWifi home{{"Home", pc}, {"Home", pc}}, nowhere{{"Home", pc}, {}};
    home.network = "Home";
    check(in_use(there, wifi_link::PC_ADDRESS) &&
              !in_use(there, "192.168.1.10") &&
              !in_use(home, wifi_link::PC_ADDRESS) &&
              !in_use(home, "192.168.1.10") &&
              !in_use(nowhere, wifi_link::PC_ADDRESS),
          "link: the microphone needs the hotspot and the PC's address there");
}

static void test_microphone() {
    using namespace microphone;
    check(starts_on(true, true) && !starts_on(true, false) &&
              !starts_on(false, true) && !starts_on(false, false),
          "microphone: only the direct link starts with it on");
    check(page(false, false, true) == Page::WARNING &&
              page(false, false, false) == Page::WARNING &&
              page(false, true, true) == Page::OFF &&
              page(false, true, false) == Page::OFF,
          "microphone: the warning comes before it goes on elsewhere");
    check(page(true, true, true) == Page::ON &&
              page(true, false, true) == Page::ON_EXPOSED &&
              page(true, true, false) == Page::REFUSED &&
              page(true, false, false) == Page::REFUSED,
          "microphone: says when it is on, exposed, or refused by the PC");
}

static void test_stream_profile() {
    using namespace stream_profile;
    auto home = place(false, "192.168.1.5", 47989);
    auto phone = place(true, "192.168.43.1", 47989);
    check(find({}, home, false) == NORMAL && find({}, phone, true) == PHONE,
          "size: normal at home, small through a phone");
    check(phone == place(true, "10.1.2.3", 47989) &&
              home != place(false, "192.168.1.6", 47989),
          "size: one entry for every phone address, one for each PC address");

    Profiles saved = {{phone, {30, 800, 1024}}, {home, {60, 5000, 1392}}};
    std::stringstream file;
    write(file, saved);
    auto loaded = read(file);
    check(loaded == saved && find(loaded, phone, true).bitrate == 800 &&
              find(loaded, home, false).bitrate == 5000 &&
              find(loaded, "10.42.73.1:47989", false) == NORMAL,
          "size: changes come back, and only where they were made");

    std::stringstream broken("\n" + phone + " 0 0 0\n" + home +
                             " x\nother 30 900 1024\r\n");
    loaded = read(broken);
    check(loaded.size() == 1 && loaded["other"].packet_size == 1024,
          "size: skips broken lines");
}

static void test_lid() {
    lid::Watch watch;
    bool open = watch.update(false, 1000), at_once = watch.update(true, 1100);
    check(!open && !at_once && !watch.update(true, 1599) &&
              watch.update(true, 1600),
          "lid: counts as closed after half a second");
    lid::Watch bumped;
    bumped.update(true, 1000);
    bumped.update(false, 1300);
    check(!bumped.update(true, 1600) && !bumped.update(true, 2000),
          "lid: a short bump does not end the game");
}

static void test_open_game() {
    const std::vector<int> ids{7, 8};
    const std::vector<std::string> names{"Mario", "Zelda"};
    check(find_open_game(ids, names, 0, false, "Mario") == -1,
          "games: nothing is open after a fresh start");
    check(find_open_game(ids, names, 8, false, "Mario") == 1,
          "games: the PC knows better than we do what is open");
    check(find_open_game(ids, names, 0, true, "Mario") == 0,
          "games: an open game that Sunshine forgot is the last one");
    check(find_open_game(ids, names, 0, true, "Gone") == -1 &&
              find_open_game({}, {}, 9, true, "Mario") == -1,
          "games: a game that is not in the list any more");
}

int main() {
    test_wifi_link();
    test_microphone();
    test_open_game();
    test_lid();
    test_stream_profile();

    // --- touch
    auto top_left = wiiu::touch_to_stick(0, wiiu::PAD_Y);
    auto bottom_right =
        wiiu::touch_to_stick(319, wiiu::PAD_Y + wiiu::PAD_H - 1);
    check(top_left.x == -32767 && top_left.y == 32767, "touch: top left");
    check(bottom_right.x == 32767 && bottom_right.y == -32767,
          "touch: bottom right");
    auto above = wiiu::touch_to_stick(160, 0);
    check(above.y == 32767, "touch: dragging off the picture stops at its edge");
    check(!wiiu::on_gamepad(29) && wiiu::on_gamepad(30) &&
              wiiu::on_gamepad(209) && !wiiu::on_gamepad(210),
          "touch: black bars do not count");

    // --- motion directions
    auto flat = accel_to_moonlight(0, -512, 0);
    check(near(flat.y, 9.80665f, 0.001f) && flat.x == 0 && flat.z == 0,
          "accel: lying flat is 1 g upwards");
    auto spin = gyro_to_moonlight(0, 144, 0, 14.375f);
    check(near(spin.y, 10.017f, 0.01f), "gyro: keeps fractions of a degree");

    // --- drift
    const float dt = 0.01f;
    const MotionVec gravity{0, 9.8f, 0};
    GyroDriftFilter filter;
    MotionVec out;
    for (int i = 0; i < 100; i++) {
        float noise = (i % 2) ? 0.2f : -0.2f;
        out = filter.update({-5 + noise, 2 + noise, 0}, gravity, dt);
    }
    check(filter.is_calibrated() && near(out.x, 0, 0.3f) &&
              near(out.y, 0, 0.3f),
          "drift: gone after a second at rest");
    out = filter.update({85, 2, 0}, gravity, dt);
    check(near(out.x, 90, 0.3f), "drift: a real turn comes through in full");

    GyroDriftFilter moving;
    for (int i = 0; i < 300; i++) {
        out = moving.update({40 * std::sin(i * 0.1f), 0, 0}, gravity, dt);
    }
    check(!moving.is_calibrated(), "drift: not learned while moving");

    GyroDriftFilter turning;
    for (int i = 0; i < 300; i++) {
        out = turning.update({0, 30, 0}, gravity, dt);
    }
    check(near(out.y, 30, 0.01f), "drift: a steady fast turn is not drift");

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures != 0;
}
