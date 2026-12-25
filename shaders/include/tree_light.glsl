// The sunlight on a tree, worked out once for all of it in its vertex shader. Include frame.glsl,
// habitat.glsl, landscape.glsl and clouds.glsl first.

// The two strongest beams of sunlight at a place, with the air, the glass and the clouds they came
// through, but not yet what faces them.
struct TreeLight
{
    vec3 toward[2];
    vec3 color[2];
    ivec2 beam;
};

TreeLight treeLight(sampler2D cloudMap, vec3 p)
{
    TreeLight light;
    light.toward[0] = light.toward[1] = vec3(0.0, 0.0, 1.0);
    light.color[0] = light.color[1] = vec3(0.0);
    light.beam                      = ivec2(-1);
    for (int i = 0; i < beamCount(); ++i)
    {
        vec3 toward = beamDirection(p, i);
        vec3 beam   = beamLight(p, toward, i);
        if (beam.g <= 0.0)
        {
            continue;
        }
        beam *= cloudShade(cloudMap, p, toward);
        int slot = beam.g > light.color[0].g ? 0 : (beam.g > light.color[1].g ? 1 : 2);
        if (slot == 0)
        {
            light.toward[1] = light.toward[0];
            light.color[1]  = light.color[0];
            light.beam[1]   = light.beam[0];
        }
        if (slot < 2)
        {
            light.toward[slot] = toward;
            light.color[slot]  = beam;
            light.beam[slot]   = i;
        }
    }
    return light;
}

// A short terrain shadow: whether a hill stands between the foot of a tree and the sun. A tenth of
// the ground's own march (terrainShadow), which every vertex can afford.
float hillShadow(sampler2D heightMap, sampler2D profileMap, sampler2D arcMap, vec3 foot, vec3 toward)
{
    float lit = 1.0;
    float t   = 18.0;
    for (int k = 0; k < 9; ++k)
    {
        vec3 q = foot + localUp(foot) * 6.0 + toward * t;
        if (q.z <= landscape.extent.x || q.z >= landscape.extent.y || (torusTube() && !inTube(q)) ||
            pastAxis(q, toward))
        {
            break;
        }
        float u       = textureLod(arcMap, vec2((q.z - landscape.extent.x) /
                                                    (landscape.extent.y - landscape.extent.x), 0.5),
                                   0.0).r;
        float row     = u / landscape.grid.z;
        float column  = atan(q.y, q.x) / landscape.grid.w;
        float groundR = textureLod(profileMap, profileUv(row), 0.0).y -
                        decodeHeight(textureLod(heightMap, heightUv(vec2(column, row)), 0.0).r);
        lit = min(lit, clamp(0.5 + (groundR - length(q.xy)) / (0.02 * t + 2.0), 0.0, 1.0));
        t   = t * 1.62 + 4.0;
    }
    return lit;
}
