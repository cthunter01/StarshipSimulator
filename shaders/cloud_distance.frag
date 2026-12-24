#version 450

// How far the clouds' half-size picture may look in each of its pixels: the distance to what is
// solid there. Each stands for four of the full picture's pixels, which may be a near branch and
// far land; taking the nearest and the farthest by turns, like a chessboard, keeps both in reach
// of cloud_composite.frag.
layout(set = 2, binding = 0) uniform sampler2D solidScene;  // RenderTargets::solid()

layout(location = 0) out vec4 outDistance;

void main()
{
    ivec2 at   = ivec2(gl_FragCoord.xy);
    ivec2 size = textureSize(solidScene, 0) - 1;
    float near = 1e9;
    float far  = 0.0;
    for (int k = 0; k < 4; ++k)
    {
        float d = texelFetch(solidScene, min((at * 2) + ivec2(k & 1, k >> 1), size), 0).a;
        near    = min(near, d);
        far     = max(far, d);
    }
    outDistance = vec4(((at.x + at.y) & 1) == 0 ? near : far, 0.0, 0.0, 1.0);
}
