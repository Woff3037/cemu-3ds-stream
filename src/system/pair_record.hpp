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

#pragma once

// Shared with the regular Moonlight app, so that PCs stay paired in both
#define MOONLIGHT_3DS_PATH "/3ds/moonlight"
// Our own settings, so that neither app changes the other's
#define CONFIG_FILE_PATH MOONLIGHT_3DS_PATH "/cemu-3ds-stream.conf"
// See stream_profile.hpp
#define PROFILES_FILE_PATH MOONLIGHT_3DS_PATH "/cemu-3ds-stream-sizes.conf"

#ifdef __cplusplus
#include <string>
#include <vector>

void trim(std::string &s);
void add_pair_address(std::string address, uint16_t port);
void remove_pair_address(std::string address, uint16_t port);
std::vector<std::string> list_paired_addresses();
#endif
