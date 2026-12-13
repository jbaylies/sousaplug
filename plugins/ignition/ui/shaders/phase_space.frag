#version 450
// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later

layout(set = 0, binding = 0) uniform Parameters
{
    vec4 innerTint;
    vec4 outerTint;
    vec4 resolution;
    float innerRadius;
    float dampingAmount;
    float saddlePoint;
} field;

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;

void main()
{
    float q = clamp(field.dampingAmount, 0.0, 1.0);
    float s = clamp(field.saddlePoint, 0.001, 0.999);
    float a = clamp(field.innerRadius, 0.0, 1.0);
    float m = 0.5 * (1.0 + a * a);
    float h = 0.5 * (1.0 - a * a) * sqrt(max(0.0, 1.0 - q / s));
    vec2 roots = sqrt(max(vec2(0.0), vec2(m - h, m + h)));

    float r = length(uv - vec2(0.5)) * (304.0 / 120.0);
    float pixel = 304.0 * max(field.resolution.z, field.resolution.w);
    vec2 widths = max(vec2(6.0, 4.0), vec2(pixel));
    vec2 halo = 1.0 - smoothstep(vec2(0.0), widths, 120.0 * abs(r - roots));
    vec2 alpha = halo * vec2(0.30 * field.innerTint.a, 0.22 * field.outerTint.a);
    color = (vec4(field.innerTint.rgb, 1.0) * alpha.x +
             vec4(field.outerTint.rgb, 1.0) * alpha.y) * min(1.0, (1.0 - q) / (1.0 - s));
}
