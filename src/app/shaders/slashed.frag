#version 440

// A picture in grey, crossed out by one diagonal slash from the top left to the bottom right, with
// a see-through gap on both sides of the slash (BooruIcon).
layout(location = 0) in vec2 coord;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec4 tint;
    float size;
};
layout(binding = 1) uniform sampler2D source;

void main()
{
    vec4 tex = texture(source, coord);
    vec4 grey = vec4(vec3(dot(tex.rgb, vec3(0.2126, 0.7152, 0.0722))), tex.a);

    // Distances in 16ths of the icon, the size it is drawn at most.
    vec2 p = coord * 16.0;
    float along = clamp((p.x + p.y) * 0.5, 1.2, 14.8);
    float d = length(p - vec2(along));
    float aa = 16.0 / max(size, 1.0);
    float slash = clamp((0.9 - d) / aa + 0.5, 0.0, 1.0);
    float picture = clamp((d - 2.4) / aa + 0.5, 0.0, 1.0);

    fragColor = (grey * picture + tint * slash) * qt_Opacity;
}
