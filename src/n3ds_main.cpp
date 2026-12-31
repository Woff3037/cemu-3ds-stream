/*
 * This file is part of Moonlight Embedded.
 *
 * Copyright (C) 2015-2019 Iwan Timmer
 *
 * Moonlight is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * Moonlight is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Moonlight; if not, see <http://www.gnu.org/licenses/>.
 */

#include "audio/audio.h"
#include "audio/microphone.hpp"
#include "system/open_game.hpp"
#include "system/pc_status.hpp"
#include "config.hpp"
#include "input/n3ds_input.hpp"
#include "system/dispatcher.hpp"
#include "system/lid.hpp"
#include "system/n3ds_connection.hpp"
#include "system/pair_record.hpp"
#include "system/stream_profile.hpp"
#include "system/wifi_link.hpp"
#include "video/video.hpp"
#include "wiiu_layout.hpp"

#include <3ds.h>
#include <Limelight.h>

#include <client.h>
#include <discover.h>
#include <http.h>

#include <algorithm>
#include <arpa/inet.h>
#include <errno.h>
#include <exception>
#include <fcntl.h>
#include <fstream>
#include <malloc.h>
#include <netdb.h>
#include <netinet/in.h>
#include <openssl/rand.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#define SOC_ALIGN 0x1000
// 0x40000 for each enet host (2 hosts total)
// 0x40000 for each platform socket (2 sockets total)
#define SOC_BUFFERSIZE 0x100000

#define MAX_INPUT_CHAR 60
#define MAX_MENU_ROWS 16

#define DIRECT_LINK "direct link (PC hotspot)"
#define CLOSE_APP "close the app"

static u32 *SOC_buffer = NULL;

// aptMainLoop for the menus. It opens the HOME Menu if HOME was pressed.
static bool menu_main_loop() {
    if (aptShouldJumpToHome()) {
        finish_video_chip_shutdown();
    }
    return aptMainLoop();
}

static inline void wait_for_button(std::string prompt = "") {
    if (prompt.empty()) {
        printf("\nPress any button to continue\n");
    } else {
        printf("\n%s\n", prompt.c_str());
    }
    while (menu_main_loop()) {
        gfxSwapBuffers();
        gfxFlushBuffers();
        gspWaitForVBlank();

        hidScanInput();
        u32 kDown = hidKeysDown();

        if (kDown)
            break;
    }
}

static void n3ds_exit_handler(void) {
    NDMU_UnlockState();
    NDMU_LeaveExclusiveState();
    ndmuExit();
    irrstExit();
    SOCU_ShutdownSockets();
    SOCU_CloseSockets();
    socExit();
    free(SOC_buffer);
    romfsExit();
    aptExit();
    gfxExit();
    acExit();
}

static int console_selection_prompt(std::string prompt,
                                    std::vector<std::string> options,
                                    int default_idx) {
    int option_idx = default_idx;
    int last_option_idx = -1;
    while (menu_main_loop()) {
        if (option_idx != last_option_idx) {
            consoleClear();
            if (!prompt.empty()) {
                printf("%s\n", prompt.c_str());
            }
            printf("Press up/down to select\n");
            printf("Press A to confirm\n");
            printf("Press B to go back\n\n");

            // Only as many as fit on the screen, around the selected one
            int count = options.size();
            int first = std::max(
                0, std::min(option_idx - MAX_MENU_ROWS / 2,
                            count - MAX_MENU_ROWS));
            int last = std::min(count, first + MAX_MENU_ROWS);
            for (int i = first; i < last; i++) {
                printf("%s%.48s\n", i == option_idx ? ">" : "",
                       options[i].c_str());
            }
            if (count > MAX_MENU_ROWS) {
                printf("\n%d of %d\n", option_idx + 1, count);
            }
            last_option_idx = option_idx;
        }

        gfxSwapBuffers();
        gfxFlushBuffers();
        gspWaitForVBlank();

        hidScanInput();
        u32 kDown = hidKeysDown();

        if (kDown & KEY_A) {
            consoleClear();
            return option_idx;
        }
        if (kDown & KEY_B) {
            consoleClear();
            return -1;
        }
        if (kDown & KEY_DOWN) {
            if (option_idx < options.size() - 1) {
                option_idx++;
            }
        } else if (kDown & KEY_UP) {
            if (option_idx > 0) {
                option_idx--;
            }
        }
    }

    exit(0);
}

static std::string prompt_for_action(PSERVER_DATA server) {
    if (server->paired) {
        std::vector<std::string> actions = {
            "stream",
            "quit stream",
            "stream settings",
            "unpair",
        };
        int idx = console_selection_prompt("Select an action", actions, 0);
        if (idx < 0) {
            return "";
        }
        return actions[idx];
    }
    std::vector<std::string> actions = {"pair"};
    int idx = console_selection_prompt("Select an action", actions, 0);
    if (idx < 0) {
        return "";
    }
    return actions[idx];
}

static std::string prompt_for_address() {
    auto address_list = list_paired_addresses();
    address_list.insert(address_list.begin(), DIRECT_LINK);
    address_list.push_back("new");
    address_list.push_back(CLOSE_APP);
    int idx =
        console_selection_prompt("Select a server address", address_list, 0);
    if (idx < 0) {
        return "";
    } else if (address_list[idx] == CLOSE_APP) {
        finish_video_chip_shutdown();
        exit(0);
    } else if (address_list[idx] != "new") {
        return address_list[idx];
    }

    // Prompt users for a custom address
    SwkbdState swkbd;
    char *addr_buff = (char *)malloc(MAX_INPUT_CHAR);
    swkbdInit(&swkbd, SWKBD_TYPE_NORMAL, 3, -1);
    swkbdSetHintText(&swkbd, "Address of host to connect to");
    finish_video_chip_shutdown();
    swkbdInputText(&swkbd, addr_buff, MAX_INPUT_CHAR);
    std::string addr_string = std::string(addr_buff);
    free(addr_buff);
    trim(addr_string);
    return addr_string;
}

static VIDEO_DECODER_TYPE
prompt_for_video_decoder(VIDEO_DECODER_TYPE default_val) {
    std::vector<std::string> decoders = {
        "hardware (fast, *new* 3DS only)",
        "software (slow)",
        "disable video",
    };
    int idx = console_selection_prompt("Select a video option", decoders,
                                       (int)default_val);
    if (idx < 0) {
        return default_val;
    }
    return (VIDEO_DECODER_TYPE)idx;
}

static bool prompt_for_boolean(std::string prompt, bool default_val) {
    std::vector<std::string> options = {
        "true",
        "false",
    };
    int idx = console_selection_prompt(prompt, options, default_val ? 0 : 1);
    if (idx < 0) {
        idx = default_val ? 0 : 1;
    }
    return idx == 0;
}

static int prompt_for_int(std::string initial_text) {
    char *setting_buff = (char *)malloc(MAX_INPUT_CHAR);
    memset(setting_buff, 0, MAX_INPUT_CHAR);

    SwkbdState swkbd;
    swkbdInit(&swkbd, SWKBD_TYPE_NUMPAD, 1, 8);
    swkbdSetInitialText(&swkbd, initial_text.c_str());
    finish_video_chip_shutdown();
    swkbdInputText(&swkbd, setting_buff, MAX_INPUT_CHAR);
    std::string setting_str = std::string(setting_buff);

    free(setting_buff);
    trim(setting_str);
    return std::stoi(setting_str);
}

// Where we are connected to, and so which size of the stream counts
static std::string stream_place;
static bool relayed = false;

static stream_profile::Profile stream_size(PCONFIGURATION config) {
    return {config->stream.fps, config->stream.bitrate,
            config->stream.packetSize};
}

static stream_profile::Profiles load_profiles() {
    std::ifstream file(PROFILES_FILE_PATH);
    return stream_profile::read(file);
}

static void use_profile(PCONFIGURATION config, PSERVER_DATA server) {
    relayed = gs_page_says(server, stream_profile::RELAY_QUESTION,
                           stream_profile::RELAY_ANSWER);
    stream_place =
        stream_profile::place(relayed, config->address, config->port);
    auto size = stream_profile::find(load_profiles(), stream_place, relayed);
    config->stream.fps = size.fps;
    config->stream.bitrate = size.bitrate;
    config->stream.packetSize = size.packet_size;
}

static void save_profile(PCONFIGURATION config) {
    auto profiles = load_profiles();
    auto size = stream_size(config);
    // Do not write down what is normal here anyway
    if (size == stream_profile::find(profiles, stream_place, relayed)) {
        return;
    }
    profiles[stream_place] = size;
    std::ofstream file(PROFILES_FILE_PATH);
    stream_profile::write(file, profiles);
}

static void prompt_for_stream_settings(PCONFIGURATION config) {
    std::vector<std::string> setting_names = {
        "wiiu_mode",
        "width",
        "height",
        "fps",
        "motion_controls",
        "microphone",
        "bitrate",
        "packetsize",
        "sops",
        "localaudio",
        "quitappafter",
        "viewonly",
        "video_decoder",
        "swapfacebuttons",
        "swaptriggersandshoulders",
        "usetriggersformouse",
    };
    int idx = 0;
    while (1) {
        std::string prompt =
            "Select a setting\n\n"
            "fps, bitrate and packetsize only count\nfor " +
            (relayed ? "playing through a phone" : stream_place) + "\n";
        if (config->stream.width % GSP_SCREEN_HEIGHT_TOP &&
            config->stream.width % GSP_SCREEN_HEIGHT_BOTTOM) {
            prompt += "\n\nWARNING: Using an unsupported width may "
                      "cause issues (3DS supports multiples of 400 or 320)\n";
        }
        if (config->stream.height % GSP_SCREEN_WIDTH) {
            prompt += "\n\nWARNING: Using an unsupported height may "
                      "cause issues (3DS supports multiples of 240)\n";
        }
        idx = console_selection_prompt(prompt, setting_names, idx);
        if (idx < 0) {
            break;
        }

        if ("wiiu_mode" == setting_names[idx]) {
            config->wiiu_mode = prompt_for_boolean(
                "Wii U mode: TV on top, GamePad on the touch screen\n"
                "(always streams at 400x480)",
                config->wiiu_mode);
        } else if ("width" == setting_names[idx]) {
            config->stream.width =
                prompt_for_int(std::to_string(config->stream.width));
        } else if ("height" == setting_names[idx]) {
            config->stream.height =
                prompt_for_int(std::to_string(config->stream.height));
        } else if ("motion_controls" == setting_names[idx]) {
            config->motion_controls = prompt_for_boolean(
                "Enable Motion Controls", config->motion_controls);
        } else if ("microphone" == setting_names[idx]) {
            config->microphone = prompt_for_boolean(
                "Microphone on over the direct link\n"
                "(on any other network, it is off until you\n"
                "turn it on in the touch menu)",
                config->microphone);
        } else if ("fps" == setting_names[idx]) {
            config->stream.fps =
                prompt_for_int(std::to_string(config->stream.fps));
        } else if ("bitrate" == setting_names[idx]) {
            config->stream.bitrate =
                prompt_for_int(std::to_string(config->stream.bitrate));
        } else if ("packetsize" == setting_names[idx]) {
            config->stream.packetSize =
                prompt_for_int(std::to_string(config->stream.packetSize));
        } else if ("sops" == setting_names[idx]) {
            config->sops = prompt_for_boolean(
                "Optimize Game settings for streaming", config->sops);
        } else if ("localaudio" == setting_names[idx]) {
            config->localaudio =
                prompt_for_boolean("Enable local audio", config->localaudio);
        } else if ("quitappafter" == setting_names[idx]) {
            config->quitappafter = prompt_for_boolean(
                "Quit app after streaming", config->quitappafter);
        } else if ("viewonly" == setting_names[idx]) {
            config->viewonly = prompt_for_boolean("Disable controller input",
                                                  config->viewonly);
        } else if ("video_decoder" == setting_names[idx]) {
            config->video_decoder =
                prompt_for_video_decoder(config->video_decoder);
        } else if ("swapfacebuttons" == setting_names[idx]) {
            config->swap_face_buttons = prompt_for_boolean(
                "Swaps A/B and X/Y to match Xbox controller layout",
                config->swap_face_buttons);
        } else if ("swaptriggersandshoulders" == setting_names[idx]) {
            config->swap_triggers_and_shoulders = prompt_for_boolean(
                "Swaps L/ZL and R/ZR for a more natural feel",
                config->swap_triggers_and_shoulders);
        } else if ("usetriggersformouse" == setting_names[idx]) {
            config->use_triggers_for_mouse =
                prompt_for_boolean("Use ZL/ZR as left/right mouse buttons",
                                   config->use_triggers_for_mouse);
        }
    }

    // Update the config file
    char *config_file_path = (char *)CONFIG_FILE_PATH;
    config_save(config_file_path, config);
    save_profile(config);
}

static void init_3ds() {
    Result status = 0;
    acInit();
    gfxInit(GSP_RGB565_OES, GSP_RGB565_OES, false);
    gfxSetDoubleBuffering(GFX_TOP, false);
    gfxSetDoubleBuffering(GFX_BOTTOM, false);

    consoleInit(GFX_TOP, &DebugTouchHandler::topScreen);
    consoleInit(GFX_BOTTOM, &DebugTouchHandler::bottomScreen);
    consoleSelect(&DebugTouchHandler::topScreen);
    atexit(n3ds_exit_handler);

    osSetSpeedupEnable(true);
    aptSetSleepAllowed(false);
    aptInit();
    lid::init();

    SOC_buffer = (u32 *)memalign(SOC_ALIGN, SOC_BUFFERSIZE);
    status = socInit(SOC_buffer, SOC_BUFFERSIZE);
    if (R_FAILED(status)) {
        printf("socInit: %08lX\n", status);
        exit(1);
    }

    status = ndmuInit();
    status |= NDMU_EnterExclusiveState(NDM_EXCLUSIVE_STATE_INFRASTRUCTURE);
    status |= NDMU_LockState();
    if (R_FAILED(status)) {
        printf("Warning: failed to enter exclusive NDM state: %08lX\n", status);
        wait_for_button();
    }
}

// Joins the PC's hotspot. Explains what to do if that is not possible.
// Whether the PC is there at all. A program that refuses is good enough.
static bool pc_answers(const char *address, int port, u64 limit_ms) {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        return false;
    }
    sockaddr_in pc = {};
    pc.sin_family = AF_INET;
    pc.sin_port = htons(port);
    pc.sin_addr.s_addr = inet_addr(address);
    fcntl(sock, F_SETFL, fcntl(sock, F_GETFL, 0) | O_NONBLOCK);

    bool there = connect(sock, reinterpret_cast<sockaddr *>(&pc),
                         sizeof(pc)) == 0;
    if (!there && errno == ECONNREFUSED) {
        there = true;
    } else if (!there && errno == EINPROGRESS) {
        u64 end = osGetTime() + limit_ms;
        pollfd look = {};
        look.fd = sock;
        look.events = POLLOUT;
        // With a timeout, poll() would not return early on the 3DS
        while (poll(&look, 1, 0) == 0 && osGetTime() < end) {
            svcSleepThread(20 * 1000 * 1000);
        }
        int error = 0;
        socklen_t size = sizeof(error);
        there = look.revents != 0 &&
                getsockopt(sock, SOL_SOCKET, SO_ERROR, &error, &size) == 0 &&
                (error == 0 || error == ECONNREFUSED);
    }
    close(sock);
    return there;
}

static bool open_direct_link() {
    // Sockets do not survive a change of network
    socExit();
    auto result = wifi_link::join();
    Result status = socInit(SOC_buffer, SOC_BUFFERSIZE);
    if (R_SUCCEEDED(status) && result == wifi_link::Result::CONNECTED &&
        !pc_answers(wifi_link::PC_ADDRESS, 47989, 5000)) {
        // The 3DS does not notice when the PC's hotspot was restarted
        printf("The PC does not answer. Joining again...\n");
        socExit();
        wifi_link::leave();
        result = wifi_link::join();
        status = socInit(SOC_buffer, SOC_BUFFERSIZE);
    }
    if (R_FAILED(status)) {
        printf("socInit: %08lX\n", status);
        return false;
    }

    switch (result) {
    case wifi_link::Result::CONNECTED:
        printf("Connected to %s\n", wifi_link::current().c_str());
        return true;
    case wifi_link::Result::NOT_SAVED:
        printf("\nThis 3DS does not know the PC's hotspot yet.\n"
               "You only need to do this once:\n\n"
               "1. On the PC, start Cemu 3DS Stream and\n"
               "   turn on direct link.\n"
               "2. On the 3DS, open System Settings,\n"
               "   Internet Settings, Connection Settings,\n"
               "   and add a new connection.\n"
               "3. Pick the %s name and enter the\n"
               "   password that the PC shows.\n",
               wifi_link::NETWORK);
        return false;
    case wifi_link::Result::NOT_FOUND:
        printf("\nCould not connect to the %s hotspot.\n"
               "Is direct link on in Cemu 3DS Stream on the PC?\n"
               "If it is, compare the password in this 3DS's\n"
               "Internet Settings with the one on the PC.\n",
               wifi_link::NETWORK);
        return false;
    case wifi_link::Result::CANCELLED:
        break;
    }
    printf("Cancelled\n");
    return false;
}

// Closes the open game on the PC, see host/games.py
static bool close_game(PCONFIGURATION config, PSERVER_DATA server, int id) {
    printf("Closing the game...\n");
    bool forgotten = server->currentGame == 0;
    if (forgotten) {
        // Sunshine had to restart, and only closes a game that it started. This
        // does not start a second one, as the PC continues the open game.
        auto stream = config->stream;
        if (gs_start_app(server, &stream, id, config->sops, config->localaudio,
                         1) < 0) {
            return false;
        }
    }
    if (gs_quit_app(server) != GS_OK) {
        return false;
    }
    // Then Sunshine restarts once more, to forget about the open game
    for (int i = 0; forgotten && i < 20; i++) {
        svcSleepThread(1000LL * 1000 * 1000);
        if (gs_refresh(server) == GS_OK && !server->gameOpen) {
            break;
        }
    }
    server->currentGame = 0;
    server->gameOpen = false;
    return true;
}

// Returns -1 to go back. Closes the running game if another one is picked.
static int prompt_for_game(PCONFIGURATION config, PSERVER_DATA server,
                           PAPP_LIST &games) {
    if (games == NULL && gs_applist(server, &games) != GS_OK) {
        printf("Can't get the list of games: %s\n", gs_error);
        wait_for_button();
        return -1;
    }

    std::vector<std::string> app_names;
    std::vector<int> app_ids;
    for (PAPP_LIST game = games; game != NULL; game = game->next) {
        app_names.push_back(std::string(game->name));
        app_ids.push_back(game->id);
    }

    // gs_applist returns them back to front
    std::reverse(app_names.begin(), app_names.end());
    std::reverse(app_ids.begin(), app_ids.end());

    int running = server->currentGame;
    int open = find_open_game(app_ids, app_names, running, server->gameOpen,
                              config->app);

    // Start at the open game, or else at the one we played last
    auto last = std::find(app_names.begin(), app_names.end(), config->app);
    int selected = open >= 0                 ? open
                   : last != app_names.end() ? last - app_names.begin()
                                             : 0;
    while (true) {
        auto entries = app_names;
        if (open >= 0) {
            entries.push_back("close " + app_names[open]);
        }
        selected =
            console_selection_prompt("Select a game", entries, selected);
        if (selected < 0) {
            return -1;
        }
        if (selected == (int)app_names.size()) {
            selected = open;
            if (console_selection_prompt("Anything you have not saved in\n" +
                                             app_names[open] + "\nis lost.\n",
                                         {"keep it open", "close it"}, 0) != 1) {
                continue;
            }
            if (!close_game(config, server, app_ids[open])) {
                printf("Can't close the game: %s\n", gs_error);
                wait_for_button();
                return -1;
            }
            running = 0;
            open = -1;
            continue;
        }
        if (open < 0 || selected == open ||
            console_selection_prompt("This closes " + app_names[open] +
                                         ".\nAnything you have not saved in "
                                         "it is lost.\n",
                                     {"keep playing " + app_names[open],
                                      "switch to " + app_names[selected]},
                                     0) == 1) {
            break;
        }
        selected = open;
    }

    if (running && app_ids[selected] != running) {
        // The PC would continue the running game, whatever we ask for
        if (gs_quit_app(server) != GS_OK) {
            printf("Can't close the running game: %s\n", gs_error);
            wait_for_button();
            return -1;
        }
        server->currentGame = 0;
    }
    if (app_names[selected] != config->app) {
        config->app = strdup(app_names[selected].c_str());
        config_save((char *)CONFIG_FILE_PATH, config);
    }
    return app_ids[selected];
}

static inline void dispatch_loop(void *_unused_) {
    auto pDispatcher = MessageDispatcher::get_instance();
    auto connection_listener = N3dsConnectionListener::get_instance();
    while (!connection_listener->is_connection_closed()) {
        gspWaitForAnyEvent();
        pDispatcher->dispatch_all();
    }
}

static inline void input_loop(void *input_handler_in) {
    N3dsInput *input_handler = static_cast<N3dsInput *>(input_handler_in);
    auto connection_listener = N3dsConnectionListener::get_instance();
    input_handler->start();
    while (!connection_listener->is_connection_closed()) {
        gspWaitForAnyEvent();
        input_handler->n3dsinput_handle_event();
    }
}

// The last stream ended because the lid was closed
static bool ended_by_lid = false;

static inline void stream_loop(PCONFIGURATION config,
                               N3dsConnectionListener *connection_listener,
                               std::shared_ptr<N3dsInput> input_handler) {
    // Spin off worker threads
    size_t stack_size = 0x20000;
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    Thread workers[2] = {};
    if (!config->viewonly) {
        workers[0] = threadCreate(input_loop, input_handler.get(), stack_size,
                                  priority, -1, false);
    }
    workers[1] = threadCreate(dispatch_loop, nullptr, stack_size, priority, -1,
                              false);

    // Run the main connection loop
    lid::Watch watch;
    u64 next_look = 0;
    while (!connection_listener->is_connection_closed() && aptMainLoop()) {
        gspWaitForAnyEvent();
        if (aptShouldClose()) {
            connection_listener->connection_terminated(0);
        }
        u64 now = osGetTime();
        if (now >= next_look) {
            next_look = now + 100;
            if (watch.update(lid::is_closed(), now)) {
                ended_by_lid = true;
                connection_listener->connection_terminated(0);
            }
        }
    }

    // They use things that go away after this. aptMainLoop can end the loop
    // above as well, so tell them.
    if (!connection_listener->is_connection_closed()) {
        connection_listener->connection_terminated(0);
    }
    constexpr u64 WAIT_NS = 3ULL * 1000 * 1000 * 1000;
    for (Thread worker : workers) {
        if (worker == nullptr) {
            continue;
        }
        // A timeout is a positive code, so compare with 0 exactly
        if (threadJoin(worker, WAIT_NS) == 0) {
            threadFree(worker);
        } else {
            threadDetach(worker);
        }
    }
}

static int init_server(CONFIGURATION *config, SERVER_DATA *server);

// Asks the PC again after a failure, in case it was restarted or the Wi-Fi was
// gone while the list of games was open
static bool find_server_again(PSERVER_DATA server, PCONFIGURATION config,
                              int appId) {
    printf("No answer (%s)\nTrying once more...\n", gs_error ? gs_error : "");
    if (gs_refresh(server) != GS_OK &&
        (init_server(config, server) != 0 || !server->paired)) {
        return false;
    }
    // The PC would continue another game, whatever we ask for
    return server->currentGame == 0 || server->currentGame == appId;
}

static void stream(PSERVER_DATA server, PCONFIGURATION config, int appId,
                   std::shared_ptr<N3dsInput> input_handler) {
    int gamepad_mask = 1;
    int ret = gs_start_app(server, &config->stream, appId, config->sops,
                           config->localaudio, gamepad_mask);
    if (ret == GS_FAILED && find_server_again(server, config, appId)) {
        ret = gs_start_app(server, &config->stream, appId, config->sops,
                           config->localaudio, gamepad_mask);
    }
    if (ret < 0) {
        if (ret == GS_NOT_SUPPORTED_4K)
            printf("Server doesn't support 4K\n");
        else if (ret == GS_NOT_SUPPORTED_MODE)
            printf("Server doesn't support %dx%d (%d fps) or remove "
                   "--nounsupported option\n",
                   config->stream.width, config->stream.height,
                   config->stream.fps);
        else if (ret == GS_NOT_SUPPORTED_SOPS_RESOLUTION)
            printf(
                "Optimal Playable Settings isn't supported for the resolution "
                "%dx%d, use supported resolution or disable 'sops' option\n",
                config->stream.width, config->stream.height);
        else if (ret == GS_ERROR)
            printf("Gamestream error: %s\n", gs_error);
        else if (ret == GS_FAILED)
            printf("The PC did not start the game: %s\n",
                   gs_error ? gs_error : "no reason given");
        else
            printf("Errorcode starting app: %d\n", ret);
        wait_for_button();
        return;
    }

    AUDIO_RENDERER_CALLBACKS *audio_callbacks =
        config->localaudio ? &audio_callbacks_mock : &audio_callbacks_n3ds;

    PDECODER_RENDERER_CALLBACKS video_callbacks = &decoder_callbacks_mock;
    switch (config->video_decoder) {
    case (VIDEO_DECODER_TYPE::HARDWARE_VIDEO_DECODER):
        video_callbacks = &decoder_callbacks_n3ds_mvd;
        break;
    case (VIDEO_DECODER_TYPE::SOFTWARE_VIDEO_DECODER):
        video_callbacks = &decoder_callbacks_n3ds;
        break;
    default:
        break;
    }

    printf(
        "Loading...\nStream %dx%d, %dfps, %dkbps, sops=%d, localaudio=%d, quitappafter=%d,\
 viewonly=%d, encryption=%x, video_decoder=%d, swapfacebuttons=%d, swaptriggersandshoulders=%d,\
 usetriggersformouse=%d, motion_controls=%d, wiiu_mode=%d\n",
        config->stream.width, config->stream.height, config->stream.fps,
        config->stream.bitrate, config->sops, config->localaudio,
        config->quitappafter, config->viewonly, config->stream.encryptionFlags,
        config->video_decoder, config->swap_face_buttons,
        config->swap_triggers_and_shoulders, config->use_triggers_for_mouse,
        config->motion_controls, config->wiiu_mode);

    auto connection_listener =
        N3dsConnectionListener::create_instance();
    int status = LiStartConnection(&server->serverInfo, &config->stream,
                                   &n3ds_connection_callbacks, video_callbacks,
                                   audio_callbacks, NULL, DISPLAY_FULLSCREEN,
                                   config->audio_device, 0);

    if (status != 0) {
        n3ds_connection_callbacks.connectionTerminated(status);
        // Or the next stream would find it closed, and end at once
        N3dsConnectionListener::destroy_instance();
        printf("Connection failed with error: %d\n", status);
        wait_for_button();
        return;
    }

    printf("Connected!\n");
    bool direct = wifi_link::in_use(config->address);
    microphone::start(config->address, config->port,
                      microphone::starts_on(config->microphone, direct),
                      direct);
    pc_status::start(config->address, config->port);
    stream_loop(config, connection_listener, input_handler);
    pc_status::stop();
    microphone::stop();
    if (direct) {
        config->microphone = microphone::is_on();
    }

    LiStopConnection();
    N3dsConnectionListener::destroy_instance();

    if (config->quitappafter) {
        printf("Sending app quit request ...\n");
        gs_quit_app(server);
    }
}

static void remember_address(CONFIGURATION *config) {
    // The direct link has its own menu entry
    if (strcmp(config->address, wifi_link::PC_ADDRESS) != 0) {
        add_pair_address(config->address, config->port);
    }
}

static int init_server(CONFIGURATION *config, SERVER_DATA *server) {
    printf("Connecting to %s:%d...\n", config->address, config->port);
    gs_cleanup();
    int status = gs_init(server, config->address, config->port, config->key_dir,
                         0, config->unsupported);
    if (status == GS_OUT_OF_MEMORY) {
        printf("Not enough memory\n");
        return 1;
    } else if (status == GS_ERROR) {
        printf("Gamestream error: %s\n", gs_error);
        return 1;
    } else if (status == GS_INVALID) {
        printf("Invalid data received from server: %s\n", gs_error);
        return 1;
    } else if (status == GS_UNSUPPORTED_VERSION) {
        printf("Unsupported version: %s\n", gs_error);
        return 1;
    } else if (status != GS_OK) {
        printf("Can't connect to server %s:%d\n", config->address,
               config->port);
        return 1;
    }

    printf("GPU: %s, GFE: %s (%s, %s)\n", server->gpuType,
           server->serverInfo.serverInfoGfeVersion, server->gsVersion,
           server->serverInfo.serverInfoAppVersion);
    printf("Server codec flags: 0x%x\n",
           server->serverInfo.serverCodecModeSupport);

    use_profile(config, server);
    if (server->paired) {
        remember_address(config);
    } else {
        remove_pair_address(config->address, config->port);
    }
    return 0;
}

static void start_stream(CONFIGURATION *config, SERVER_DATA *server,
                         int appId) {
    // Do not let Wii U mode overwrite the size in the settings
    auto settings = config->stream;
    bool microphone = config->microphone;
    config->stream.supportedVideoFormats = VIDEO_FORMAT_H264;

    if (config->wiiu_mode) {
        config->stream.width = wiiu::STREAM_W;
        config->stream.height = wiiu::STREAM_H;
    }

    consoleClear();

    std::shared_ptr<N3dsInput> input_handler = nullptr;
    if (config->viewonly) {
        printf("View-only mode enabled, no input will be sent "
               "to the host computer\n");
    } else {
        input_handler = std::make_shared<N3dsInput>(
            config->stream.width, config->stream.height,
            config->swap_face_buttons, config->swap_triggers_and_shoulders,
            config->use_triggers_for_mouse, config->motion_controls);
    }
    stream(server, config, appId, input_handler);
    config->stream = settings;
    if (config->microphone != microphone) {
        config_save((char *)CONFIG_FILE_PATH, config);
    }
}

// Sleeps while the lid is closed, and connects to the PC again afterwards
static bool sleep_and_reconnect(CONFIGURATION *config, SERVER_DATA *server) {
    std::string network = wifi_link::current();
    // Falling asleep while the chip shuts down might be what once left it stuck,
    // so be patient. The lid is closed anyway.
    finish_video_chip_shutdown(60);
    lid::sleep_until_open();
    consoleClear();
    printf("Welcome back!\n");
    if (!finish_video_chip_shutdown(15)) {
        print_video_chip_error();
        return false;
    }

    // The Wi-Fi was off, and needs a moment. Sockets do not survive that.
    bool ready = false;
    http_set_timeout_s(8);
    u64 give_up = osGetTime() + wifi_link::PATIENT_SECONDS * 1000;
    for (int i = 0; osGetTime() < give_up && !aptShouldClose(); i++) {
        hidScanInput();
        if (i > 1 && (hidKeysHeld() & KEY_B)) {
            break;
        }
        if (i > 2) {
            consoleClear();
            printf("The PC does not answer yet.\n"
                   "After a long break it sleeps, and wakes up\n"
                   "every five minutes to look for this 3DS.\n"
                   "So wait a moment, or wake it up.\n"
                   "(Hold B to cancel)\n\n");
            svcSleepThread(1000LL * 1000 * 1000);
        }
        socExit();
        if (i > 0 && i < 4) {
            wifi_link::leave();
        }
        auto result = network.empty() ? wifi_link::Result::CONNECTED
                                      : wifi_link::rejoin(network);
        if (R_FAILED(socInit(SOC_buffer, SOC_BUFFERSIZE)) ||
            result != wifi_link::Result::CONNECTED) {
            break;
        }
        if (init_server(config, server) == 0) {
            ready = server->paired;
            break;
        }
    }
    http_set_timeout_s(60);
    return ready;
}

// Shows the PC's games, and comes back here after each stream to switch games
static void action_stream(CONFIGURATION *config, SERVER_DATA *server) {
    PAPP_LIST games = NULL; // Loaded once, as that takes more than a second
    int same_game = -1; // Goes on without asking, after the lid was closed
    while (menu_main_loop()) {
        int appId = same_game != -1 ? same_game
                                    : prompt_for_game(config, server, games);
        same_game = -1;
        if (appId == -1) {
            return;
        }
        ended_by_lid = false;
        start_stream(config, server, appId);

        consoleClear();
        if (ended_by_lid) {
            start_video_chip_shutdown();
            if (!sleep_and_reconnect(config, server)) {
                wait_for_button();
                return;
            }
            if (server->currentGame == appId || server->gameOpen) {
                same_game = appId;
            }
            continue;
        }
        if (pc_status::pc_falls_asleep()) {
            start_video_chip_shutdown();
            printf("The PC goes to sleep.\n"
                   "The game stays open there. Wake the PC up,\n"
                   "and choose the game again to go on.\n");
            wait_for_button();
            return;
        }
        bool ready = gs_refresh(server) == GS_OK ||
                     (init_server(config, server) == 0 && server->paired);
        start_video_chip_shutdown();
        if (!ready) {
            wait_for_button();
            return;
        }
    }
}

static void action_pair(CONFIGURATION *config, SERVER_DATA *server) {
    // Extend the timeout to 5 minutes for pairing
    http_set_timeout_s(5 * 60);

    char pin[5];
    sprintf(pin, "%d%d%d%d", (unsigned)random() % 10, (unsigned)random() % 10,
            (unsigned)random() % 10, (unsigned)random() % 10);
    printf("Please enter the following PIN on the target PC:\n%s\n", pin);

    // Actually display the PIN on screen by swapping buffers
    gfxSwapBuffers();
    gfxFlushBuffers();
    gspWaitForVBlank();

    if (gs_pair(server, &pin[0]) != GS_OK) {
        printf("Failed to pair to server: %s\n", gs_error);
    } else {
        printf("Succesfully paired\n");
        // Display success message before breaking
        gfxSwapBuffers();
        gfxFlushBuffers();
        gspWaitForVBlank();
        remember_address(config);
    }

    // Revert to default HTTP timeout
    http_set_timeout_s(60);
}

static void action_unpair(CONFIGURATION *config, SERVER_DATA *server) {
    if (gs_unpair(server) != GS_OK) {
        printf("Failed to unpair from server: %s\n", gs_error);
    } else {
        printf("Succesfully unpaired\n");
        remove_pair_address(config->address, config->port);
    }
}

static void action_quit_stream(SERVER_DATA *server) {
    printf("Sending app quit request ...\n");
    gs_quit_app(server);
    printf("Request completed\n");
}

int main_loop(int argc, char *argv[]) {
    init_3ds();

    CONFIGURATION config;
    config_parse(argc, argv, &config);

    while (menu_main_loop()) {
        auto address_string = prompt_for_address();
        if (address_string.empty()) {
            continue;
        }
        bool direct_link = address_string == DIRECT_LINK;
        if (direct_link) {
            if (!open_direct_link()) {
                wait_for_button();
                continue;
            }
            address_string = std::string(wifi_link::PC_ADDRESS) + ":47989";
        }
        // Split address and port (if specified)
        uint32_t port_delim_pos = address_string.find(':');
        if (port_delim_pos != std::string::npos) {
            std::string port_string = address_string.substr(port_delim_pos + 1);
            address_string = address_string.substr(0, port_delim_pos);
            config.port = std::stoi(port_string);
        }
        config.address = (char *)address_string.c_str();

        SERVER_DATA server;
        if (init_server(&config, &server)) {
            wait_for_button();
            continue;
        }
        if (direct_link && server.paired) {
            // Like a GamePad: straight to the games
            action_stream(&config, &server);
            continue;
        }

        while (menu_main_loop()) {
            std::string action = prompt_for_action(&server);
            if (action.empty()) {
                break;
            }
            config.action = (char *)action.c_str();

            if (strcmp("stream", config.action) == 0) {
                action_stream(&config, &server);
                break;
            } else if (strcmp("pair", config.action) == 0) {
                action_pair(&config, &server);
                wait_for_button();
                break;
            } else if (strcmp("stream settings", config.action) == 0) {
                prompt_for_stream_settings(&config);
            } else if (strcmp("unpair", config.action) == 0) {
                action_unpair(&config, &server);
                wait_for_button();
                break;
            } else if (strcmp("quit stream", config.action) == 0) {
                if (console_selection_prompt(
                        "This closes the open game on the PC.\n"
                        "Anything you have not saved in it is lost.\n",
                        {"keep it open", "close it"}, 0) != 1) {
                    continue;
                }
                action_quit_stream(&server);
                wait_for_button();
                break;
            } else {
                printf("%s is not a valid action\n", config.action);
                wait_for_button();
            }
        }
    }
    return 0;
}

int main(int argc, char *argv[]) {
    try {
        main_loop(argc, argv);
    } catch (const std::exception &ex) {
        printf("Moonlight crashed with the following error: %s\n", ex.what());
        return 1;
    } catch (const std::string &ex) {
        printf("Moonlight crashed with the following error message: %s\n",
               ex.c_str());
        return 1;
    } catch (...) {
        printf("Moonlight crashed with an unknown error\n");
        return 1;
    }
    return 0;
}
