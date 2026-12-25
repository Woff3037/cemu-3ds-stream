/*
 * Distributed under the terms of the GNU GPL v3 or later, like the rest of
 * this project.
 */
#include "wifi_link.hpp"

#include <3ds.h>
#include <stdio.h>

namespace {

constexpr u32 STATUS_CONNECTED = 3;
constexpr int CONNECT_TIMEOUT_MS = 15000;

void sleep_ms(s64 ms) { svcSleepThread(ms * 1000 * 1000); }

class ConsoleWifi {
  public:
    std::string current() {
        u32 status = 0;
        char ssid[0x40] = {};
        if (R_FAILED(ACU_GetStatus(&status)) || status != STATUS_CONNECTED ||
            R_FAILED(ACU_GetSSID(ssid))) {
            return "";
        }
        return ssid;
    }

    std::string saved(int slot) {
        char ssid[0x40] = {};
        if (R_FAILED(ACI_LoadNetworkSetting(slot)) ||
            R_FAILED(ACI_GetNetworkWirelessEssidSecuritySsid(ssid))) {
            return "";
        }
        return ssid;
    }

    // System programs keep the connection open as well, so closing ours is
    // not enough. Switching the radio off and on ends it for everyone.
    void disconnect() {
        printf("Leaving %s...\n", current().c_str());
        if (R_FAILED(nwmExtInit())) {
            return;
        }
        NWMEXT_ControlWirelessEnabled(false);
        sleep_ms(1000);
        NWMEXT_ControlWirelessEnabled(true);
        nwmExtExit();
        sleep_ms(1000);
    }

    wifi_link::Attempt connect(unsigned mask) {
        printf("Looking for %s... (B to cancel)\n", wifi_link::NETWORK);
        // A new session drops an attempt that is still running. The session
        // has to stay open afterwards, because it holds the connection.
        acExit();
        acInit();
        acuConfig config = {};
        ACU_CreateDefaultConfig(&config);
        ACU_SetNetworkArea(&config, 2);
        ACU_SetAllowApType(&config, mask);
        ACU_SetRequestEulaVersion(&config);

        Handle done = 0;
        if (R_FAILED(svcCreateEvent(&done, RESET_ONESHOT))) {
            return wifi_link::Attempt::TIMED_OUT;
        }
        auto result = wifi_link::Attempt::TIMED_OUT;
        ::Result status = ACU_ConnectAsync(&config, done);
        if (R_FAILED(status)) {
            printf("Could not start connecting: %08lX\n", status);
            sleep_ms(1000);
        } else {
            u64 end = osGetTime() + CONNECT_TIMEOUT_MS;
            while (osGetTime() < end) {
                // A timeout is a positive code, so compare with 0 exactly
                if (svcWaitSynchronization(done, 0) == 0) {
                    result = wifi_link::Attempt::FINISHED;
                    break;
                }
                hidScanInput();
                if (!aptMainLoop() || (hidKeysDown() & KEY_B)) {
                    result = wifi_link::Attempt::CANCELLED;
                    break;
                }
                gspWaitForVBlank();
            }
        }
        svcCloseHandle(done);
        return result;
    }
};

} // namespace

wifi_link::Result wifi_link::join() {
    ConsoleWifi wifi;
    return join(wifi);
}
