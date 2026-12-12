// Harissa64 - Nintendo 64 emulator for the PlayStation 4
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
// Harissa64 V2 - RDP command interface (DPC registers and command fetch).
// Register behaviour from n64brew ("Reality Display Processor/Interface").
#include "h64_rdp.h"
#include "h64_rdp_state.h"

#include <stdlib.h>
#include <string.h>

#include <vector>

#include "../common/h64_endian.h"
#include "../common/h64_log.h"
#include "../common/h64_mem.h"
#include "../system/h64_system.h"
#include "../../render/api.h"
#include "../hle/h64_hle.h"
#include "../memory/h64_rdram.h"

static u32 command_words(u32 opcode)
{
    if (opcode >= 0x08 && opcode <= 0x0F)
        return 4 + ((opcode & 4) ? 8 : 0) + ((opcode & 2) ? 8 : 0) + ((opcode & 1) ? 2 : 0);
    if (opcode == 0x24 || opcode == 0x25) return 2;
    return 1;
}

void h64_rdp_reset(H64System *sys)
{
    memset(&sys->dp, 0, sizeof(sys->dp));
    sys->dp.status = DPC_CBUF_READY;
    sys->dpPendingWords = 0;
    if (sys->rdpState)
    {
        memset(sys->rdpState, 0, sizeof(*sys->rdpState));
        sys->rdpState->colorFmt = FB_RGBA5551;
        sys->rdpState->colorWidth = 320;
    }
    if (sys->rdramHidden) memset(sys->rdramHidden, 3, H64_RDRAM_SIZE / 2);
}

static u64 fetch_word(H64System *sys, u32 addr)
{
    if (sys->dp.status & DPC_XBUS)
        return h64_load_be64(sys->spMem + (addr & 0xFF8));
    addr &= 0xFFFFF8;
    return addr + 8 <= H64_RDRAM_SIZE ? h64_rdram_load64(sys->rdram, addr) : 0;
}

struct H64DpcBatch
{
    H64System *sys;
    std::vector<u64> words;
    u8 *snap;
    u32 ticket;
    int queued;
    std::vector<u8> data;
    std::vector<u32> rl;
};

struct H64DpcAsync
{
    H64DpcBatch batch[2];
    u32 next;
    std::vector<u32> ranges;
    H64DpcBatch mb[8];
    u32 mnext;
    int pending;
    std::vector<u64> words;
    u8 *workSnap;
    u32 timgAddr, timgWidth, timgSize;
    int timgKnown;
};

enum { DPC_MERGE_MAX_WORDS = 1 << 17, DPC_MERGE_MAX_DATA = 4 << 20 };

void h64_rdp_async_free(H64System *sys)
{
    if (!sys->dpcAsync) return;
    h64_big_free(sys->dpcAsync->batch[0].snap);
    h64_big_free(sys->dpcAsync->batch[1].snap);
    h64_big_free(sys->dpcAsync->workSnap);
    delete sys->dpcAsync;
    sys->dpcAsync = 0;
}

static void run_batch(H64System *sys, const std::vector<u64> &words)
{
    size_t i = 0;
    while (i < words.size())
    {
        u32 n = (u32)words[i];
        u64 t0 = h64_prof_now(sys);
        if (sys->renderer) sys->renderer->rdp(sys->renderer->user, &words[i + 1], n);
        else h64_rdp_command(sys, &words[i + 1], n);
        sys->prof[H64_PROF_RENDER] += h64_prof_now(sys) - t0;
        i += 1 + n;
    }
}

static void dpc_job(void *arg)
{
    H64DpcBatch *b = (H64DpcBatch *)arg;
    H64RdpState *st = h64_rdp_state(b->sys);
    st->loadRam = b->snap;
    st->loadRamGen++;
    run_batch(b->sys, b->words);
    st->loadRam = 0;
}

static void dpc_merged_job(void *arg)
{
    H64DpcBatch *b = (H64DpcBatch *)arg;
    H64System *sys = b->sys;
    H64RdpState *st = h64_rdp_state(sys);
    const std::vector<u64> &words = b->words;
    size_t i = 0, r = 0, d = 0;
    st->loadRam = sys->dpcAsync->workSnap;
    while (i < words.size())
    {
        u32 n = (u32)words[i];
        u64 t0;
        if (!n)
        {
            u32 k, count = (u32)words[i + 1];
            for (k = 0; k < count; k++, r += 2)
            {
                u32 len = b->rl[r + 1] - b->rl[r];
                memcpy(sys->dpcAsync->workSnap + b->rl[r], &b->data[d], len);
                d += len;
            }
            st->loadRamGen++;
            i += 2;
            continue;
        }
        t0 = h64_prof_now(sys);
        if (sys->renderer) sys->renderer->rdp(sys->renderer->user, &words[i + 1], n);
        else h64_rdp_command(sys, &words[i + 1], n);
        sys->prof[H64_PROF_RENDER] += h64_prof_now(sys) - t0;
        i += 1 + n;
    }
    st->loadRam = 0;
}

static void load_range(std::vector<u32> &r, u32 op, const u64 *w, u32 addr, u32 width, u32 size)
{
    u32 w0 = (u32)(w[0] >> 32), w1 = (u32)w[0];
    u32 sl = (w0 >> 12) & 0xFFF, tl = w0 & 0xFFF, sh = (w1 >> 12) & 0xFFF, th = w1 & 0xFFF;
    u32 bpl = (width << size) >> 1, lo, hi;
    if (op == 0x33)
    {
        lo = addr + tl * bpl + ((sl << size) >> 1);
        hi = lo + ((((sh - sl + 1) & 0xFFF) << size) >> 1) + 16;
    }
    else if (op == 0x30)
    {
        u32 count = ((sh >> 2) - (sl >> 2) + 1) & 0xFFF;
        if (count > 256) count = 256;
        lo = addr + ((((tl >> 2) * width + (sl >> 2)) << size) >> 1);
        hi = lo + count * 2 + 16;
    }
    else
    {
        lo = addr + (tl >> 2) * bpl;
        hi = addr + ((th >> 2) + 1) * bpl + 16;
    }
    lo &= 0xFFFFF8;
    if (hi > H64_RDRAM_SIZE) hi = H64_RDRAM_SIZE;
    if (lo < hi) { r.push_back(lo); r.push_back(hi); }
}

static H64DpcAsync *dpc_async(H64System *sys)
{
    H64DpcAsync *a = sys->dpcAsync;
    u32 k;
    if (!a)
    {
        a = sys->dpcAsync = new H64DpcAsync;
        a->next = 0;
        a->pending = 0;
        a->workSnap = 0;
        a->timgAddr = a->timgWidth = a->timgSize = 0;
        a->timgKnown = 0;
        for (k = 0; k < 2; k++) { a->batch[k].sys = sys; a->batch[k].snap = 0; a->batch[k].queued = 0; }
        for (k = 0; k < 8; k++) { a->mb[k].sys = sys; a->mb[k].snap = 0; a->mb[k].queued = 0; }
        a->mnext = 0;
    }
    return a;
}

static void dpc_submit(H64System *sys, H64DpcAsync *a)
{
    H64DpcBatch *b = &a->mb[a->mnext & 7];
    a->pending = 0;
    a->mnext++;
    if (!sys->asyncStart || !sys->asyncWaitTicket)
    {
        dpc_merged_job(b);
        return;
    }
    b->ticket = sys->asyncStart(sys->asyncUser, dpc_merged_job, b);
    b->queued = 1;
}

void h64_rdp_async_flush(H64System *sys)
{
    if (sys->dpcAsync && sys->dpcAsync->pending) dpc_submit(sys, sys->dpcAsync);
}

void h64_rdp_async_forget_timg(H64System *sys)
{
    if (sys->dpcAsync) sys->dpcAsync->timgKnown = 0;
}

static void run_commands_merged(H64System *sys)
{
    H64RdpRegs *dp = &sys->dp;
    H64DpcAsync *a = dpc_async(sys);
    H64DpcBatch *b;
    u32 k;
    int sync = 0, fullSync = 0;
    a->words.clear();
    a->ranges.clear();
    dp->status |= DPC_PIPE_BUSY | DPC_START_GCLK;
    while (dp->current < dp->end)
    {
        u64 w = fetch_word(sys, dp->current);
        dp->current += 8;
        sys->dpCommand[sys->dpPendingWords++] = w;
        if (sys->dpPendingWords >= command_words((u32)(sys->dpCommand[0] >> 56) & 0x3F))
        {
            u32 opcode = (u32)(sys->dpCommand[0] >> 56) & 0x3F, i;
            a->words.push_back(sys->dpPendingWords);
            for (i = 0; i < sys->dpPendingWords; i++) a->words.push_back(sys->dpCommand[i]);
            if (opcode == 0x3D)
            {
                u32 w0 = (u32)(sys->dpCommand[0] >> 32);
                a->timgAddr = (u32)sys->dpCommand[0] & 0xFFFFFF;
                a->timgWidth = (w0 & 0x3FF) + 1;
                a->timgSize = (w0 >> 19) & 3;
                a->timgKnown = 1;
            }
            else if (opcode == 0x30 || opcode == 0x33 || opcode == 0x34)
            {
                if (a->timgKnown) load_range(a->ranges, opcode, sys->dpCommand, a->timgAddr, a->timgWidth, a->timgSize);
                else sync = 1;
            }
            sys->dpPendingWords = 0;
            sys->dpCommands++;
            if (opcode == 0x29)
            {
                dp->status &= ~(DPC_PIPE_BUSY | DPC_START_GCLK | DPC_CMD_BUSY | DPC_TMEM_BUSY);
                h64_mi_raise(sys, MI_INTR_DP);
                fullSync = 1;
            }
        }
    }
    if (a->words.empty()) return;
    sys->dpcRuns++;
    if (!sync && !a->workSnap) a->workSnap = (u8 *)h64_big_alloc(H64_RDRAM_SIZE);
    if (sync || !a->workSnap)
    {
        u64 t0 = h64_prof_now(sys);
        h64_hle_async_wait(sys);
        sys->prof[H64_PROF_WAIT_DPC] += h64_prof_now(sys) - t0;
        sys->dpcSyncRuns++;
        run_batch(sys, a->words);
        return;
    }
    b = &a->mb[a->mnext & 7];
    if (!a->pending)
    {
        if (b->queued)
        {
            u64 t0 = h64_prof_now(sys);
            sys->asyncWaitTicket(sys->asyncUser, b->ticket);
            sys->prof[H64_PROF_WAIT_DPC] += h64_prof_now(sys) - t0;
            b->queued = 0;
        }
        b->words.clear();
        b->data.clear();
        b->rl.clear();
        a->pending = 1;
    }
    b->words.push_back(0);
    b->words.push_back(a->ranges.size() / 2);
    for (k = 0; k + 1 < a->ranges.size(); k += 2)
    {
        u32 lo = a->ranges[k], hi = a->ranges[k + 1];
        size_t at = b->data.size();
        b->data.resize(at + (hi - lo));
        memcpy(&b->data[at], sys->rdram + lo, hi - lo);
        b->rl.push_back(lo);
        b->rl.push_back(hi);
    }
    b->words.insert(b->words.end(), a->words.begin(), a->words.end());
    if (fullSync || b->words.size() >= DPC_MERGE_MAX_WORDS || b->data.size() >= DPC_MERGE_MAX_DATA) dpc_submit(sys, a);
}

static void run_commands_async(H64System *sys)
{
    H64RdpRegs *dp = &sys->dp;
    H64DpcAsync *a;
    H64DpcBatch *b;
    u32 timgAddr = 0, timgWidth = 0, timgSize = 0, k;
    int timgKnown = 0, sync = 0;
    if (sys->options.dpcMerge)
    {
        run_commands_merged(sys);
        return;
    }
    a = dpc_async(sys);
    b = &a->batch[a->next & 1];
    if (b->queued)
    {
        u64 t0 = h64_prof_now(sys);
        sys->asyncWaitTicket(sys->asyncUser, b->ticket);
        sys->prof[H64_PROF_WAIT_DPC] += h64_prof_now(sys) - t0;
        b->queued = 0;
    }
    b->words.clear();
    a->ranges.clear();
    dp->status |= DPC_PIPE_BUSY | DPC_START_GCLK;
    while (dp->current < dp->end)
    {
        u64 w = fetch_word(sys, dp->current);
        dp->current += 8;
        sys->dpCommand[sys->dpPendingWords++] = w;
        if (sys->dpPendingWords >= command_words((u32)(sys->dpCommand[0] >> 56) & 0x3F))
        {
            u32 opcode = (u32)(sys->dpCommand[0] >> 56) & 0x3F, i;
            b->words.push_back(sys->dpPendingWords);
            for (i = 0; i < sys->dpPendingWords; i++) b->words.push_back(sys->dpCommand[i]);
            if (opcode == 0x3D)
            {
                u32 w0 = (u32)(sys->dpCommand[0] >> 32);
                timgAddr = (u32)sys->dpCommand[0] & 0xFFFFFF;
                timgWidth = (w0 & 0x3FF) + 1;
                timgSize = (w0 >> 19) & 3;
                timgKnown = 1;
            }
            else if (opcode == 0x30 || opcode == 0x33 || opcode == 0x34)
            {
                if (timgKnown) load_range(a->ranges, opcode, sys->dpCommand, timgAddr, timgWidth, timgSize);
                else sync = 1;
            }
            sys->dpPendingWords = 0;
            sys->dpCommands++;
            if (opcode == 0x29)
            {
                dp->status &= ~(DPC_PIPE_BUSY | DPC_START_GCLK | DPC_CMD_BUSY | DPC_TMEM_BUSY);
                h64_mi_raise(sys, MI_INTR_DP);
            }
        }
    }
    if (b->words.empty()) return;
    sys->dpcRuns++;
    if (!sync && !b->snap) b->snap = (u8 *)h64_big_alloc(H64_RDRAM_SIZE);
    if (sync || !b->snap)
    {
        u64 t0 = h64_prof_now(sys);
        h64_hle_async_wait(sys);
        sys->prof[H64_PROF_WAIT_DPC] += h64_prof_now(sys) - t0;
        sys->dpcSyncRuns++;
        run_batch(sys, b->words);
        return;
    }
    for (k = 0; k + 1 < a->ranges.size(); k += 2)
        h64_rdram_copy(b->snap, sys->rdram, a->ranges[k], a->ranges[k + 1] - a->ranges[k]);
    b->ticket = sys->asyncStart(sys->asyncUser, dpc_job, b);
    b->queued = 1;
    a->next++;
}

static void run_commands(H64System *sys)
{
    H64RdpRegs *dp = &sys->dp;
    if (dp->status & DPC_FREEZE) return;
    if (sys->asyncStart && sys->asyncWaitTicket && !sys->options.noRdpDraw)
    {
        run_commands_async(sys);
        return;
    }
    {
        u64 t0 = h64_prof_now(sys);
        h64_hle_async_wait(sys);
        sys->prof[H64_PROF_WAIT_DPC] += h64_prof_now(sys) - t0;
    }
    dp->status |= DPC_PIPE_BUSY | DPC_START_GCLK;
    while (dp->current < dp->end)
    {
        u64 w = fetch_word(sys, dp->current);
        dp->current += 8;
        sys->dpCommand[sys->dpPendingWords++] = w;
        if (sys->dpPendingWords >= command_words((u32)(sys->dpCommand[0] >> 56) & 0x3F))
        {
            u32 opcode = (u32)(sys->dpCommand[0] >> 56) & 0x3F;
            u64 t0 = h64_prof_now(sys);
            if (sys->renderer) sys->renderer->rdp(sys->renderer->user, sys->dpCommand, sys->dpPendingWords);
            else h64_rdp_command(sys, sys->dpCommand, sys->dpPendingWords);
            sys->prof[H64_PROF_RENDER] += h64_prof_now(sys) - t0;
            sys->dpPendingWords = 0;
            sys->dpCommands++;
            if (opcode == 0x29)
            {
                dp->status &= ~(DPC_PIPE_BUSY | DPC_START_GCLK | DPC_CMD_BUSY | DPC_TMEM_BUSY);
                h64_mi_raise(sys, MI_INTR_DP);
            }
        }
    }
}

void h64_rdp_hle_full_sync(H64System *sys)
{
    if (sys->dp.status & DPC_FREEZE)
        sys->dp.hleSyncPending = 1;
    else
        h64_mi_raise(sys, MI_INTR_DP);
}

u32 h64_dp_read(H64System *sys, u32 reg)
{
    H64RdpRegs *dp = &sys->dp;
    switch (reg & 7)
    {
    case 0: return dp->start;
    case 1: return dp->end;
    case 2: return dp->current;
    case 3: return dp->status;
    case 4:
        return ((u32)(sys->cpu.cycles * 2 / 3) - dp->clock) & 0xFFFFFF;
    case 5: return dp->bufBusy & 0xFFFFFF;
    case 6: return dp->pipeBusy & 0xFFFFFF;
    default: return dp->tmemCounter & 0xFFFFFF;
    }
}

void h64_dp_write(H64System *sys, u32 reg, u32 v)
{
    H64RdpRegs *dp = &sys->dp;
    switch (reg & 7)
    {
    case 0:
        if (!(dp->status & DPC_START_VALID))
        {
            dp->start = v & 0xFFFFF8;
            dp->status |= DPC_START_VALID;
        }
        return;
    case 1:
        dp->end = v & 0xFFFFF8;
        if (dp->status & DPC_START_VALID)
        {
            dp->current = dp->start;
            dp->status &= ~DPC_START_VALID;
        }
        run_commands(sys);
        return;
    case 3:
        if (v & 0x001) dp->status &= ~DPC_XBUS;
        if (v & 0x002) dp->status |= DPC_XBUS;
        if (v & 0x004)
        {
            dp->status &= ~DPC_FREEZE;
            run_commands(sys);
            if (dp->hleSyncPending)
            {
                dp->hleSyncPending = 0;
                h64_mi_raise(sys, MI_INTR_DP);
            }
        }
        if (v & 0x008) dp->status |= DPC_FREEZE;
        if (v & 0x010) dp->status &= ~DPC_FLUSH;
        if (v & 0x020) dp->status |= DPC_FLUSH;
        if (v & 0x040) dp->tmemCounter = 0;
        if (v & 0x080) dp->pipeBusy = 0;
        if (v & 0x100) dp->bufBusy = 0;
        if (v & 0x200) dp->clock = (u32)(sys->cpu.cycles * 2 / 3);
        return;
    }
}
