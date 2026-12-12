// Harissa64 - Nintendo 64 emulator for the PlayStation 4
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
// Harissa64 V2 - RSP recompiler (scalar unit to PowerPC).
//
// Blocks of RSP code become PowerPC code; the vector unit, COP0 reads and
// unaligned DMEM accesses call the interpreter for one instruction, and
// MTC0, BREAK and anything else that may halt or single-step the RSP is left
// to the interpreter (h64_rsp_interp_group). The results are the
// interpreter's: the timing model's cost of every issue group (stalls, dual
// issue, delay slots) is worked out when compiling, from the pipeline state
// the block starts with, which is part of the block's key. A block runs only
// when the cycles left in the current catch-up cover all of it.
#ifndef H64_RSP_JIT_H
#define H64_RSP_JIT_H

#include "../common/h64_types.h"

struct H64System;

struct H64RspJitStats
{
    u64 entries;
    u64 compiles;
    u64 interpGroups;
    u64 flushes;
    u64 pools;
    u64 links;
    u64 loopSkipped;
    u64 helpers[4];
    u64 interpWhy[4];
    u64 exitsJr, exitsStatic, exitsBudget;
    u64 cop0Ops[2][32];
    u64 codeTicks;
    u64 vecOps[3][32 * 2];
};

int h64_rsp_jit_init(H64System *sys, void *execMem, u32 size, void (*flushIcache)(void *addr, u32 len));
void h64_rsp_jit_free(H64System *sys);
const H64RspJitStats *h64_rsp_jit_stats(const H64System *sys);
void h64_rsp_jit_set_check(H64System *sys, int on);

#endif
