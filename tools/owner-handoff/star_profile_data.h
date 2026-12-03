/* SPDX-License-Identifier: MIT */
#ifndef OWNER_STAR_PROFILE_DATA_H
#define OWNER_STAR_PROFILE_DATA_H
#include <linux/types.h>
struct owner_star_profile_symbol { const char *name; uint32_t address; };
struct owner_star_profile_row { uint32_t address, size; const uint8_t *bytes; };
struct owner_star_profile_field { uint32_t address, value; };
#endif
