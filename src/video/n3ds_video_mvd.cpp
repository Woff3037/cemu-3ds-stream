/*
 * This file is part of Moonlight Embedded.
 *
 * Based on Moonlight Pc implementation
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

#include "video.hpp"

#include <3ds.h>

#include <Limelight.h>
#include <libavcodec/avcodec.h>

#include <memory>
#include <pthread.h>
#include <atomic>
#include <stdbool.h>
#include <stdexcept>
#include <stdio.h>
#include <stdlib.h>

static std::unique_ptr<MvdDecoder> instance = nullptr;

// The video chip takes about seven seconds to shut down. The list of games does
// not have to wait for that, only the next stream and the end of the app.
struct UnusedBuffers {
    void *nal_units;
    void *picture;
};
static UnusedBuffers *unused_buffers = nullptr; // Set while a shutdown is due
static Thread shutdown_thread = nullptr;

// What the shutdown is doing, for the error message. 0 means nothing.
static std::atomic<int> shutdown_step{0};

extern "C" Handle mvdstdHandle; // libctru's connection to the chip

static Result chip_command(u32 header, bool with_type = false) {
    u32 *command = getThreadCommandBuffer();
    command[0] = header;
    if (with_type) {
        command[1] = 1; // Finish what is left
        command[2] = IPC_Desc_SharedHandles(1);
        command[3] = CUR_PROCESS_HANDLE;
    }
    Result ret = svcSendSyncRequest(mvdstdHandle);
    return R_FAILED(ret) ? ret : static_cast<Result>(command[1]);
}

// The same steps as in libctru's mvdstdExit. That one asks a busy chip again
// and again without a pause, and forever if it never gets ready.
constexpr u64 BUSY_LIMIT_MS = 30 * 1000;
static void shut_down_chip() {
    shutdown_step = 1;
    u64 start = osGetTime();
    while (chip_command(IPC_MakeHeader(0x9, 1, 2), true) == MVD_STATUS_BUSY &&
           osGetTime() - start < BUSY_LIMIT_MS) {
        svcSleepThread(1000 * 1000);
    }
    shutdown_step = 2;
    chip_command(IPC_MakeHeader(0x1C, 0, 0));
    shutdown_step = 3;
    chip_command(IPC_MakeHeader(0x19, 0, 0));
    shutdown_step = 4;
    chip_command(IPC_MakeHeader(0x7, 0, 0));
    shutdown_step = 5;
    chip_command(IPC_MakeHeader(0x2, 0, 0));
    // Without a connection, this only frees libctru's memory
    svcCloseHandle(mvdstdHandle);
    mvdstdHandle = 0;
    mvdstdExit();
    shutdown_step = 0;
}

static void shut_down(void *buffers_in) {
    auto buffers = static_cast<UnusedBuffers *>(buffers_in);
    shut_down_chip();
    // Not earlier, as the chip may still use them
    linearFree(buffers->nal_units);
    linearFree(buffers->picture);
    delete buffers;
}

void start_video_chip_shutdown() {
    if (unused_buffers == nullptr) {
        return;
    }
    // With the same priority, it never interrupts us while we use linear memory
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    shutdown_thread =
        threadCreate(shut_down, unused_buffers, 0x4000, priority, -1, false);
    if (shutdown_thread == nullptr) {
        shut_down(unused_buffers);
    }
    unused_buffers = nullptr;
}

// Closing the app from the HOME Menu while the chip was shutting down once hung
// forever, so do not wait longer than it can reasonably take.
constexpr u64 SHUTDOWN_LIMIT_NS = 15ULL * 1000 * 1000 * 1000;

// Returns false if the chip does not come to an end. After that, only somebody
// who says how long to wait has to wait again.
static bool wait_for_shutdown(int seconds = 0) {
    static bool gave_up = false;
    start_video_chip_shutdown();
    if (shutdown_thread == nullptr) {
        return true;
    }
    u64 limit = seconds > 0 ? seconds * 1000ULL * 1000 * 1000
                : gave_up   ? 0
                            : SHUTDOWN_LIMIT_NS;
    // A timeout is a positive code, so compare with 0 exactly
    if (threadJoin(shutdown_thread, limit) != 0) {
        gave_up = true;
        return false;
    }
    threadFree(shutdown_thread);
    shutdown_thread = nullptr;
    gave_up = false;
    return true;
}

static void shut_down_at_exit() { wait_for_shutdown(); }

bool finish_video_chip_shutdown(int seconds) {
    start_video_chip_shutdown();
    if (shutdown_thread != nullptr && threadJoin(shutdown_thread, 0) != 0) {
        printf("\nOne moment, the video chip is shutting down...\n");
    }
    return wait_for_shutdown(seconds);
}

void print_video_chip_error() {
    printf("The video chip does not answer (step %d).\n"
           "Restart the 3DS. The game stays open on the PC.\n",
           shutdown_step.load());
}

MvdDecoder::MvdDecoder(int videoFormat, int width, int height, int redrawRate,
                       void *context, int drFlags)
    : VideoDecoderBase(width, height) {
    bool is_new_3ds;
    APT_CheckNew3DS(&is_new_3ds);
    if (!is_new_3ds) {
        fprintf(stderr, "Hardware decoding is only available on the New 3DS\n");
        throw std::runtime_error("Unsupported hardware");
    }

    if (!wait_for_shutdown()) {
        print_video_chip_error();
        throw std::runtime_error("The video chip does not answer");
    }

    // Calculate required buffer size
    MVDSTD_CalculateWorkBufSizeConfig config = {
        0,
    };
    config.level.enable = true;
    config.level.flag = (MVD_CALC_WITH_LEVEL_FLAG_ENABLE_CALC |
                         MVD_CALC_WITH_LEVEL_FLAG_ENABLE_EXTRA_OP |
                         MVD_CALC_WITH_LEVEL_FLAG_UNK);
    config.level.level = MVD_H264_LEVEL_4_2;
    config.width = width;
    config.height = height;
    uint32_t size = 0;
    int status = mvdstdCalculateBufferSize(&config, &size);
    if (status) {
        fprintf(stderr, "mvdstdCalculateBufferSize failed: %d\n", status);
        throw std::runtime_error("mvdstdCalculateBufferSize failed");
    }

    first_frame = true;
    status = mvdstdInit(MVDMODE_VIDEOPROCESSING, MVD_INPUT_H264,
                        MVD_OUTPUT_BGR565, size, NULL);
    if (status) {
        // It cleaned up itself. mvdstdExit would make libctru count wrongly, so
        // that the next mvdstdInit does nothing.
        fprintf(stderr, "mvdstdInit failed: %d\n", status);
        throw std::runtime_error("mvdstdInit failed");
    }

    rgb_img_buffer = (u8 *)linearAlloc(MOON_CTR_VIDEO_TEX_W *
                                       MOON_CTR_VIDEO_TEX_H * pixel_size);
    if (!rgb_img_buffer) {
        fprintf(stderr, "Out of memory!\n");
        throw std::runtime_error("Out of memory");
    }

    status = ensure_linear_buf_size(&nal_unit_buffer, &nal_unit_buffer_size,
                                    INITIAL_DECODER_BUFFER_SIZE +
                                        AV_INPUT_BUFFER_PADDING_SIZE);
    if (status) {
        fprintf(stderr, "Out of linear memory!\n");
        throw std::runtime_error("Out of linear memory");
    }
    mvdstdGenerateDefaultConfig(&mvdstd_config, width, height, image_width,
                                image_height, NULL, (u32 *)rgb_img_buffer,
                                NULL);

    // Place within the 1024x512 buffer
    mvdstd_config.flag_x104 = 1;
    mvdstd_config.output_width_override = MOON_CTR_VIDEO_TEX_W;
    mvdstd_config.output_height_override = MOON_CTR_VIDEO_TEX_H;
    MVDSTD_SetConfig(&mvdstd_config);
}

// This function must be called after
// decoding is finished
MvdDecoder::~MvdDecoder() {
    y2rExit();

    static bool waits_at_exit = atexit(shut_down_at_exit) == 0;
    unused_buffers = new UnusedBuffers{nal_unit_buffer, rgb_img_buffer};
    if (!waits_at_exit) {
        wait_for_shutdown();
    }
}

// packets must be decoded in order
// indata must be inlen + AV_INPUT_BUFFER_PADDING_SIZE in length
DecodeReturnStatus MvdDecoder::_decode(unsigned char *indata, int inlen) {
    int ret = mvdstdProcessVideoFrame(indata, inlen, 1, NULL);
    if (!MVD_CHECKNALUPROC_SUCCESS(ret)) {
        return DecodeReturnStatus::ERROR;
    }

    if (ret != MVD_STATUS_PARAMSET && ret != MVD_STATUS_INCOMPLETEPROCESSING) {
        return DecodeReturnStatus::NO_FRAME_PRODUCED;
    }
    ret = mvdstdRenderVideoFrame(&mvdstd_config, true);
    if (ret != MVD_STATUS_OK) {
        return DecodeReturnStatus::ERROR;
    }
    return DecodeReturnStatus::SUCCESS;
}

int MvdDecoder::submit_decode_unit(PDECODE_UNIT decodeUnit) {
    u64 start_ticks = svcGetSystemTick();
    PLENTRY entry = decodeUnit->bufferList;
    int length = 0;

    if (ensure_linear_buf_size(&nal_unit_buffer, &nal_unit_buffer_size,
                               decodeUnit->fullLength +
                                   AV_INPUT_BUFFER_PADDING_SIZE)) {
        printf("Out of linear memory!\n");
        return DR_OK;
    }

    while (entry != NULL) {
        memcpy(nal_unit_buffer + length, entry->data, entry->length);
        length += entry->length;
        entry = entry->next;
    }
    GSPGPU_FlushDataCache(nal_unit_buffer, length);

    _decode((unsigned char *)nal_unit_buffer, length);

    renderer_lock.lock();
    renderer->set_perf_decode_ticks(svcGetSystemTick() - start_ticks);
    renderer->write_px_to_framebuffer(rgb_img_buffer);
    renderer_lock.unlock();

    // If MVD never gets an IDR frame, everything shows up gray
    if (first_frame) {
        first_frame = false;
        return DR_NEED_IDR;
    }
    return DR_OK;
}

static int n3ds_init(int videoFormat, int width, int height, int redrawRate,
                     void *context, int drFlags) {
    try {
        instance = std::make_unique<MvdDecoder>(videoFormat, width, height,
                                                redrawRate, context, drFlags);
        return 0;
    } catch (const std::exception &e) {
        fprintf(stderr, "Failed to initialize N3DS MVD decoder: %s\n",
                e.what());
        return -1;
    }
}

static void n3ds_destroy() { instance = nullptr; }

static int n3ds_submit_decode_unit(PDECODE_UNIT decodeUnit) {
    if (instance == nullptr) {
        return DR_OK;
    }
    return instance->submit_decode_unit(decodeUnit);
}

DECODER_RENDERER_CALLBACKS decoder_callbacks_n3ds_mvd = {
    .setup = n3ds_init,
    .cleanup = n3ds_destroy,
    .submitDecodeUnit = n3ds_submit_decode_unit,
    .capabilities = CAPABILITY_DIRECT_SUBMIT,
};
