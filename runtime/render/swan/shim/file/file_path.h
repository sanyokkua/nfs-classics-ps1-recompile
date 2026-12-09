/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Stand-in for libretro-common's file/file_path.h: the port gives SwanStation no files (no shader cache on disk). */
#pragma once
static inline bool path_is_valid(const char *) { return false; }
