#version 450

// The cloud deck over the valleys, and the passing shower under it, ray-marched through the
// habitat's own air at half the picture's size (cloud_composite.frag lays the result over it).
// Looking up you see the clouds' flat undersides; round the curve of the land you see them from the
// side; from the axis you look down on their tops; and through the gaps in the near deck you see
// the deck on the far side, hanging under the land overhead.
//
// The cloud field is a distance, near enough, so a ray strides through clear air and shortens its
// step as it closes on a cloud: every ray meets the same surface, whatever its neighbours do, and
// there is nothing for a dither to hide.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#include "cloud_uniforms.glsl"
#include "cloud_field.glsl"
#include "clouds.glsl"

layout(location = 0) in vec2 inNdc;

layout(set = 2, binding = 0) uniform sampler2D cloudMap;
layout(set = 2, binding = 1) uniform sampler3D cloudNoise;
layout(set = 2, binding = 2) uniform sampler3D cloudDepth;  // cloud_light.frag
layout(set = 2, binding = 3) uniform sampler2D shadeMap;    // cloud_shade.frag
layout(set = 2, binding = 4) uniform sampler2D distances;   // cloud_distance.frag

layout(location = 0) out vec4 outColor;  // rgb: the light from the clouds, a: how much they hide

const int   NEAR_STEPS = 170;  // for the first stretch of deck a ray meets
const int   FAR_STEPS  = 110;  // and for the far side's, kilometres away
const int   RAIN_STEPS = 20;
const float MAX_RANGE  = 16000.0;
const float OPAQUE     = 0.015;  // less than this getting through counts as nothing

// Where a ray from the camera meets the cylinder of radius r about the axis.
bool cylinder(vec3 origin, vec3 direction, float r, out float near, out float far)
{
    float a    = dot(direction.xy, direction.xy);
    float b    = dot(origin.xy, direction.xy);
    float c    = dot(origin.xy, origin.xy) - (r * r);
    float disc = (b * b) - (a * c);
    near       = 0.0;
    far        = 0.0;
    if (a < 1e-9 || disc <= 0.0)
    {
        return false;
    }
    float root = sqrt(disc);
    near       = (-b - root) / a;
    far        = (-b + root) / a;
    return true;
}

// ---- Light -------------------------------------------------------------------------------------

float henyeyGreenstein(float mu, float g)
{
    return (1.0 - (g * g)) / pow(1.0 + (g * g) - (2.0 * g * mu), 1.5);
}

// Cloud droplets throw most light on forward, in a peak a few degrees wide that lines a cloud's edge
// with silver when the sun is behind it.
float dropletPhase(float mu)
{
    return (0.55 * henyeyGreenstein(mu, 0.78)) + (0.18 * henyeyGreenstein(mu, 0.93)) +
           (0.27 * henyeyGreenstein(mu, -0.25));
}

// How much of a beam reaches a cloud. Where the beam comes in through one window of several it ends
// at a plane as sharp as a knife; inside a cloud the light wanders a few hundred metres across it.
float cloudAperture(vec3 p, vec3 toward, int i)
{
    if (pointImages() || hubLight())
    {
        return beamAperture(p, toward, i);
    }
    vec3  across = normalize(vec3(-p.y, p.x, 0.0)) * 0.9 * deckDepth();
    float sum    = 0.0;
    for (int k = -3; k <= 3; ++k)
    {
        sum += beamAperture(p + (across * (float(k) / 3.0)), toward, i) * float(4 - abs(k));
    }
    return sum / 16.0;
}

// What lights a stretch of cloud, worked out once, where the ray meets it: it hardly changes along
// the part that can be seen.
struct CloudSun
{
    vec3  light[2];
    vec3  toward[2];
    float phase[2];
    vec3  above;  // ambient light from the far side of the habitat, and from the land below
    vec3  below;
};

CloudSun cloudSun(vec3 p, vec3 view)
{
    CloudSun sun;
    sun.light[0]  = vec3(0.0);
    sun.light[1]  = vec3(0.0);
    sun.toward[0] = localUp(p);
    sun.toward[1] = localUp(p);
    float best    = 0.0;
    for (int i = 0; i < beamCount(); ++i)
    {
        vec3  toward = beamDirection(p, i);
        float power  = habitat.beams[i].w * cloudAperture(p, toward, i);
        if (power <= 0.0)
        {
            continue;
        }
        vec3 through = exp(-extinction() * densityPath(p, p + toward * beamPathLength(p, toward), 4));
        vec3 light   = habitat.sunColor.rgb / sqrt(habitat.sunColor.w) * through * power;
        int  slot    = pointImages() ? min(i, 1) : 0;
        if (pointImages())
        {
            sun.light[slot]  = light;
            sun.toward[slot] = toward;
        }
        else
        {
            sun.light[0] += light;
            if (power > best)
            {
                best          = power;
                sun.toward[0] = toward;
            }
        }
    }
    // After sunset the ends still glow: the last of it is warm and comes in level, along the axis,
    // the way the light volume was worked out for.
    float dusk = afterglow();
    if (dusk > 0.0 && !hubLight())
    {
        // (Windows along the hull glow overhead: from across the axis, where the sun was.)
        sun.light[0] += dusk * vec3(0.150, 0.078, 0.062);
        sun.toward[0] = beamDirection(p, pointImages() ? 0 : windowAt(-p));
    }
    sun.phase[0] = dropletPhase(dot(view, sun.toward[0]));
    sun.phase[1] = dropletPhase(dot(view, sun.toward[1]));
    vec3 up      = localUp(p);
    // What comes from the far side has crossed kilometres of air, which leaves it bluer. From under
    // a cloud one sees the land in its shade and, further round, the glass and the air: cooler than
    // the sunlit ground right below would be. At dusk all of it is blue already.
    sun.above = ambientLight(p, up) * mix(vec3(0.80, 0.93, 1.16), vec3(1.05, 1.00, 0.86), dusk);
    sun.below = ambientLight(p, -up) * mix(vec3(0.82, 0.93, 1.28), vec3(1.10, 1.00, 0.84), dusk);
    // By night the lamps of the towns below are most of what there is.
    float night = 1.0 - smoothstep(0.0, 0.12, habitat.atmosphere.w + dusk);
    sun.above *= mix(1.0, 0.55, night);
    sun.below *= mix(vec3(1.0), vec3(1.15, 0.90, 0.62), night);
    return sun;
}

// Light scattered toward the eye by cloud at a point, per unit of light it takes out. `depth` is
// the cloud between here and the sun, `inside` how deep in the cloud this is (m), `lump` whether on
// the crown of a bulge or in a crease.
vec3 cloudGlow(CloudSun sun, vec2 depth, float inside, float height, float lump)
{
    // One scattering keeps the light's direction and dies out quickly; light scattered many times
    // over leaks through far more slowly, and is what makes a cloud white.
    float bulge = mix(0.52, 1.06, smoothstep(0.25, 0.85, lump));
    float many  = 1.0 - (0.62 * exp(-max(inside, 0.0) / (26.0 * deckScale())));
    vec3  light = vec3(0.0);
    for (int i = 0; i < 2; ++i)
    {
        float once = 0.25 * sun.phase[i] * exp(-depth[i]);
        float soft = 0.20 * mix(1.0, sun.phase[i], 0.35) * exp(-0.35 * depth[i]);
        float deep = 0.80 * many * bulge *
                     ((0.74 * exp(-0.20 * depth[i])) + (0.26 / (1.0 + (0.25 * depth[i]))));
        light += sun.light[i] * (once + soft + deep);
    }
    // The land below and the far side above light it from everywhere else, less so in the creases.
    float open = mix(0.45, 1.0, exp(-max(inside, 0.0) / (60.0 * deckScale()))) * bulge;
    return light + (mix(sun.below * 0.95, sun.above * 0.62, smoothstep(0.0, 0.8, height)) * open);
}

// ---- The march ---------------------------------------------------------------------------------

struct March
{
    vec3  light;     // gathered so far
    float through;   // how much still gets past
    float meanT;     // where the cloud is, weighted by what it hides
    float weight;
};

void marchDeck(inout March march, vec3 eye, vec3 view, float from, float to, int budget,
               float pixelAngle)
{
    float    scale  = deckScale();
    float    texelM = 2.0 * PI * habitat.cloud.y / float(textureSize(cloudMap, 0).x);
    float    cubeM  = 1.6 * deckDepth() / float(textureSize(cloudNoise, 0).x);
    CloudSun sun;
    bool     lit    = false;  // whether that has been worked out
    float    t      = from;
    float    before = 0.0;   // density at the last step
    float    stride = 0.0;   // and how long that step was
    for (int i = 0; i < budget && t < to; ++i)
    {
        vec3 p = eye + (view * t);
        if (sphericalHull() && dot(p, p) > (habitat.light.w - 5.0) * (habitat.light.w - 5.0))
        {
            break;  // out through a sphere's wall (or its glass): no cloud beyond it
        }
        float footprint = max(t * pixelAngle, 0.2);
        // A ray that slides along between the clouds takes longer steps as its budget goes: a hole
        // with a ragged edge is left where one runs out.
        float hurry     = 1.0 + (3.0 * smoothstep(0.35, 1.0, float(i) / float(budget)));
        float finest    = max(7.0 * scale, 1.8 * footprint) * hurry;
        float height    = deckHeight(p);
        CloudColumn column = cloudColumn(cloudMap, p, log2(max(footprint / texelM, 1.0)));
        float body    = cloudBody(column, height);
        float outside = -body - lumpReach();
        if (outside > 0.0)
        {
            // Clear air for at least this far (the field rises about a metre per metre).
            before = 0.0;
            stride = clamp(0.8 * outside / bodySlope(column, height), finest * 0.7, 320.0 * scale);
            t += stride;
            continue;
        }
        vec3  at   = lumpCoords(column.uv, height);
        // The mip that suits the biggest bulges; the smaller ones add theirs. Detail finer than the
        // steps along the ray would come out as grain.
        float lod  = log2(max(footprint, 0.35 * finest) / cubeM);
        float lump;
        float fray;
        float inside = cloudLumps(cloudNoise, at, body, height, max(lod, 0.0), lump, fray);
        if (inside < -(KNOB_M + FINE_M) * scale)
        {
            before = 0.0;
            stride = max(finest * 0.7, 0.35 * (-inside - ((KNOB_M + FINE_M) * scale)));
            t += stride;
            continue;
        }
        // The smaller bulges, while they are big enough to see.
        float knobs = textureLod(cloudNoise, at * 4.0, max(lod + 2.0, 0.0)).r;
        inside += scale * KNOB_M * mix(1.0, 0.65, fray) * ((knobs * 1.9) - 1.1);
        lump = (0.62 * lump) + (0.38 * knobs);
        if (footprint < 2.5 * scale)
        {
            float fine = textureLod(cloudNoise, at * 15.0, max(lod + 3.9, 0.0)).r;
            float near = 1.0 - smoothstep(1.2, 2.5, footprint / scale);
            inside += near * scale * FINE_M * ((fine * 1.9) - 1.1);
            lump = mix(lump, fine, 0.22 * near);
        }
        if (fray > 0.05)
        {
            float rags = textureLod(cloudNoise, (at * vec3(5.0, 5.0, 3.0)) + 0.37,
                                    max(lod + 2.3, 0.0)).g;
            inside -= scale * RAGS_M * fray * (1.0 - smoothstep(0.25, 0.8, rags));
        }
        float density = cloudDensity(inside, height, cloudBase(column, lump), fray);
        if (density <= 0.0 && before <= 0.0)
        {
            stride = max(finest * 0.6, -0.35 * inside);
            t += stride;
            continue;
        }
        if (before <= 0.0 && stride > finest * 1.3)
        {
            // A long stride ended inside: go back for the edge, or it would show as a hard sliver.
            stride *= 0.5;
            t -= stride;
            continue;
        }
        if (!lit)
        {
            sun = cloudSun(p, view);
            lit = true;
        }
        // The light over the step just taken: half way between its two ends.
        float mean  = 0.5 * (density + before);
        float taken = 1.0 - exp(-cloudExtinction() * (1.0 + (0.6 * column.rain)) * mean *
                                max(stride, finest * 0.5));
        // Looked up a little to one side or the other, as the bulges have it: straight across, the
        // volume's own grid shows from close by.
        vec2  aside = (vec2(knobs, lump) - 0.5) * 2.6 / vec2(textureSize(cloudDepth, 0).xy);
        vec2  depth = textureLod(cloudDepth, vec3(column.uv + aside, clamp(height, 0.02, 0.98)), 0.0).rg;
        // The volume is too coarse for the bulges to shade each other: one look toward the sun.
        float reach = 24.0 * scale;
        vec3  q     = p + (sun.toward[0] * reach);
        float tall  = deckHeight(q);
        CloudColumn next = cloudColumn(cloudMap, q, 1.0);
        float ahead;
        float loose;
        float toSun = cloudLumps(cloudNoise, lumpCoords(next.uv, tall), cloudBody(next, tall), tall,
                                 max(lod + 0.5, 0.0), ahead, loose);
        depth.r += cloudExtinction() * reach * 0.8 *
                   clamp((toSun + (scale * KNOB_M * 0.3)) / (30.0 * scale), 0.0, 1.0);
        march.light += march.through * taken * cloudGlow(sun, depth, inside, height, lump);
        march.meanT += march.through * taken * t;
        march.weight += march.through * taken;
        march.through *= 1.0 - taken;
        if (march.through < OPAQUE)
        {
            break;
        }
        before = density;
        // Longer steps deeper in, where one part of a cloud looks like the next.
        stride = finest * (1.0 + (1.6 * (1.0 - march.through)));
        t += stride;
    }
}

// ---- The shower --------------------------------------------------------------------------------

// Rain falling past the side of the shower: shafts of it, leaning the way falling things do here
// (antispinward: the ground runs away from under them).
void marchRain(inout March march, vec3 eye, vec3 view, float limit)
{
    float reach = clouds.shower.z;
    if (reach <= 1.0)
    {
        return;
    }
    // A ball round the whole of it, to leave out the rays that miss.
    float along  = habitat.strips.w - habitat.strips.z;
    float angle  = clouds.shower.x + habitat.season.w;
    float middle = 0.5 * (habitat.cloud.y + habitat.shape.x);
    vec3  centre = vec3(middle * cos(angle), middle * sin(angle),
                        habitat.strips.z + mod(clouds.shower.y + habitat.weather.w - habitat.strips.z, along));
    float fallM  = habitat.shape.x - habitat.cloud.y;
    float ball   = length(vec2(1.35 * reach + (rainLean() * fallM), 0.55 * fallM));
    vec3  to     = eye - centre;
    float b      = dot(to, view);
    float disc   = (b * b) - dot(to, to) + (ball * ball);
    if (disc <= 0.0)
    {
        return;
    }
    float from = max(-b - sqrt(disc), 0.0);
    float till = min(-b + sqrt(disc), limit);
    if (till <= from)
    {
        return;
    }
    vec3  light = vec3(0.0);
    int   beam      = pointImages() || hubLight() ? 0 : windowAt(-centre);
    vec3  towardSun = beamDirection(centre, beam);
    float mu        = dot(view, towardSun);
    // Drops are far bigger than cloud droplets: a sharper peak forward, and the bow round the point
    // opposite the sun, red outermost.
    vec3  away  = vec3(-mu);
    vec3  bow   = exp(-pow((acos(clamp(-mu, -1.0, 1.0)) - radians(vec3(42.2, 41.4, 40.6))) /
                              radians(vec3(0.55)), vec3(2.0)));
    vec3  sun   = habitat.sunColor.rgb / habitat.sunColor.w * habitat.beams[beam].w *
                 (vec3(0.10 + (0.10 * henyeyGreenstein(mu, 0.8))) + (0.16 * bow));
    vec3  sky   = ambientLight(centre, localUp(centre)) * 0.62;
    float step  = (till - from) / float(RAIN_STEPS);
    for (int i = 0; i < RAIN_STEPS; ++i)
    {
        float t      = from + (step * (float(i) + 0.5));
        vec3  p      = eye + (view * t);
        float radius = length(p.xy);
        float below  = (radius - habitat.cloud.y) / fallM;  // 0 at the cloud, 1 at the ground
        if (below <= -0.05 || below >= 1.05)
        {
            continue;
        }
        // Where these drops left the cloud.
        vec2  uv   = cloudUv(p);
        uv.x += rainLean() * max(below, 0.0) * fallM / (2.0 * PI * radius);
        float edge = showerDistance(uv, radius);
        if (edge >= 1.1)
        {
            continue;
        }
        vec2  drift  = vec2(uv.x * habitat.deck.y, uv.y * habitat.deck.z);
        float shafts = textureLod(cloudNoise, vec3(drift * 1.0, 0.31 + (0.04 * below)), 0.0).g;
        float dense  = (1.0 - smoothstep(0.15, 1.1, edge + (0.7 * (shafts - 0.5)))) *
                      smoothstep(-0.05, 0.10, below) * mix(1.0, 0.72, below);
        float taken  = 1.0 - exp(-1.9e-3 * dense * step);
        float lit    = cloudShade(shadeMap, p, towardSun);
        light += march.through * taken * ((sun * lit) + sky);
        march.meanT += march.through * taken * t;
        march.weight += march.through * taken;
        march.through *= 1.0 - taken;
    }
    march.light += light;
}

void main()
{
    vec4  far   = frame.inverseViewProjection * vec4(inNdc, 1.0, 1.0);
    vec3  view  = normalize(far.xyz / far.w);
    vec3  eye   = frame.cameraPosition.xyz;
    float solid = texelFetch(distances, ivec2(gl_FragCoord.xy), 0).r;
    float angle = max(length(fwidth(view)) * 0.7, 1e-7);
    March march = March(vec3(0.0), 1.0, 0.0, 0.0);

    // Nothing beyond the ends of the habitat.
    float limit = min(solid, MAX_RANGE);
    if (abs(view.z) > 1e-6)
    {
        limit = min(limit, ((view.z > 0.0 ? habitat.strips.w : habitat.strips.z) - eye.z) / view.z);
    }

    // The shell between the deck's base and top, in up to two stretches along the ray: the near
    // side of the habitat and, beyond the axis, the far side.
    float lowest  = habitat.cloud.y + (clouds.shower.z > 1.0 ? 0.10 * deckDepth() : 0.0);
    float baseNear;
    float baseFar;
    bool  deck    = habitat.cloud.z > 0.001 && cylinder(eye, view, lowest, baseNear, baseFar) &&
                 baseFar > 0.0;
    float topNear = 0.0;
    float topFar  = 0.0;
    bool  through = deck && cylinder(eye, view, habitat.cloud.x, topNear, topFar) && topFar > 0.0;
    // Under the deck the rain comes first; from above it, last.
    bool  under   = length(eye.xy) > habitat.cloud.y;
    if (under)
    {
        marchRain(march, eye, view, limit);
    }
    if (deck)
    {
        float nearEnd = min(through ? topNear : baseFar, limit);
        if (nearEnd > max(baseNear, 0.0))
        {
            marchDeck(march, eye, view, max(baseNear, 0.0), nearEnd, NEAR_STEPS, angle);
        }
        if (through && march.through > OPAQUE && topFar < limit)
        {
            marchDeck(march, eye, view, max(topFar, 0.0), min(baseFar, limit),
                      topNear <= 0.0 ? NEAR_STEPS : FAR_STEPS, angle);
        }
    }
    if (!under)
    {
        marchRain(march, eye, view, limit);
    }

    // Stopping early leaves a little to see through, which a bright edge behind would show up in.
    march.light /= 1.0 - OPAQUE;
    float hidden = min((1.0 - march.through) / (1.0 - OPAQUE), 1.0);
    if (hidden < 0.002 || march.weight <= 0.0)
    {
        outColor = vec4(0.0);
        return;
    }
    // Seen through the habitat's air, like everything else.
    Haze haze = aerialPerspective(eye, eye + (view * (march.meanT / march.weight)));
    outColor  = vec4((march.light * haze.transmittance) + (haze.inscatter * hidden), hidden);
}
