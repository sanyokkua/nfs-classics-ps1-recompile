// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
#pragma once
#include <cstdio>
inline int checks = 0, faults = 0;
#define CHECK(what) (checks++, (what) ? (void)0 : (void)(faults++, printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #what)))
inline int done(const char *name)
{
    printf("%s: %d checks, %d failed\n", name, checks, faults);
    return faults ? 1 : 0;
}
