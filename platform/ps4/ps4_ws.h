// Harissa64 - Nintendo 64 emulator for the PlayStation 4
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
// Harissa64 PS4 - 16:9 widescreen for ParaLLEl-RDP (the Xbox renderer's true
// 16:9, render/xenos/h64_xenos.cpp ws_* / hud_* / pillar_*, on RDP commands).
//
// ParaLLEl-RDP draws the N64's own image in RDRAM, so 16:9 is made by moving
// what is drawn into it: the 3D is narrowed 3/4 around the centre of its view
// (split screens: each view around its own), the 2D (fills, rectangles, flat
// triangles) keeps its proportions and is anchored left, centre or right of
// its region (Smart HUD), and the picture is shown across the 16:9 screen.
// A frame drawn over a full-screen 2D picture (prerendered rooms, menus) is
// drawn 4:3 and shown with sides (Smart pillarbox); 3D the game draws 16:9
// itself (its own option, a widescreen patch, the automatic 16:9: the core
// sends such viewports anamorphic) is not narrowed.
//
// No Vulkan here: ps4_video.cpp drives it on the console and h64test
// (--ps4-ws) on the PC, with the core's software RDP drawing the commands.
#ifndef PS4_WS_H
#define PS4_WS_H

#include "../../core/common/h64_types.h"
#include "../../render/api.h"

struct H64System;

enum
{
    PS4_WS_SHOW_43 = 0,
    PS4_WS_SHOW_WIDE = 1,
    PS4_WS_SHOW_AMBIENT = 2,
    PS4_WS_SHOW_BLACK = 3
};

struct Ps4Ws
{
    int on, hud, pillarMode;

    u32 cw, cycle, cimg, zimg;
    u64 scissorOrig;
    u64 scissorSent;
    int scissorClipped;
    int haveScissor;
    float fbh;

    int cand;
    int main;

    int vpValid, vpGameWide;
    float vpX0, vpX1;

    u32 frameImage;
    int presents;
    float bdRows;
    int narrowed, gameWide, gameWideHold, pillarHold;

    enum { HUD_BOXES = 512, HUD_GROUPS = 128 };
    struct Box { float x0, x1, y0, y1, L, R; };
    struct Group { float x0, x1, y0, y1, L, R; int anchor; };
    Box box[HUD_BOXES];
    Group group[HUD_GROUPS];
    int boxN, groupN;
    Box pbox[HUD_BOXES];
    int pboxN;

    enum { FBS = 8 };
    struct Fb { u32 addr, width; u8 wide, pillar, used, shown; u32 age; };
    Fb fb[FBS];
    u32 fbAge;
};

typedef void (*Ps4WsEmit)(void *user, const u64 *words, u32 count);

void ps4_ws_reset(Ps4Ws *w);
int ps4_ws_active(const Ps4Ws *w, const H64System *sys);
void ps4_ws_rdp(Ps4Ws *w, H64System *sys, const u64 *words, u32 count, Ps4WsEmit emit, void *user);
int ps4_ws_triangle(Ps4Ws *w, H64System *sys, const H64RenderVertex *a, const H64RenderVertex *b, const H64RenderVertex *c,
                    H64RenderVertex out[3], u64 *scissor);
void ps4_ws_viewport(Ps4Ws *w, float x0, float x1);
int ps4_ws_vi(Ps4Ws *w, H64System *sys);

#endif
