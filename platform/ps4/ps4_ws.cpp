// Harissa64 - Nintendo 64 emulator for the PlayStation 4
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
// Harissa64 PS4 - 16:9 widescreen for ParaLLEl-RDP (ps4_ws.h).
//
// The decisions are the Xbox renderer's (render/xenos/h64_xenos.cpp in
// Harissa64 for the Xbox 360, docs-local/widescreen_plan.md there): ws_x,
// ws_edge, ws_view_map, ws_2d_map, hud_make_groups, pillar_check,
// ws_frame_end. Here they change RDP commands instead of Xenos draws.
#include "ps4_ws.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/system/h64_system.h"

namespace {

bool wide_enough(float w, float fbw) { return w >= fbw * 0.9f; }

float ws_x(float px, float fbw) { return fbw * 0.5f + (px - fbw * 0.5f) * 0.75f; }

float ws_edge(const Ps4Ws *w, float e, float fbw, float tol)
{
    if (!w->main || e <= tol || e >= fbw - tol) return e;
    return ws_x(e, fbw);
}

bool pillar_allowed(const Ps4Ws *w, const H64System *sys)
{
    return w->pillarMode != 2 && !sys->options.gfxWsNative && !w->gameWideHold;
}

int hud_side(float c, float L, float R)
{
    float f = (c - L) / (R - L);
    return f < 0.34f ? 0 : f > 0.66f ? 2 : 1;
}

bool hud_same_region(float L, float R, float L2, float R2)
{
    return L - L2 < 1.0f && L2 - L < 1.0f && R - R2 < 1.0f && R2 - R < 1.0f;
}

void hud_make_groups(Ps4Ws *w)
{
    static int parent[Ps4Ws::HUD_BOXES];
    static Ps4Ws::Group old[Ps4Ws::HUD_GROUPS];
    int i, j, k, n = w->boxN, gn = 0, oldN = w->groupN;
    if (!n) return;
    memcpy(old, w->group, sizeof(old[0]) * oldN);
    for (i = 0; i < n; i++) parent[i] = i;
    for (i = 0; i < n; i++)
    {
        const Ps4Ws::Box *a = &w->box[i];
        for (j = i + 1; j < n; j++)
        {
            const Ps4Ws::Box *b = &w->box[j];
            const float ha = a->y1 - a->y0, hb = b->y1 - b->y0, gy = (ha < hb ? ha : hb) * 0.8f;
            const float ty = gy > 3.0f ? gy : 3.0f;
            if (b->x0 > a->x1 + 6.0f || a->x0 > b->x1 + 6.0f || b->y0 > a->y1 + ty || a->y0 > b->y1 + ty) continue;
            if (!hud_same_region(a->L, a->R, b->L, b->R)) continue;
            int ra = i, rb = j;
            while (parent[ra] != ra) ra = parent[ra];
            while (parent[rb] != rb) rb = parent[rb];
            if (ra != rb) parent[rb] = ra;
        }
    }
    for (i = 0; i < n; i++)
    {
        int r = i;
        const Ps4Ws::Box *b = &w->box[i];
        while (parent[r] != r) r = parent[r];
        for (k = 0; k < gn; k++)
            if (w->group[k].anchor == -1 - r) break;
        Ps4Ws::Group *g;
        if (k == gn)
        {
            if (gn == Ps4Ws::HUD_GROUPS) continue;
            g = &w->group[gn++];
            g->x0 = b->x0; g->x1 = b->x1; g->y0 = b->y0; g->y1 = b->y1; g->L = b->L; g->R = b->R;
            g->anchor = -1 - r;
            continue;
        }
        g = &w->group[k];
        if (b->x0 < g->x0) g->x0 = b->x0;
        if (b->x1 > g->x1) g->x1 = b->x1;
        if (b->y0 < g->y0) g->y0 = b->y0;
        if (b->y1 > g->y1) g->y1 = b->y1;
    }
    for (k = 0; k < gn; k++)
    {
        Ps4Ws::Group *g = &w->group[k];
        float c = (g->x0 + g->x1) * 0.5f, f = (c - g->L) / (g->R - g->L);
        int side = hud_side(c, g->L, g->R);
        if (g->x1 - g->x0 > (g->R - g->L) * 0.6f) side = 1;
        if ((f > 0.28f && f < 0.40f) || (f > 0.60f && f < 0.72f))
        {
            for (i = 0; i < oldN; i++)
                if (hud_same_region(old[i].L, old[i].R, g->L, g->R) && old[i].x0 <= g->x1 && g->x0 <= old[i].x1 &&
                    old[i].y0 <= g->y1 && g->y0 <= old[i].y1)
                {
                    side = old[i].anchor;
                    break;
                }
        }
        g->anchor = side;
    }
    w->groupN = gn;
    memcpy(w->pbox, w->box, sizeof(w->box[0]) * w->boxN);
    w->pboxN = w->boxN;
    w->boxN = 0;
}

float word_centre(const Ps4Ws *w, float x0, float x1, float y0, float y1)
{
    float lo = x0, hi = x1;
    bool grew = true;
    const float h = y1 - y0;
    for (int pass = 0; grew && pass < 8; pass++)
    {
        grew = false;
        for (int i = 0; i < w->pboxN; i++)
        {
            const Ps4Ws::Box *b = &w->pbox[i];
            const float oy = (b->y1 < y1 ? b->y1 : y1) - (b->y0 > y0 ? b->y0 : y0);
            const float bh = b->y1 - b->y0;
            if (oy < (bh < h ? bh : h) * 0.5f) continue;
            if (bh > h * 2.0f || h > bh * 2.0f) continue;
            const float gap = (h > 4.0f ? h : 4.0f) * 1.5f;
            if (b->x1 < lo - gap || b->x0 > hi + gap) continue;
            if (b->x0 < lo) { lo = b->x0; grew = true; }
            if (b->x1 > hi) { hi = b->x1; grew = true; }
        }
    }
    return (lo + hi) * 0.5f;
}

void region_of(const Ps4Ws *w, float fbw, float *L, float *R)
{
    *L = 0.0f;
    *R = fbw;
    if (!w->haveScissor) return;
    *L = (float)((w->scissorOrig >> 44) & 0xFFF) * 0.25f;
    *R = (float)((w->scissorOrig >> 12) & 0xFFF) * 0.25f;
    if (*L < 0.0f) *L = 0.0f;
    if (*R > fbw) *R = fbw;
    if (*R - *L < 8.0f) { *L = 0.0f; *R = fbw; }
}

bool region_stretch(const Ps4Ws *w, float x0, float x1, float fbw, bool edgeToEdge, float *a, float *b)
{
    float L, R;
    region_of(w, fbw, &L, &R);
    if (R - L >= fbw - 1.0f) return false;
    const bool covers = edgeToEdge ? (x0 > L - 0.6f && x0 < L + 0.6f && x1 > R - 0.6f && x1 < R + 0.6f) : wide_enough(x1 - x0, R - L);
    if (!covers) return false;
    const float L2 = ws_edge(w, L, fbw, 1.0f), R2 = ws_edge(w, R, fbw, 1.0f);
    *a = (R2 - L2) / (R - L);
    *b = L2 - L * *a;
    return true;
}

void map_2d(Ps4Ws *w, const H64System *sys, float x0, float x1, float y0, float y1, float fbw, float *a, float *b,
            float *ax = nullptr)
{
    float L = 0.0f, R = fbw;
    int side, best = -1, i;
    float bestArea = 0.0f;
    const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    if (ax) *ax = cx;
    if (!w->main || w->hud == 2) { *a = 1.0f; *b = 0.0f; return; }
    *a = 0.75f;
    w->narrowed = 1;
    region_of(w, fbw, &L, &R);
    if (w->boxN < Ps4Ws::HUD_BOXES)
    {
        Ps4Ws::Box *h = &w->box[w->boxN++];
        h->x0 = x0; h->x1 = x1; h->y0 = y0; h->y1 = y1; h->L = L; h->R = R;
    }
    for (i = 0; i < w->groupN; i++)
    {
        const Ps4Ws::Group *g = &w->group[i];
        if (cx < g->x0 - 6.0f || cx > g->x1 + 6.0f || cy < g->y0 - 3.0f || cy > g->y1 + 3.0f) continue;
        if (!hud_same_region(g->L, g->R, L, R)) continue;
        float area = (g->x1 - g->x0) * (g->y1 - g->y0);
        if (best < 0 || area < bestArea) { best = i; bestArea = area; }
    }
    if (w->hud == 1 || sys->options.gfxWsHudCentre)
    {
        *b = fbw * 0.125f;
        if (ax) *ax = word_centre(w, x0, x1, y0, y1);
        return;
    }
    const float L2 = ws_edge(w, L, fbw, 1.0f), R2 = ws_edge(w, R, fbw, 1.0f);
    if (best >= 0)
    {
        side = w->group[best].anchor;
        if (ax) *ax = side == 0 ? w->group[best].x0 : side == 2 ? w->group[best].x1 : (w->group[best].x0 + w->group[best].x1) * 0.5f;
    }
    else
    {
        side = hud_side(cx, L, R);
        if (x1 - x0 > (R - L) * 0.6f) side = 1;
    }
    if (side == 0) *b = L2 - L * 0.75f;
    else if (side == 2) *b = R2 - R * 0.75f;
    else *b = (L2 + R2) * 0.5f - (L + R) * 0.5f * 0.75f;
}

void map_view(const Ps4Ws *w, const H64System *sys, float fbw, float *a, float *b)
{
    if (!w->main || sys->options.gfxWsNative || w->vpGameWide) { *a = 1.0f; *b = 0.0f; return; }
    *a = 0.75f;
    if (!w->vpValid) { *b = fbw * 0.125f; return; }
    const float m = (w->vpX0 + w->vpX1) * 0.5f;
    const float m2 = (ws_edge(w, w->vpX0, fbw, 1.0f) + ws_edge(w, w->vpX1, fbw, 1.0f)) * 0.5f;
    *b = m2 - m * 0.75f;
}

Ps4Ws::Fb *fb_of(Ps4Ws *w, u32 addr, int make)
{
    int i, oldest = 0;
    for (i = 0; i < Ps4Ws::FBS; i++)
        if (w->fb[i].used && w->fb[i].addr == addr) return &w->fb[i];
    if (!make) return nullptr;
    for (i = 0; i < Ps4Ws::FBS; i++)
    {
        if (!w->fb[i].used) { oldest = i; break; }
        if (w->fb[i].age < w->fb[oldest].age) oldest = i;
    }
    memset(&w->fb[oldest], 0, sizeof(w->fb[oldest]));
    w->fb[oldest].used = 1;
    w->fb[oldest].addr = addr;
    return &w->fb[oldest];
}

void mark_fb(Ps4Ws *w)
{
    Ps4Ws::Fb *f = fb_of(w, w->cimg, 1);
    f->width = w->cw;
    f->wide = (u8)w->main;
    f->pillar = (u8)(w->cand && !w->main);
    f->age = ++w->fbAge;
    f->shown = 0;
}

void frame_end(Ps4Ws *w)
{
    static int dbg = -1;
    if (dbg < 0) dbg = getenv("PS4WS_DEBUG") != nullptr;
    if (dbg) fprintf(stderr, "[ws] frame end: image %06X, %d boxes, %d groups before, presents %d\n", w->frameImage, w->boxN, w->groupN, w->presents);
    if (w->pillarHold > 0 && w->bdRows <= 0.0f) w->pillarHold--;
    if (w->gameWide) w->gameWideHold = 8;
    else if (w->gameWideHold > 0) w->gameWideHold--;
    w->bdRows = 0.0f;
    w->narrowed = 0;
    w->gameWide = 0;
    w->presents = 0;
    hud_make_groups(w);
}

u64 scissor_now(const Ps4Ws *w, const H64System *sys, u64 w0)
{
    const float fbw = (float)w->cw;
    s32 lo = (s32)((w0 >> 44) & 0xFFF), hi = (s32)((w0 >> 12) & 0xFFF);
    if (!w->main || wide_enough((hi - lo) * 0.25f, fbw) || (sys->options.gfxWsBorder && lo <= 64 && hi >= ((s32)w->cw - 16) * 4) ||
        sys->options.gfxWsNative || w->gameWideHold || w->gameWide)
        return w0;
    s32 nlo = (s32)(ws_edge(w, lo * 0.25f, fbw, 1.0f) * 4.0f + 0.5f), nhi = (s32)(ws_edge(w, hi * 0.25f, fbw, 1.0f) * 4.0f + 0.5f);
    if (nlo < 0) nlo = 0;
    if (nhi > 0xFFF) nhi = 0xFFF;
    return (w0 & ~((0xFFFull << 44) | (0xFFFull << 12))) | ((u64)nlo << 44) | ((u64)nhi << 12);
}

void pillar_check(Ps4Ws *w, H64System *sys, Ps4WsEmit emit, void *user)
{
    if (!w->cand || w->bdRows < w->fbh * 0.9f) return;
    w->pillarHold = 8;
    if (!w->main || w->narrowed || w->gameWide || !pillar_allowed(w, sys)) return;
    w->main = 0;
    mark_fb(w);
    if (w->haveScissor)
    {
        emit(user, &w->scissorOrig, 1);
        w->scissorSent = w->scissorOrig;
        w->scissorClipped = 0;
    }
}

s32 map_fx(s32 x, float a, float b, bool whole)
{
    float r = x * a + b * 4.0f;
    s32 v = (s32)(r >= 0 ? r + 0.5f : r - 0.5f);
    if (whole) v = (v + 2) & ~3;
    return v < 0 ? 0 : v > 0xFFF ? 0xFFF : v;
}

}

void ps4_ws_reset(Ps4Ws *w)
{
    const int on = w->on, hud = w->hud, pillar = w->pillarMode;
    memset(w, 0, sizeof(*w));
    w->on = on;
    w->hud = hud;
    w->pillarMode = pillar;
    w->cw = 320;
    w->fbh = 240.0f;
    w->frameImage = 0xFFFFFFFFu;
}

int ps4_ws_active(const Ps4Ws *w, const H64System *sys) { return w->on && sys && sys->options.hleGfx; }

void ps4_ws_rdp(Ps4Ws *w, H64System *sys, const u64 *words, u32 count, Ps4WsEmit emit, void *user)
{
    const u32 op = (u32)(words[0] >> 56) & 0x3F;
    u64 out[2];
    if (op == 0x3F)
    {
        w->cw = (u32)((words[0] >> 32) & 0x3FF) + 1;
        w->cimg = (u32)words[0] & 0xFFFFFF;
        const u32 viw = sys->vi.regs[2] & 0xFFF;
        w->cand = ps4_ws_active(w, sys) && (!viw || (float)w->cw >= (float)viw * 0.98f);
        if (w->cand && w->cimg != w->frameImage)
        {
            const Ps4Ws::Fb *f = fb_of(w, w->cimg, 0);
            if (!f || f->shown) frame_end(w);
            w->frameImage = w->cimg;
        }
        w->main = w->cand && !(w->pillarHold > 0 && pillar_allowed(w, sys));
        if (ps4_ws_active(w, sys)) mark_fb(w);
        emit(user, words, count);
        return;
    }
    if (op == 0x3E) w->zimg = (u32)words[0] & 0xFFFFFF;
    else if (op == 0x2F) w->cycle = (u32)(words[0] >> 52) & 3;
    if (!ps4_ws_active(w, sys))
    {
        emit(user, words, count);
        return;
    }
    if (w->scissorClipped && (op == 0x24 || op == 0x25 || op == 0x36 || (op >= 0x08 && op <= 0x0F)))
    {
        u64 sc = w->main ? scissor_now(w, sys, w->scissorOrig) : w->scissorOrig;
        emit(user, &sc, 1);
        w->scissorSent = sc;
        w->scissorClipped = 0;
    }
    const float fbw = (float)w->cw;
    if (op == 0x2D)
    {
        w->scissorOrig = words[0];
        w->haveScissor = 1;
        if (w->cand)
        {
            float h = (float)(words[0] & 0xFFF) * 0.25f;
            if (h >= 16.0f) w->fbh = h;
        }
        out[0] = scissor_now(w, sys, words[0]);
        emit(user, out, 1);
        w->scissorSent = out[0];
        w->scissorClipped = 0;
        return;
    }
    if (op != 0x36 && op != 0x24 && op != 0x25)
    {
        emit(user, words, count);
        return;
    }
    const bool whole = w->cycle >= 2;
    const s32 l = (s32)((words[0] >> 12) & 0xFFF), r = (s32)((words[0] >> 44) & 0xFFF) + (whole ? 4 : 0);
    const s32 t = (s32)(words[0] & 0xFFF), bo = (s32)((words[0] >> 32) & 0xFFF) + (whole ? 4 : 0);
    const bool full = wide_enough((r - l) * 0.25f, fbw);
    if (full && w->cand && w->cimg != w->zimg)
    {
        if (op != 0x36)
        {
            w->bdRows += (bo - t) * 0.25f;
            pillar_check(w, sys, emit, user);
        }
        else if ((bo - t) * 0.25f >= w->fbh * 0.7f)
            w->bdRows = 0.0f;
    }
    const bool border = sys->options.gfxWsBorder != 0 && (l < 4 || r >= (s32)w->cw * 4);
    if (!w->main || r <= l || full || border)
    {
        emit(user, words, count);
        return;
    }
    float a, b, ax = (l + r) * 0.125f;
    if (!region_stretch(w, l * 0.25f, r * 0.25f, fbw, false, &a, &b))
        map_2d(w, sys, l * 0.25f, r * 0.25f, t * 0.25f, bo * 0.25f, fbw, &a, &b, &ax);
    if (a == 1.0f && b == 0.0f)
    {
        emit(user, words, count);
        return;
    }
    s32 nl, nr;
    out[1] = count > 1 ? words[1] : 0;
    if (op != 0x36 && w->cycle == 2)
    {
        const s32 wd = r - l;
        s32 c = l + (s32)((ax * a + b - ax) * 4.0f);
        c = (c + 2) & ~3;
        if (c < 0) c = 0;
        nl = c;
        nr = c + wd;
    }
    else
    {
        nl = map_fx(l, a, b, whole);
        nr = map_fx(r, a, b, whole);
        if (op != 0x36 && count > 1)
        {
            const int sh = op == 0x25 ? 0 : 16;
            s32 d = (s16)(words[1] >> sh);
            d = (s32)((float)d / a + (d >= 0 ? 0.5f : -0.5f));
            if (d > 32767) d = 32767;
            if (d < -32768) d = -32768;
            out[1] = (words[1] & ~(0xFFFFull << sh)) | ((u64)(u16)d << sh);
        }
    }
    if (whole) nr = nr >= 4 ? nr - 4 : 0;
    if (nr > 0xFFF) nr = 0xFFF;
    out[0] = (words[0] & ~((0xFFFull << 44) | (0xFFFull << 12))) | ((u64)nr << 44) | ((u64)nl << 12);
    emit(user, out, count > 2 ? 2 : count);
}

int view_scissor(Ps4Ws *w, const H64System *sys, bool view, u64 *scissor)
{
    const bool clip = view && w->main && w->haveScissor && w->vpValid && sys->options.gfxViewportClip;
    if (!clip && !w->scissorClipped) return 0;
    u64 sc = w->main ? scissor_now(w, sys, w->scissorOrig) : w->scissorOrig;
    if (clip)
    {
        const float fbw = (float)w->cw;
        float a, b;
        map_view(w, sys, fbw, &a, &b);
        const float m = (w->vpX0 + w->vpX1) * 0.5f * a + b, half = (w->vpX1 - w->vpX0) * 0.5f;
        s32 lo = (s32)((m - half) * 4.0f + 0.5f), hi = (s32)((m + half) * 4.0f + 0.5f);
        const s32 slo = (s32)((sc >> 44) & 0xFFF), shi = (s32)((sc >> 12) & 0xFFF);
        if (lo < slo) lo = slo;
        if (hi > shi) hi = shi;
        if (hi < lo) hi = lo;
        sc = (sc & ~((0xFFFull << 44) | (0xFFFull << 12))) | ((u64)lo << 44) | ((u64)hi << 12);
    }
    w->scissorClipped = clip;
    if (sc == w->scissorSent) return 0;
    w->scissorSent = sc;
    *scissor = sc;
    return 1;
}

int ps4_ws_triangle(Ps4Ws *w, H64System *sys, const H64RenderVertex *a, const H64RenderVertex *b, const H64RenderVertex *c,
                    H64RenderVertex out[3], u64 *scissor)
{
    out[0] = *a;
    out[1] = *b;
    out[2] = *c;
    if (!ps4_ws_active(w, sys)) return 0;
    const bool flat = a->invw == 1.0f && b->invw == 1.0f && c->invw == 1.0f;
    const int sc = view_scissor(w, sys, true, scissor);
    if (w->cand && w->vpGameWide && !flat) w->gameWide = 1;
    if (!w->main) return sc;
    const float fbw = (float)w->cw;
    float lo = a->x, hi = a->x, ylo = a->y, yhi = a->y;
    for (int i = 1; i < 3; i++)
    {
        if (out[i].x < lo) lo = out[i].x;
        if (out[i].x > hi) hi = out[i].x;
        if (out[i].y < ylo) ylo = out[i].y;
        if (out[i].y > yhi) yhi = out[i].y;
    }
    if ((lo > -0.6f && lo < 0.6f && hi > fbw - 0.6f && hi < fbw + 0.6f) || (flat && wide_enough(hi - lo, fbw))) return sc;
    float ka, kb;
    if (flat && w->vpValid && w->vpX1 - w->vpX0 < fbw * 0.98f && lo <= w->vpX0 + 0.6f && hi >= w->vpX1 - 0.6f)
    {
        float va, vb;
        map_view(w, sys, fbw, &va, &vb);
        const float m = (w->vpX0 + w->vpX1) * 0.5f;
        ka = 1.0f;
        kb = m * va + vb - m;
    }
    else if (region_stretch(w, lo, hi, fbw, !flat, &ka, &kb)) {}
    else if (flat) map_2d(w, sys, lo, hi, ylo, yhi, fbw, &ka, &kb);
    else map_view(w, sys, fbw, &ka, &kb);
    if (ka == 1.0f && kb == 0.0f) return sc;
    w->narrowed = 1;
    for (int i = 0; i < 3; i++) out[i].x = out[i].x * ka + kb;
    return sc;
}

void ps4_ws_viewport(Ps4Ws *w, float x0, float x1)
{
    w->vpGameWide = x0 > x1;
    if (x0 > x1) { float t = x0; x0 = x1; x1 = t; }
    w->vpValid = x1 > x0;
    w->vpX0 = x0;
    w->vpX1 = x1;
}

int ps4_ws_vi(Ps4Ws *w, H64System *sys)
{
    if (!ps4_ws_active(w, sys)) return PS4_WS_SHOW_43;
    if (++w->presents >= 3) frame_end(w);
    const u32 origin = sys->vi.regs[1] & 0xFFFFFF;
    const Ps4Ws::Fb *best = nullptr;
    for (int i = 0; i < Ps4Ws::FBS; i++)
    {
        const Ps4Ws::Fb *f = &w->fb[i];
        if (!f->used || f->addr > origin || origin - f->addr > f->width * 4 * 32) continue;
        if (!best || f->addr > best->addr) best = f;
    }
    if (best) ((Ps4Ws::Fb *)best)->shown = 1;
    if (best && best->wide) return PS4_WS_SHOW_WIDE;
    if (w->pillarMode == 2) return PS4_WS_SHOW_WIDE;
    return w->pillarMode == 1 ? PS4_WS_SHOW_BLACK : PS4_WS_SHOW_AMBIENT;
}
