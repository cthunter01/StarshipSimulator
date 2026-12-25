// The sun's shadow maps: cascades of depth along the one beam that casts, all on one light plane
// fixed in the habitat. Must match StarshipSimulator::gpu::ShadowUniforms. Define UNIFORM_SET (3),
// SHADOW_UNIFORM (its uniform slot) and SHADOW_SAMPLER (its fragment sampler binding) and include
// frame.glsl before this.
//
//   treeShadow(cameraRelative, normal, beam)   everything that stands on the ground
//   crownShadow(cameraRelative, normal, beam)  the same for the crowns of trees
//   hillShade(cameraRelative, beam)            the hills themselves, for what is not the ground
//                                              (the ground marches for its own: terrainShadow)
//   hillReach(position, beam)                  how far (m) that march need go
// All say how much of the beam gets past, 1 = all of it.

const int SHADOW_CASCADES = 4;
const int HILL_LAYER      = 4;  // after the cascades: how high the hills' shade reaches
// And then what spares work: over the top of this layer, the nearest depth in every block of a
// cascade's texels, in a tile for each cascade, and beside those the farthest (shadow_bounds.frag).
// In the two quarters below: how far off a hill can be in the way of the beam that casts or, where
// there are two suns, of each of them (hill_reach.frag).
const int SPARING_LAYER = 5;
const int SHADOW_BLOCK  = 8;  // texels along each side of a block

layout(std140, set = UNIFORM_SET, binding = SHADOW_UNIFORM) uniform Shadow
{
    mat4 lightFromCameraRelative;   // -> the light plane, from where the camera is on it (xyzw)
    vec4 cascades[SHADOW_CASCADES];  // x: scale to texture coordinates, y, z: offset, w: texel
    vec4 params;   // x: 1 = in use, y: window whose beam, z, w: depths into metres (depthApart)
    vec4 right;    // the light plane's axes and the light's way; w: where the camera is on it (a
    vec4 up;       // point light, else 0)...
    vec4 forward;  // ...and of this one, 1 for a point light and 0 for a direction
    vec4 hills;    // x, y: the hill map's range of z, z: the radius it holds as 1, w: tan(half Sun)
}
shadow;

layout(set = 2, binding = SHADOW_SAMPLER) uniform sampler2DArray shadowMap;

// A point as the light sees it.
struct Shaded
{
    vec2  plane;  // where it is on the light plane, from the camera's own place there
    float depth;
    float scale;       // metres to a unit of the plane, at its depth
    float depthPerM;   // how much deeper a metre along the light plane's normal is
    vec2  slope;       // metres its surface falls away along the light, per metre over the plane
    float slant;       // how much longer the light's way is than along the plane's normal
};

Shaded shadedPoint(vec3 cameraRelative, vec3 normal)
{
    vec4   c = shadow.lightFromCameraRelative * vec4(cameraRelative, 1.0);
    Shaded s;
    s.plane      = c.xy / c.w;
    s.depth      = c.z / c.w;
    s.scale      = c.w;
    float along  = 1.0 - shadow.params.w * s.depth;
    s.depthPerM  = along * along / shadow.params.z;
    // The way the light comes, in the plane's axes, and the surface's fall along it.
    vec2  ray    = shadow.forward.w * (s.plane + vec2(shadow.right.w, shadow.up.w));
    vec2  tilt   = vec2(dot(normal, shadow.right.xyz), dot(normal, shadow.up.xyz));
    float facing = dot(vec3(tilt, dot(normal, shadow.forward.xyz)), vec3(ray, 1.0));
    s.slope      = facing < -0.02 ? -tilt / facing : vec2(0.0);
    s.slope *= min(1.0, 5.0 / max(length(s.slope), 1e-3));
    s.slant      = length(vec3(ray, 1.0));
    return s;
}

// Metres between two depths, along the light plane's normal.
vec4 depthApart(float receiver, vec4 blocker)
{
    return shadow.params.z * (receiver - blocker) /
           ((1.0 - shadow.params.w * receiver) * (1.0 - shadow.params.w * blocker));
}

// Where a point falls on a cascade, 0..1 inside it.
vec2 cascadeUv(int cascade, vec2 plane)
{
    vec4 c = shadow.cascades[cascade];
    return vec2(plane.x, -plane.y) * c.x + c.yz;
}

// The nearest (x) and the farthest (y) depth among a cascade's texels within three of a place on it
// (in texels), and some way beyond.
vec2 depthBounds(int cascade, vec2 at, float size)
{
    float across = size / float(SHADOW_BLOCK);
    vec2  block  = clamp(at / float(SHADOW_BLOCK), vec2(1.0), vec2(across - 1.0));
    vec2  from   = block + vec2(float(cascade) * across, 0.0);
    vec4  near   = textureGather(shadowMap, vec3(from / size, float(SPARING_LAYER)), 0);
    from.x += float(SHADOW_CASCADES) * across;
    vec4  far    = textureGather(shadowMap, vec3(from / size, float(SPARING_LAYER)), 0);
    return vec2(min(min(near.x, near.y), min(near.z, near.w)), max(max(far.x, far.y), max(far.z, far.w)));
}

// How much of the light a cascade says is stopped: x by things nearer than `split` metres from the
// point (along the light), y by things farther than that. Every texel within three of the point is
// compared with the surface's own plane, so a slope does not shade itself, and they are weighed by
// a kernel that widens with the distance to whatever is in the way, as the Sun's half-degree disc
// blurs a shadow. No noise and no gaps, so there is nothing to shimmer or to hide.
vec2 lightStopped(int cascade, Shaded s, float split, float footprintM)
{
    float size    = float(textureSize(shadowMap, 0).x);
    float texel   = shadow.cascades[cascade].w;
    float texelM  = texel * s.scale;
    vec2  at      = cascadeUv(cascade, s.plane) * size;
    vec2  corner  = floor(at - 0.5) + 1.0;
    vec2  step    = vec2(s.slope.x, -s.slope.y) * (texelM * s.depthPerM);  // depth per texel
    float bias    = 0.010 + 0.30 * texelM * (1.0 + 0.6 * length(s.slope));
    float depth   = s.depth - bias * s.depthPerM;
    float inverse = 1.0 / size;

    // Most of the land stands in the open and a good part of the rest in deep shade: there every
    // texel below would say the same.
    vec2  bounds = depthBounds(cascade, at, size);
    float reach  = 3.0 * (abs(step.x) + abs(step.y));
    if (depth + reach <= bounds.x)
    {
        return vec2(0.0);
    }
    if (cascade > 0 && depth - reach > bounds.y)
    {
        return vec2(0.0, 1.0);
    }

    vec4 sums  = vec4(0.0);  // blocked: near (tight, wide kernel), far (tight, wide)
    vec2 apart = vec2(0.0);  // their distances, weighted by the wide kernel
    vec2 total = vec2(0.0);  // the kernels' weights
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            vec2 middle = corner + 2.0 * vec2(x, y);
            vec4 seen   = textureGather(shadowMap, vec3(middle * inverse, float(cascade)), 0);
            vec4 ox     = middle.x - at.x + vec4(-0.5, 0.5, 0.5, -0.5);
            vec4 oy     = middle.y - at.y + vec4(0.5, 0.5, -0.5, -0.5);
            vec4 d2     = ox * ox + oy * oy;
            vec4 tight  = max(1.0 - d2 * (1.0 / 6.25), 0.0);
            tight *= tight;
            vec4 wide    = clamp((9.0 - d2) * (1.0 / 7.0), 0.0, 1.0);
            vec4 here    = depth + step.x * ox + step.y * oy;
            vec4 metres  = shadow.params.z * (here - seen) /
                          ((1.0 - shadow.params.w * here) * (1.0 - shadow.params.w * seen));
            vec4 blocked = vec4(greaterThan(here, seen));
            vec4 beyond  = blocked * smoothstep(0.75 * split, 1.25 * split, metres);
            vec4 within  = blocked - beyond;
            sums += vec4(dot(within, tight), dot(within, wide), dot(beyond, tight), dot(beyond, wide));
            apart += vec2(dot(within * metres, wide), dot(beyond * metres, wide));
            total += vec2(dot(tight, vec4(1.0)), dot(wide, vec4(1.0)));
        }
    }
    // The blur's radius in texels: the Sun's disc seen past the blocker, or the pixel's own size.
    vec2 blur  = apart / max(sums.yw, vec2(1e-4)) * (s.slant * shadow.hills.w / texelM);
    vec2 widen = clamp((max(blur, vec2(footprintM / texelM)) - 1.0) * 0.9, 0.0, 1.0);
    return mix(sums.xz / total.x, sums.yw / total.y, widen);
}

// treeShadow, looking no finer than cascade `finest`.
float shadowFrom(int finest, vec3 cameraRelative, vec3 normal, int beam)
{
    if (shadow.params.x < 0.5 || beam != int(shadow.params.y + 0.5))
    {
        return 1.0;
    }
    Shaded s       = shadedPoint(cameraRelative, normal);
    int    cascade = finest;
    float  edge    = 1.0;
    for (; cascade < SHADOW_CASCADES; ++cascade)
    {
        vec2 from = abs(cascadeUv(cascade, s.plane) - 0.5) * 2.0;
        edge      = max(from.x, from.y);
        if (edge < 0.985)
        {
            break;
        }
    }
    if (cascade >= SHADOW_CASCADES)
    {
        return 1.0;
    }
    float pixelM = 1.0 / (0.5 * frame.viewport.y *
                          length(vec3(frame.viewProjection[0][1], frame.viewProjection[1][1],
                                      frame.viewProjection[2][1])));
    float footprint = 0.7 * pixelM * length(cameraRelative);
    float hand      = smoothstep(0.86, 0.985, edge);  // over to the next cascade
    float stopped;
    if (cascade == 0)
    {
        // Close by: what stands near the point from the finest map, tall things from the next one,
        // whose texels are as wide as the blur they need.
        float split = 1.9 * shadow.cascades[0].w * s.scale / (shadow.hills.w * s.slant);
        vec2  next  = lightStopped(1, s, split, footprint);
        stopped     = next.x + next.y;
        if (stopped < 0.999)  // deep in the shade there is nothing finer to see
        {
            stopped = mix(lightStopped(0, s, split, footprint).x, next.x, hand) + next.y;
        }
    }
    else
    {
        vec2 here = lightStopped(cascade, s, 1e6, footprint);
        stopped   = here.x + here.y;
        if (hand > 0.0)
        {
            vec2 next = cascade + 1 < SHADOW_CASCADES ? lightStopped(cascade + 1, s, 1e6, footprint)
                                                      : vec2(0.0);
            stopped = mix(stopped, next.x + next.y, hand);
        }
    }
    return clamp(1.0 - stopped, 0.0, 1.0);
}

// How much of beam `beam` gets past the trees, the buildings and the rest to a point (relative to
// the camera, with its normal): 1 = fully lit. Beyond the maps, and for other beams, nothing is in
// the way.
float treeShadow(vec3 cameraRelative, vec3 normal, int beam)
{
    return shadowFrom(0, cameraRelative, normal, beam);
}

// treeShadow for the crowns of trees, and other things drawn more simply far away than near: there
// the shadow maps hold a rougher shape than the one in view, which would throw blotches on itself.
// So the point is taken from a little nearer the sun, by more the farther away it is. Crowns cover
// each other many times over and nothing on them is finer than the second map: the first is left.
float crownShadow(vec3 cameraRelative, vec3 normal, int beam)
{
    vec4  c     = shadow.lightFromCameraRelative * vec4(cameraRelative, 1.0);
    vec2  ray   = shadow.forward.w * (c.xy / c.w + vec2(shadow.right.w, shadow.up.w));
    vec3  away  = normalize(ray.x * shadow.right.xyz + ray.y * shadow.up.xyz + shadow.forward.xyz);
    float reach = mix(0.1, 1.6, smoothstep(60.0, 260.0, length(cameraRelative)));
    return shadowFrom(1, cameraRelative - reach * away, normal, beam);
}

// How much of beam `beam` gets over the hills to a point: the map holds, for every place on the
// floor, how near the axis one has to be there to stand in the light.
float hillShade(vec3 cameraRelative, int beam)
{
    if (shadow.params.x < 0.5 || beam != int(shadow.params.y + 0.5))
    {
        return 1.0;
    }
    vec3  p  = cameraRelative + frame.cameraPosition.xyz;
    vec2  uv = vec2(atan(p.y, p.x) / (2.0 * 3.14159265), (p.z - shadow.hills.x) /
                                                             (shadow.hills.y - shadow.hills.x));
    if (uv.y <= 0.0 || uv.y >= 1.0)
    {
        return 1.0;
    }
    vec2 size   = vec2(textureSize(shadowMap, 0).xy);
    vec2 at     = vec2(fract(uv.x), uv.y) * size - 0.5;
    vec2 f      = fract(at);
    vec4 r      = textureGather(shadowMap, vec3((floor(at) + 1.0) / size, float(HILL_LAYER)), 0);
    float reach = mix(mix(r.w, r.z, f.x), mix(r.x, r.y, f.x), f.y) * shadow.hills.z;
    return smoothstep(-3.5, -1.0, reach - length(p.xy));  // soft, and kind to a coarse map
}

// How far (m) along beam `beam` a hill may stand in the way of the light to a place on the floor or
// above it: terrainShadow need look no farther. The map is coarser than the ground, so the first
// steps from a place are always its own to take.
float hillReach(vec3 p, int beam)
{
    const float ANYWHERE = 1e6;
    bool        two      = beamCount() == 2;  // each has its own part of the map
    if (shadow.params.x < 0.5 || !(two || beam == int(shadow.params.y + 0.5)) || p.z < habitat.shape.y ||
        p.z > habitat.shape.z)
    {
        return ANYWHERE;
    }
    float across = 0.5 * float(textureSize(shadowMap, 0).x);
    vec2  at     = across * vec2(fract(atan(p.y, p.x) / (2.0 * PI)),
                                 (p.z - shadow.hills.x) / (shadow.hills.y - shadow.hills.x));
    if (min(at.x, at.y) < 1.0 || max(at.x, at.y) > across - 1.0)
    {
        return ANYWHERE;
    }
    vec4  r     = textureGather(shadowMap, vec3((at + vec2(two ? float(beam) * across : 0.0, across)) / (2.0 * across),
                                                float(SPARING_LAYER)), 0);
    float texel = max(PI * shadow.hills.z, shadow.hills.y - shadow.hills.x) / across;
    return max(max(max(r.x, r.y), max(r.z, r.w)) * SHADOW_MARCH, 2.0 * texel);
}
