// Harissa64 - Nintendo 64 emulator for the PlayStation 4
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
// Harissa64 - is a newer release on GitHub? (checked once, in the background)
#ifndef XB_UPDATE_H
#define XB_UPDATE_H

#include <stddef.h>

void UpdateCheckStart(const char *current);

int UpdateCheckTake(char *version, size_t size);

#endif
