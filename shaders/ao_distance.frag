#version 450

// The distance to what is solid, at half size, for the ambient-occlusion pass. A pixel on an edge
// holds the average of what lies in front and behind, a distance where nothing is: of each four
// pixels this keeps one from the pair that agree best, so it is a real surface.
layout(set = 2, binding = 0) uniform sampler2D solid;

layout(location = 0) out float outDistance;

void main()
{
    ivec2 last = textureSize(solid, 0) - 1;
    ivec2 at   = ivec2(gl_FragCoord.xy) * 2;
    vec4  d    = vec4(texelFetch(solid, min(at, last), 0).a,
                      texelFetch(solid, min(at + ivec2(1, 0), last), 0).a,
                      texelFetch(solid, min(at + ivec2(0, 1), last), 0).a,
                      texelFetch(solid, min(at + ivec2(1, 1), last), 0).a);
    // Sort: a <= b <= c <= e.
    vec2  p = vec2(min(d.x, d.y), max(d.x, d.y));
    vec2  q = vec2(min(d.z, d.w), max(d.z, d.w));
    float a = min(p.x, q.x);
    float e = max(p.y, q.y);
    float m = max(p.x, q.x);
    float n = min(p.y, q.y);
    float b = min(m, n);
    float c = max(m, n);
    // How far apart the pairs are, near and far, in proportion.
    outDistance = (b - a) * c <= (e - c) * a * 1.5 ? b : c;
}
