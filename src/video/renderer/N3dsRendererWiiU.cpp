/*
 * This file is part of Moonlight Embedded.
 *
 * Copyright (C) 2015-2017 Iwan Timmer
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
#include "../../wiiu_layout.hpp"
#include "N3dsRenderer.hpp"

// The TV fills the top screen. The bottom screen shows the matching part of
// the lower half without scaling it, which keeps small GamePad text sharp.
N3dsRendererWiiU::N3dsRendererWiiU(int dest_width, int dest_height,
                                   int src_width, int src_height, int px_size)
    : top_renderer(dest_width, dest_height, src_width, src_height / 2, px_size),
      bottom_renderer(wiiu::BOTTOM_W, wiiu::BOTTOM_H, px_size) {
    source_offset =
        (wiiu::BOTTOM_Y * MOON_CTR_VIDEO_TEX_W + wiiu::BOTTOM_X) * px_size;
}

void N3dsRendererWiiU::write_px_to_framebuffer(uint8_t *source) {
    top_renderer.write_px_to_framebuffer(source);
    bottom_renderer.write_px_to_framebuffer(source + source_offset);
}

void N3dsRendererWiiU::set_perf_decode_ticks(u64 ticks) {
    top_renderer.set_perf_decode_ticks(ticks);
}
