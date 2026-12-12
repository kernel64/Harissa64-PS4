#version 450
// Harissa64 - Nintendo 64 emulator for the PlayStation 4
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(push_constant) uniform Push { vec4 rect; vec4 uvRect; vec4 prm; } pc;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
void main()
{
    vec3 acc = vec3(0.0);
    for (int y = -3; y <= 3; y++)
        for (int x = -3; x <= 3; x++)
            acc += texture(tex, uv + vec2(float(x) * pc.prm.x, float(y) * pc.prm.y)).rgb;
    color = vec4(acc * (pc.prm.z / 49.0), 1.0);
}
