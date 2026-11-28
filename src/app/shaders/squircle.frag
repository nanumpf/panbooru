#version 440

// Superellipse-cornered rounded rectangle, clipped analytically (anti-aliased), with an optional
// inset outline whose outer edge is the clip edge. One pass, no offscreen texture.
// The web client's corner is a cubic with control 0.75; |x|^n + |y|^n = r^n with n = 2.8 matches it.

layout(location = 0) in vec2 coord;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 size;
    float radius;
    float exponent;
    vec4 bgColor;
    vec4 outlineColor;
    float outlineWidth;
};
layout(binding = 1) uniform sampler2D source;

float squircleDistance(vec2 p, vec2 halfSize, float r, float n)
{
    vec2 q = abs(p) - (halfSize - vec2(r));
    vec2 m = max(q, vec2(0.0));
    float corner = pow(pow(m.x, n) + pow(m.y, n), 1.0 / n);
    return corner + min(max(q.x, q.y), 0.0) - r;
}

void main()
{
    vec2 p = (coord - 0.5) * size;
    float r = min(radius, min(size.x, size.y) * 0.5);
    float d = squircleDistance(p, size * 0.5, r, exponent);
    float aa = max(length(vec2(dFdx(d), dFdy(d))), 0.0001);
    float mask = clamp(0.5 - d / aa, 0.0, 1.0);

    vec4 tex = texture(source, coord);
    // Colors arrive premultiplied from ShaderEffect; use opaque colors in practice.
    vec4 c = tex + bgColor * (1.0 - tex.a);

    float cover = clamp(0.5 - (-d - outlineWidth) / aa, 0.0, 1.0) * step(0.001, outlineWidth);
    c = c * (1.0 - cover) + outlineColor * cover;
    fragColor = c * mask * qt_Opacity;
}
