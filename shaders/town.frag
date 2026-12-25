#version 450

// The drawn worlds' towns and farms. The mesh (town_mesh.cpp) carries only plain walls and roofs;
// everything on them is found here: windows set back in their openings, with frames, sills and
// shutters; doors; plaster that has seen some weather; courses of tiles. All of it is averaged over
// the pixel (a box filter over the pattern, exact at any distance), so a house keeps its colour and
// does not sparkle as it recedes. At night people put their lights on, at different times and in
// different colours, and some are not at home.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#include "landscape.glsl"
#include "noise.glsl"
#include "terrain_colors.glsl"
#include "paving.glsl"
#define SHADOW_UNIFORM 3
#define SHADOW_SAMPLER 3
#include "shadow.glsl"
#include "clouds.glsl"
#include "lit.glsl"

layout(location = 0) in vec3 inNormal;
layout(location = 1) in vec2 inUv;
layout(location = 2) flat in uint inMaterial;
layout(location = 3) in vec3 inCameraRelative;

layout(set = 2, binding = 0) uniform sampler2D heightMap;
layout(set = 2, binding = 1) uniform sampler2D profileMap;
layout(set = 2, binding = 2) uniform sampler2D arcMap;
layout(set = 2, binding = 4) uniform sampler2D cloudMap;

// Must match StarshipSimulator::FacadeRecord.
struct Wall
{
    vec4 size;     // width, height to the eaves, storey height, gable pitch (0: none)
    vec4 bays;     // count, spacing, middle of the first, half a window's width
    vec4 seed;     // random, boarded from, plinth height, roof overhang
    vec4 ground;   // at its left and right ends, bay with the door (-1: none), flags
    vec4 wall;     // rgb, window height
    vec4 shutter;  // rgb (black: none), sill height
    vec4 timber;   // rgb, storeys
    vec4 trim;     // rgb, where a half hip cuts the gable off
};
layout(std430, set = 2, binding = 5) readonly buffer Facades { Wall facades[]; };

layout(location = 0) out vec4 outColor;

// Must match StarshipSimulator::town_material.
const uint FACADE = 0u, ROOF = 1u, PAINT = 2u, MASONRY = 3u;
const uint TILE = 0u, SLATE = 1u, SHINGLE = 2u;
const uint PLAIN = 0u, BOARDS = 1u, FOLIAGE = 2u, STRIPES = 3u, LOG_ENDS = 4u, CLOTH = 5u,
           WATER = 6u, LAMP = 7u, WINDOW = 8u, LOUVRES = 9u, FLOWERS = 10u, FRETWORK = 11u;
const uint RUBBLE = 0u, COPING = 1u, COBBLES = 2u, FLAGSTONES = 3u, STEPS = 4u;
// Must match StarshipSimulator::facade_flag.
const uint SURROUNDS = 1u, SHOP = 2u, CHURCH = 4u, TOWER = 8u, BARN = 16u, FLOWER_BOXES = 32u,
           STONE_BASE = 64u, ARCADE = 128u, BOATHOUSE = 256u;

const vec3 RUBBLE_STONE = vec3(0.205, 0.190, 0.162);
const vec3 MOSS         = vec3(0.050, 0.068, 0.018);

struct Surface
{
    vec3  albedo;
    vec3  normal;    // as the light finds it
    vec3  emission;  // a lamp's or a lit window's
    float gloss;     // 0 dull .. 1 like glass
    float ambient;   // how much of the sky's light reaches it
    float sun;       // and of the sun's
};

// ---- Averages over the pixel ---------------------------------------------------------------------

// The share of [x - w/2, x + w/2] inside [a, b].
float within(float x, float a, float b, float w)
{
    return clamp((min(x + 0.5 * w, b) - max(x - 0.5 * w, a)) / w, 0.0, 1.0);
}

float inRect(vec2 p, vec2 low, vec2 high, vec2 w)
{
    return within(p.x, low.x, high.x, w.x) * within(p.y, low.y, high.y, w.y);
}

// The same for a row of `count` bars [-half, half] about first, first + period, ...
float barsUpTo(float x, float half_, float period, float count)
{
    float n = clamp(floor(x / period + 0.5), 0.0, count);
    // Whole bars passed, and the part of this one.
    return n * 2.0 * half_ + (n < count ? clamp(x - n * period + half_, 0.0, 2.0 * half_) : 0.0);
}
float bars(float x, float first, float half_, float period, float count, float w)
{
    return clamp((barsUpTo(x - first + 0.5 * w, half_, period, count) -
                  barsUpTo(x - first - 0.5 * w, half_, period, count)) / w, 0.0, 1.0);
}

// A pattern that repeats every `period` for `part` of it, for ever: 0..1, average over w.
float stripesUpTo(float x, float period, float part)
{
    float n = floor(x / period);
    return n * part * period + min(x - n * period, part * period);
}
float stripes(float x, float period, float part, float w)
{
    return clamp((stripesUpTo(x + 0.5 * w, period, part) - stripesUpTo(x - 0.5 * w, period, part)) / w, 0.0, 1.0);
}

// How well something `size` across can be seen when a pixel covers w: 1 near by, 0 far off.
float seen(float w, float size) { return 1.0 - smoothstep(0.35 * size, 1.1 * size, w); }

vec3 unpackColour(uint material)
{
    vec3 root = vec3((material >> 4u) & 31u, (material >> 9u) & 31u, (material >> 14u) & 31u) / 31.0;
    return root * root;
}

// ---- Light ----------------------------------------------------------------------------------------

// What a smooth surface mirrors: the far side overhead, or the ground.
vec3 surroundings(vec3 p, vec3 direction)
{
    float upness = dot(direction, localUp(p));
    return mix(habitat.ambientDown.rgb * 0.7, habitat.ambientUp.rgb, smoothstep(-0.12, 0.25, upness)) +
           vec3(0.0006, 0.0007, 0.0009);
}

float fresnel(float base, float cosine) { return base + (1.0 - base) * pow(clamp(1.0 - cosine, 0.0, 1.0), 5.0); }

// A gloss of water or glass over a surface: the sun in it and the sky in it (GGX).
vec3 shine(vec3 p, vec3 n, vec3 view, float gloss, vec3 sunVisible, float skyVisible)
{
    if (gloss <= 0.001)
    {
        return vec3(0.0);
    }
    float rough = mix(0.62, 0.10, gloss);
    float a2    = rough * rough * rough * rough;
    float nv    = clamp(dot(n, view), 0.02, 1.0);
    vec3  sum   = surroundings(p, reflect(-view, n)) * fresnel(0.03, nv) * skyVisible * mix(0.35, 1.0, gloss);
    for (int i = 0; i < beamCount(); ++i)
    {
        vec3  toward = beamDirection(p, i);
        float nl     = dot(n, toward);
        if (nl <= 0.0)
        {
            continue;
        }
        vec3  middle = normalize(toward + view);
        float nh     = clamp(dot(n, middle), 0.0, 1.0);
        float d      = nh * nh * (a2 - 1.0) + 1.0;
        float spread = min(a2 / (4.0 * d * d), 60.0);  // the lobe over pi, like the light
        float mask   = 1.0 / mix(4.0 * nl * nv + 0.02, 1.0, 0.35);
        sum += beamLight(p, toward, i) * sunVisible *
               (spread * mask * nl * fresnel(0.03, clamp(dot(middle, view), 0.0, 1.0)));
    }
    return sum * smoothstep(0.0, 0.25, gloss);
}

// A colour for the light of one window or another: mostly the warm white of old lamps, some
// candle-yellow, some cooler, now and then the blue of a screen.
vec3 lampColour(float pick)
{
    if (pick > 0.965)
    {
        return vec3(0.42, 0.62, 1.0);
    }
    return mix(vec3(1.0, 0.56, 0.23), vec3(1.0, 0.80, 0.56), pick * pick);
}

// While there is still light in the air a lamp has to be stronger to be seen than it does when the
// eye has opened to the night.
float againstDusk() { return mix(1.0, 3.4, afterglow()); }

// Whether the window numbered `which` of a wall is lit now, and how brightly: a third never are.
vec3 windowLight(vec2 which, float seed)
{
    float who  = hash12(which + seed * 71.3);
    float when = hash12(which * 1.7 + seed * 33.1 + 5.0);
    float on   = lightsOn();
    if (who < 0.36 || on <= 0.0)
    {
        return vec3(0.0);
    }
    float now    = smoothstep(when * 0.86, when * 0.86 + 0.07, on);
    float bright = mix(0.25, 1.0, hash12(which * 2.3 + seed * 17.0));
    return lampColour(hash12(which + seed * 5.7 + 2.0)) * (0.075 * bright * now * againstDusk());
}
// Their average, for walls too far off to tell one window from the next.
vec3 meanWindowLight() { return vec3(1.0, 0.60, 0.28) * (0.075 * 0.40 * againstDusk() * smoothstep(0.0, 0.95, lightsOn())); }

// ---- Walls ----------------------------------------------------------------------------------------

struct Pane
{
    vec2  at;     // metres from the middle of its foot
    vec2  half_;  // half its width, and its height
    vec2  which;  // bay and storey
    float arch;   // round-headed: how far the curve rises
};

vec3 plaster(Wall w, vec2 uv, float footprint, float above, float underEave)
{
    // Uneven trowelling and old repairs, then what the weather has done: streaks down from the
    // eaves, and damp standing in the foot of the wall.
    float seed   = w.seed.x * 91.0;
    float broad  = valueNoise(uv / 2.7 + seed);
    float fine   = mix(0.5, valueNoise(uv / 0.21 + seed), seen(footprint, 0.2));
    vec3  colour = w.wall.rgb * (0.90 + 0.13 * broad + 0.05 * fine);
    float patch_ = smoothstep(0.70, 0.76, valueNoise(uv / vec2(1.9, 1.3) + seed * 1.7)) * seen(footprint, 0.6);
    colour       = mix(colour, w.wall.rgb * 1.06, 0.45 * patch_);
    float streak = valueNoise(vec2(uv.x / 0.33 + seed, uv.y / 5.0)) * valueNoise(vec2(uv.x / 1.7, seed));
    float runs   = smoothstep(0.32, 0.62, streak) * mix(0.35, 1.0, seen(footprint, 0.4));
    colour *= 1.0 - 0.24 * runs * smoothstep(0.0, 1.5, underEave);
    // Rain drives against it below the shelter of the roof.
    float driven = habitat.weather.z * smoothstep(0.4, 2.8, underEave - w.seed.w) * (0.55 + 0.45 * broad);
    colour *= 1.0 - 0.15 * driven;
    float damp   = 1.0 - smoothstep(0.10, 0.75 + 0.7 * valueNoise(vec2(uv.x / 0.8 + seed, 3.0)), above);
    colour       = mix(colour, colour * vec3(0.56, 0.55, 0.52), damp * (0.35 + 0.55 * habitat.weather.z));
    float algae  = damp * smoothstep(0.45, 0.8, valueNoise(uv / vec2(0.9, 0.4) + seed));
    return mix(colour, colour * vec3(0.72, 0.80, 0.56), 0.6 * algae);
}

// Upright boards, silvered where the weather gets at them.
vec3 boarding(vec3 timber, vec2 uv, float seed, vec2 w, out float gap)
{
    const float PLANK = 0.19;
    float plank = floor(uv.x / PLANK);
    float near  = seen(w.x, PLANK);
    float tone  = mix(0.5, hash12(vec2(plank, floor(seed * 77.0))), near);
    float grain = mix(0.5, valueNoise(vec2(uv.x / 0.022, uv.y / 0.9 + tone * 9.0)), seen(w.x, 0.03));
    gap         = stripes(uv.x, PLANK, 0.085, w.x);
    vec3 colour = timber * (0.72 + 0.42 * tone + 0.22 * grain);
    colour      = mix(colour, vec3(dot(colour, vec3(0.33))) * vec3(1.25, 1.18, 1.08), 0.35 * valueNoise(uv / vec2(1.1, 2.4) + seed * 13.0));
    return colour * (1.0 - 0.72 * gap);
}

// Rubble walling: stones of all sizes in rough courses, the mortar standing back. Returns the
// colour, and in w how high the stone stands out at this point.
vec4 rubble(vec3 stone, vec2 uv, float seed, float footprint)
{
    float near = seen(footprint, 0.30);
    // Courses that wander, stones of different lengths, every third course a deep one.
    vec2  q     = uv + 0.05 * vec2(valueNoise(uv / 0.31), valueNoise(uv / 0.27 + 9.0));
    float band  = floor(q.y / 0.78);
    float y     = fract(q.y / 0.78);
    float cut1  = 0.30 + 0.10 * hash12(vec2(band, 3.0 + seed));
    float cut2  = 0.68 + 0.08 * hash12(vec2(band, 7.0 + seed));
    float row   = y < cut1 ? 0.0 : (y < cut2 ? 1.0 : 2.0);
    float low   = row < 0.5 ? 0.0 : (row < 1.5 ? cut1 : cut2);
    float high  = row < 0.5 ? cut1 : (row < 1.5 ? cut2 : 1.0);
    float course = band * 3.0 + row;
    float length_ = 0.40 + 0.34 * hash12(vec2(course, 11.0 + seed));
    float x     = q.x / length_ + hash12(vec2(course, 5.0)) * 7.0;
    float cell  = floor(x);
    float split = 0.5 + 0.36 * (hash12(vec2(cell, course)) - 0.5);
    float left  = fract(x) < split ? 0.0 : split;
    float right = fract(x) < split ? split : 1.0;
    vec2  id    = vec2(cell * 2.0 + step(split, fract(x)), course);
    vec2  edge  = vec2(min(fract(x) - left, right - fract(x)) * length_, min(y - low, high - y) * 0.78);
    float body  = smoothstep(0.004, 0.026, min(edge.x, edge.y) - 0.012 * valueNoise(uv / 0.04));
    float tone  = hash12(id + seed);
    float warm  = hash12(id * 1.3 + 4.0);
    vec3  one   = stone * (0.66 + 0.72 * tone) * mix(vec3(0.92, 0.97, 1.05), vec3(1.10, 1.0, 0.86), warm);
    one *= 0.76 + 0.26 * valueNoise(uv / 0.09 + tone * 30.0) + 0.22 * mix(0.5, valueNoise(uv / 0.017), seen(footprint, 0.03));
    vec3  joint = stone * 0.58;
    float broad = 0.86 + 0.28 * valueNoise(uv / 1.9 + seed);
    return vec4(mix(stone * 0.92, mix(joint, one, body), near) * broad, mix(0.75, body, near));
}

// The glass, its bars and what one makes out behind it, set back in the wall. `through` is the view
// ray in the wall's own frame (along, up, out).
void addPane(inout Surface s, Wall w, Pane pane, float cover, vec2 px, vec3 through, vec3 p, vec3 view,
             vec3 along, bool leaded)
{
    float close  = seen(max(px.x, px.y), 0.30);
    vec2  half_  = pane.half_;
    // The opening is a hand's breadth or two deep: the pane shifts behind its edges as one moves.
    const float DEEP = 0.17;
    vec2  shift  = -through.xy / max(through.z, 0.2) * DEEP * close;
    vec2  q      = pane.at + shift;
    float top    = half_.y - pane.arch * (1.0 - sqrt(max(1.0 - pow(min(abs(q.x) / half_.x, 1.0), 2.0), 0.0)));
    float inside = within(q.x, -half_.x, half_.x, px.x) * within(q.y, 0.0, top, px.y);
    vec3  reveal = w.trim.rgb * mix(0.52, 0.75, step(q.y, 0.0));  // the sill is what one sees below
    vec3  frame_ = hash12(vec2(w.seed.x * 57.0, 2.0)) < 0.68 ? vec3(0.50, 0.485, 0.45) : w.timber.rgb * 1.6;
    if (leaded)
    {
        frame_ = vec3(0.035);
    }
    const float WOOD = 0.055;
    float glassX = within(q.x, -half_.x + WOOD, half_.x - WOOD, px.x);
    float glassY = within(q.y, WOOD, top - WOOD, px.y);
    float middle = within(q.x, -0.035, 0.035, px.x);
    float cross_ = within(q.y, half_.y * 0.66 - 0.022, half_.y * 0.66 + 0.022, px.y);
    float barred = leaded ? max(stripes(q.x, 0.17, 0.08, px.x), stripes(q.y, 0.24, 0.07, px.y)) * 0.8
                          : max(half_.x > 0.42 ? middle : 0.0, half_.y > 0.9 ? cross_ : 0.0);
    float glass  = glassX * glassY * (1.0 - barred);
    glass        = mix(cover > 0.0 ? 0.70 : 0.0, glass, close);
    float opened = mix(1.0, inside, close);

    // The room: dark, with a curtain to one side or both, and the shade of the lintel above.
    float seedOf  = hash12(pane.which * 3.1 + w.seed.x * 19.0);
    float curtain = seedOf < 0.62 ? smoothstep(0.50 * half_.x, 0.62 * half_.x, abs(q.x)) : step(q.y, 0.42 * half_.y) * step(0.9, seedOf);
    vec3  linen   = vec3(0.20, 0.19, 0.165) * (0.75 + 0.25 * sin(q.x * 75.0));
    vec3  room    = mix(vec3(0.012, 0.012, 0.013), linen, leaded ? 0.0 : mix(0.22, curtain, close));
    room *= mix(1.0, smoothstep(0.02, 0.45, half_.y - q.y), 0.7 * close);
    vec3  lit     = mix(meanWindowLight(), windowLight(pane.which, w.seed.x), seen(max(px.x * 0.4, px.y * 0.4), 1.0));
    lit *= mix(1.0, (0.55 + 0.45 * smoothstep(0.0, half_.y, q.y)) * mix(1.0, 0.75, curtain), close);
    if (leaded)
    {
        lit *= 0.5;
    }

    vec3  albedo = mix(reveal, mix(frame_, room, glass), opened);
    s.albedo     = mix(s.albedo, albedo, cover);
    s.ambient    = mix(s.ambient, mix(0.55, 0.8, opened), cover * close);
    s.sun        = mix(s.sun, mix(0.35, 0.8, opened), cover * close);
    // Old panes are not quite flat, each leans its own way.
    vec2  lean   = (vec2(hash12(pane.which + 3.0 + w.seed.x), hash12(pane.which * 2.0 + 8.0 + w.seed.x)) - 0.5) * 0.05;
    vec3  n      = normalize(s.normal + along * lean.x + localUp(p) * lean.y);
    float mirror = fresnel(0.045, clamp(dot(n, view), 0.0, 1.0));
    vec3  sky    = surroundings(p, reflect(-view, n));
    float part   = cover * opened * glass;
    s.emission += part * (sky * mirror * 1.6 + lit * (1.0 - mirror));
    s.gloss = mix(s.gloss, 0.92, part);
}

Surface wall(Wall w, vec3 p, vec3 n, vec3 view)
{
    vec2  uv     = inUv;  // metres from the wall's left end, and above the ground floor
    vec2  px     = max(fwidth(uv), vec2(1e-4));
    float foot   = max(px.x, px.y);
    vec3  up     = localUp(p);
    vec3  along  = normalize(cross(up, n));
    vec3  through = vec3(dot(view, along), dot(view, up), max(dot(view, n), 0.0));
    uint  flags  = uint(w.ground.w + 0.5);
    float seed   = w.seed.x;
    float storeyH = w.size.z;
    float width  = w.size.x;
    float ground = mix(w.ground.x, w.ground.y, clamp(uv.x / width, 0.0, 1.0));
    float above  = uv.y - ground;
    // The roof's edge over this point: level along the eaves, sloping up a gable.
    float half_  = 0.5 * width;
    float edge   = w.size.y + (w.size.w > 0.0 ? (half_ - abs(uv.x - half_)) * w.size.w : 0.0);
    edge         = min(edge, w.trim.w);
    float below  = edge - uv.y;

    Surface s = Surface(vec3(0.0), n, vec3(0.0), 0.0, 1.0, 1.0);

    // Plaster, boards above it, and the stone it stands on.
    vec3  render  = plaster(w, uv, foot, above, below);
    float boarded = within(uv.y, w.seed.y, 1e4, px.y);
    if (boarded > 0.0)
    {
        float gap;
        vec3  planks = boarding(w.timber.rgb, uv, seed, px, gap);
        // The boards stand out over the plaster, and throw a line of shade on it.
        planks *= 1.0 - 0.5 * within(uv.y, w.seed.y, w.seed.y + 0.07, px.y);
        render *= 1.0 - 0.45 * within(uv.y, w.seed.y - 0.10, w.seed.y, px.y);
        render  = mix(render, planks, boarded);
        s.gloss = 0.10 * boarded;
    }
    float plinthTop = (flags & STONE_BASE) != 0u ? max(w.seed.z - 0.35, 0.05) : ground + w.seed.z;
    if (w.seed.z <= 0.0)
    {
        plinthTop = -1e4;
    }
    float stone = within(uv.y, -1e4, plinthTop, px.y);
    if (stone > 0.0)
    {
        vec4  masonry_ = rubble(RUBBLE_STONE, uv + vec2(seed * 40.0, 0.0), 1.0, foot);
        float damp     = (1.0 - smoothstep(0.0, 1.6, above)) * (0.4 + 0.6 * habitat.weather.z);
        masonry_.rgb *= mix(1.0, 0.62, damp) * mix(1.0, 0.86, habitat.weather.z);
        masonry_.rgb = mix(masonry_.rgb, MOSS, 0.5 * damp * smoothstep(0.5, 0.8, valueNoise(uv / 0.6 + seed * 9.0)));
        render      = mix(render, masonry_.rgb, stone);
        s.ambient   = mix(1.0, 0.78 + 0.22 * masonry_.w, stone);
        s.gloss     = mix(s.gloss, 0.12 * habitat.weather.z, stone);
    }
    s.albedo = render;

    // Dressed corners on what the town built together, and bands between the tower's stages.
    if ((flags & (CHURCH | TOWER | ARCADE)) != 0u && uv.y > plinthTop)
    {
        float course = floor(uv.y / 0.42);
        float reach  = mod(course, 2.0) < 0.5 ? 0.62 : 0.38;
        float quoin  = within(min(uv.x, width - uv.x), -1.0, mix(0.5, reach, seen(px.y, 0.42)), px.x) *
                      within(uv.y, 0.0, w.size.y, px.y);
        vec3  block  = vec3(0.315, 0.292, 0.250) * (0.86 + 0.26 * mix(0.5, hash12(vec2(course, seed * 9.0)), seen(px.y, 0.42)));
        block *= 1.0 - 0.35 * stripes(uv.y, 0.42, 0.05, px.y);
        s.albedo  = mix(s.albedo, block, quoin);
        s.ambient = mix(s.ambient, 1.0, quoin);
    }

    float count  = w.bays.x;
    float period = w.bays.y;
    float first  = w.bays.z;
    float bay    = floor((uv.x - first) / period + 0.5);
    float dx     = uv.x - first - bay * period;
    float storey = floor(uv.y / storeyH);
    float dy     = uv.y - storey * storeyH;
    float storeys = w.timber.w;
    bool  onBay  = bay >= 0.0 && bay < count;

    if ((flags & BARN) != 0u)
    {
        float door = w.ground.z >= 0.0 ? 1.0 : 0.0;
        float wide = min(half_ - 0.5, (flags & BOATHOUSE) != 0u ? 2.3 : 1.75);
        float high = (flags & BOATHOUSE) != 0u ? w.size.y - 0.25 : min(w.size.y - 0.4, 3.7);
        float low  = (flags & BOATHOUSE) != 0u ? -3.0 : ground;
        float open_ = door * inRect(uv, vec2(half_ - wide, low), vec2(half_ + wide, high), px);
        if (open_ > 0.0)
        {
            float gap;
            vec3  leaf = boarding(w.timber.rgb * 0.75, uv + 3.3, seed + 0.3, px, gap);
            float seam = within(uv.x, half_ - 0.025, half_ + 0.025, px.x);
            float batten = max(within(uv.y, low + 0.5, low + 0.68, px.y), within(uv.y, high - 0.6, high - 0.42, px.y));
            leaf *= (1.0 - 0.7 * seam) * (1.0 + 0.35 * batten);
            leaf = (flags & BOATHOUSE) != 0u ? vec3(0.010, 0.011, 0.011) : leaf;
            s.albedo = mix(s.albedo, leaf, open_);
        }
        return s;
    }

    if ((flags & TOWER) != 0u)
    {
        float top = floor(w.size.y / storeyH + 0.5);
        vec2  c   = vec2(uv.x - half_, uv.y);
        // The belfry: two round-headed openings, slatted.
        float base  = (top - 1.0) * storeyH + 0.65;
        float hw    = 0.62;
        float bx    = abs(c.x) - 0.98;
        float head  = base + 1.55 + sqrt(max(hw * hw - bx * bx, 0.0));
        float hole  = within(bx, -hw, hw, px.x) * within(c.y, base, head, px.y);
        float ring  = within(bx, -hw - 0.16, hw + 0.16, px.x) * within(c.y, base - 0.14, head + 0.16, px.y);
        float slat  = stripes(uv.y, 0.17, 0.42, px.y);
        s.albedo    = mix(s.albedo, vec3(0.30, 0.28, 0.24), ring);
        s.albedo    = mix(s.albedo, mix(vec3(0.008), vec3(0.060, 0.048, 0.036), slat), hole);
        // The clock below it.
        vec2  d     = c - vec2(0.0, (top - 1.5) * storeyH + 0.05);
        float r     = length(d);
        float size  = 1.22;
        float dial  = 1.0 - smoothstep(size - 0.5 * foot, size + 0.5 * foot, r);
        if (dial > 0.0)
        {
            float angle = atan(d.x, d.y);
            float hours = seen(foot, 0.22) * within(r, 0.80 * size, 0.93 * size, foot) *
                          stripes(angle + 0.05, 2.0 * PI / 12.0, 0.18, foot / max(r, 0.1));
            float t     = frame.time.y;
            float hands = 0.0;
            for (int h = 0; h < 2; ++h)
            {
                float a    = (h == 0 ? t / 43200.0 : t / 3600.0) * 2.0 * PI;
                vec2  dir  = vec2(sin(a), cos(a));
                float len  = size * (h == 0 ? 0.52 : 0.80);
                float wide = max(h == 0 ? 0.065 : 0.045, 0.5 * foot);
                float off  = length(d - dir * clamp(dot(d, dir), -0.15, len));
                hands      = max(hands, (1.0 - smoothstep(wide - 0.5 * foot, wide + 0.5 * foot, off)) *
                                       min((h == 0 ? 0.13 : 0.09) / (2.0 * wide), 1.0));
            }
            float rim  = within(r, 0.95 * size, 2.0, foot);
            vec3  face = mix(vec3(0.47, 0.455, 0.41), vec3(0.33, 0.21, 0.05), max(rim, 0.0));
            face       = mix(face, vec3(0.022), max(hands, hours));
            s.albedo   = mix(s.albedo, face, dial);
            s.emission += dial * vec3(1.0, 0.74, 0.44) * 0.020 * smoothstep(0.35, 0.55, lightsOn()) * (1.0 - 0.8 * max(hands, hours));
        }
        // Slits up the stair, and a door at the foot.
        if (storey >= 1.0 && storey < top - 2.0)
        {
            Pane slit = Pane(vec2(c.x, dy - 1.2), vec2(0.17, 1.05), vec2(3.0, storey), 0.17);
            float cover = within(slit.at.x, -0.17, 0.17, px.x) * within(slit.at.y, 0.0, 1.05, px.y);
            s.albedo = mix(s.albedo, vec3(0.30, 0.28, 0.24), within(c.x, -0.3, 0.3, px.x) * within(slit.at.y, -0.12, 1.18, px.y));
            if (cover > 0.0)
            {
                addPane(s, w, slit, cover, px, through, p, view, along, true);
            }
        }
        onBay = false;
        count = 0.0;
    }

    if ((flags & CHURCH) != 0u && count > 0.0)
    {
        // Tall lights between flat buttresses.
        float height = w.wall.w;
        float hw     = w.bays.w;
        float sill   = w.shutter.w;
        float pier   = bars(uv.x, first - 0.5 * period, 0.34, period, count + 1.0, px.x) *
                      within(uv.y, 0.0, w.size.y - 0.5, px.y) * step(3.5, period);
        s.albedo     = mix(s.albedo, vec3(0.315, 0.292, 0.250), 0.75 * pier);
        float arch   = sqrt(max(hw * hw - dx * dx, 0.0)) - hw;
        float head   = sill + height + arch;
        float round_ = onBay ? within(uv.y, sill, head, px.y) * within(dx, -hw, hw, px.x) : 0.0;
        float ring   = onBay ? within(uv.y, sill - 0.2, sill + height + 0.2 + sqrt(max((hw + 0.2) * (hw + 0.2) - dx * dx, 0.0)) - hw - 0.2, px.y) *
                                 within(dx, -hw - 0.2, hw + 0.2, px.x) : 0.0;
        if (w.ground.z >= 0.0 && bay == w.ground.z)
        {
            round_ = 0.0;
            ring   = 0.0;
        }
        s.albedo = mix(s.albedo, vec3(0.330, 0.306, 0.262), ring);
        if (round_ > 0.0)
        {
            addPane(s, w, Pane(vec2(dx, uv.y - sill), vec2(hw, height), vec2(bay, 0.0), hw), round_, px, through,
                    p, view, along, true);
        }
    }
    else if (count > 0.0)
    {
        // Windows, storey over storey. Their share of the pixel comes from the whole pattern.
        float hw     = w.bays.w;
        float sill   = w.shutter.w;
        float height = w.wall.w;
        float low    = (flags & (SHOP | ARCADE)) != 0u ? 1.0 : 0.0;  // the ground floor is its own
        float rows   = max(storeys - low, 0.0);
        float firstY = low * storeyH + sill + 0.5 * height;
        float x      = bars(uv.x, first, hw, period, count, px.x);
        float y      = bars(uv.y, firstY, 0.5 * height, storeyH, rows, px.y);
        float cover  = x * y;
        bool  door   = w.ground.z >= 0.0 && storey < 0.5 && uv.y > -0.5 && bay == w.ground.z;
        if (door && low < 0.5)
        {
            cover = 0.0;
        }
        // Painted bands round them, or a plain stone sill and lintel.
        float ruled  = (flags & SURROUNDS) != 0u ? 0.15 : 0.0;
        float around_ = bars(uv.x, first, hw + max(ruled, 0.07), period, count, px.x) *
                       bars(uv.y, firstY - 0.03, 0.5 * height + max(ruled, 0.05), storeyH, rows, px.y);
        around_ = max(around_ - x * y, 0.0) * (door ? 0.0 : 1.0) * (ruled > 0.0 ? 1.0 : 0.55 * (1.0 - boarded));
        s.albedo = mix(s.albedo, w.trim.rgb * (boarded > 0.5 ? 0.8 : 1.0), around_ / max(1.0 - cover, 1e-3) * (1.0 - cover));
        // Shutters, hooked back against the wall; here and there a pair is closed.
        if (dot(w.shutter.rgb, vec3(1.0)) > 0.01 && !door)
        {
            float leaf   = hw * 0.96;
            float middle = hw + 0.05 + 0.5 * leaf;
            float both   = (bars(uv.x, first - middle, 0.5 * leaf, period, count, px.x) +
                          bars(uv.x, first + middle, 0.5 * leaf, period, count, px.x)) * y;
            float shutSeed = hash12(vec2(bay, storey) + seed * 41.0);
            bool  shut   = shutSeed < 0.07 && onBay;
            float near   = seen(foot, 0.35);
            both         = shut ? mix(both, 0.0, near) : both;
            float slats  = stripes(dy, 0.075, 0.40, px.y);
            vec3  paint_ = w.shutter.rgb * (0.80 + 0.42 * mix(0.5, hash12(vec2(bay, storey * 3.0) + seed), near));
            paint_ *= 1.0 - 0.45 * slats * step(abs(abs(dx) - middle), 0.5 * leaf - 0.05);
            s.albedo = mix(s.albedo, paint_, clamp(both, 0.0, 1.0));
            // Their own thickness shades the wall just beyond and below them.
            float shade = inRect(vec2(abs(dx), dy), vec2(hw + 0.05 + leaf, sill - 0.05), vec2(hw + 0.12 + leaf, sill + height), px);
            s.ambient *= 1.0 - 0.35 * shade * near * (onBay && !shut && dy * step(low, storey) > 0.0 ? 1.0 : 0.0);
            if (shut && cover > 0.0 && storey >= low && storey < storeys)
            {
                float leaves = 1.0 - 0.8 * within(dx, -0.02, 0.02, px.x);
                s.albedo     = mix(s.albedo, paint_ * (1.0 - 0.45 * slats) * leaves, cover * near);
                cover *= 1.0 - near;
            }
        }
        if (cover > 0.0 && onBay)
        {
            addPane(s, w, Pane(vec2(dx, dy - sill), vec2(hw, height), vec2(bay, storey), 0.0), cover, px, through, p,
                    view, along, false);
        }
        else if (cover > 0.0)
        {
            s.albedo = mix(s.albedo, vec3(0.09, 0.088, 0.082), cover);
        }
        if (onBay && !door && storey >= low && storey < storeys && uv.y > 0.0)
        {
            // The sill, its shadow, and the marks of the rain that runs off its ends.
            float near = seen(foot, 0.16);
            float sills = inRect(vec2(dx, dy), vec2(-hw - 0.10, sill - 0.07), vec2(hw + 0.10, sill + 0.01), px);
            float shade = inRect(vec2(dx, dy), vec2(-hw - 0.08, sill - 0.17), vec2(hw + 0.08, sill - 0.07), px);
            s.albedo    = mix(s.albedo, vec3(0.30, 0.285, 0.25), sills * near);
            s.ambient *= 1.0 - 0.45 * shade * near;
            s.sun *= 1.0 - 0.75 * shade * near;
            float run = within(abs(dx) - hw - 0.05, -0.05, 0.05, px.x) * smoothstep(sill - 1.1, sill - 0.1, dy) * step(dy, sill - 0.07);
            s.albedo *= 1.0 - 0.18 * run * near * (1.0 - boarded);
            if ((flags & FLOWER_BOXES) != 0u && storey >= 1.0 && hash12(vec2(bay, storey) * 1.9 + seed * 3.0) < 0.8)
            {
                float ragged = 0.07 * valueNoise(vec2(uv.x / 0.09, storey * 7.0 + seed)) * near;
                float leaves = inRect(vec2(dx, dy), vec2(-hw - 0.05, sill - 0.24 - ragged), vec2(hw + 0.05, sill + 0.12 + ragged), px);
                float bloom  = mix(0.42, step(0.52, valueNoise(uv / 0.055 + seed * 31.0)), seen(foot, 0.06));
                s.albedo     = mix(s.albedo, mix(vec3(0.032, 0.062, 0.018), vec3(0.34, 0.035, 0.030), bloom), leaves * 0.92);
            }
        }
        if ((flags & SHOP) != 0u && storey < 0.5 && uv.y > 0.0 && onBay && bay != w.ground.z)
        {
            float wide  = 0.42 * period;
            float board = inRect(vec2(dx, dy), vec2(-wide - 0.10, 0.10), vec2(wide + 0.10, 2.55), px);
            float pane  = inRect(vec2(dx, dy), vec2(-wide, 0.62), vec2(wide, 2.18), px);
            vec3  front = mix(w.timber.rgb, w.shutter.rgb, step(0.01, w.shutter.r) * 0.8) * 1.1;
            s.albedo    = mix(s.albedo, front, board);
            if (pane > 0.0)
            {
                addPane(s, w, Pane(vec2(dx, dy - 0.62), vec2(wide, 1.56), vec2(bay, 11.0), 0.0), pane, px, through,
                        p, view, along, false);
            }
        }
        if ((flags & ARCADE) != 0u && storey < 0.5 && uv.y > 0.0 && onBay && bay != w.ground.z)
        {
            float wide = 0.78;
            float head = 1.75 + sqrt(max(wide * wide - dx * dx, 0.0));
            float ring = within(dx, -wide - 0.18, wide + 0.18, px.x) * within(dy, 0.55, 1.75 + sqrt(max((wide + 0.18) * (wide + 0.18) - dx * dx, 0.0)), px.y);
            float pane = within(dx, -wide, wide, px.x) * within(dy, 0.7, head, px.y);
            s.albedo   = mix(s.albedo, vec3(0.32, 0.297, 0.255), ring);
            if (pane > 0.0)
            {
                addPane(s, w, Pane(vec2(dx, dy - 0.7), vec2(wide, 1.05 + wide), vec2(bay, 13.0), wide), pane, px,
                        through, p, view, along, false);
            }
        }
        // Below the ground floor, where the slope lays the cellar open: small barred windows.
        if (uv.y < -0.45 && ground < -2.0 && onBay && hash12(vec2(bay, 19.0) + seed * 23.0) < 0.55)
        {
            float cellar = inRect(vec2(dx, uv.y), vec2(-0.36, -1.35), vec2(0.36, -0.75), px) * step(0.35, -1.35 - ground);
            float ring   = inRect(vec2(dx, uv.y), vec2(-0.50, -1.50), vec2(0.50, -0.58), px) * step(0.35, -1.35 - ground);
            s.albedo     = mix(s.albedo, vec3(0.30, 0.28, 0.24), ring);
            s.albedo     = mix(s.albedo, vec3(0.012), cellar * (1.0 - 0.6 * stripes(dx + 0.05, 0.14, 0.2, px.x)));
        }
        // A light or two under the gable.
        if (w.size.w > 0.0 && uv.y > w.size.y)
        {
            float rise = min(half_ * w.size.w, w.trim.w - w.size.y);
            float hwA  = min(hw * 0.85, 0.42);
            float tall = min(1.05, rise * 0.42);
            float apart = rise > 3.3 && half_ > 4.4 ? 1.15 : 0.0;
            float gx   = uv.x - half_;
            float which = apart > 0.0 ? sign(gx) : 0.0;
            gx -= which * apart;
            float gy   = uv.y - w.size.y - 0.32;
            float cover2 = rise > 1.9 ? within(gx, -hwA, hwA, px.x) * within(gy, 0.0, tall, px.y) : 0.0;
            float ring2  = rise > 1.9 ? within(gx, -hwA - 0.10, hwA + 0.10, px.x) * within(gy, -0.10, tall + 0.10, px.y) : 0.0;
            s.albedo     = mix(s.albedo, mix(w.trim.rgb, w.timber.rgb * 0.6, boarded), ring2 * 0.9);
            if (cover2 > 0.0)
            {
                addPane(s, w, Pane(vec2(gx, gy), vec2(hwA, tall), vec2(which + 5.0, 21.0), 0.0), cover2, px,
                        through, p, view, along, false);
            }
        }
    }

    // The door: in from the wall's face, in a surround of stone or painted wood.
    if (w.ground.z >= 0.0 && uv.y > -0.6 && uv.y < 4.0)
    {
        bool  grand = (flags & (CHURCH | TOWER | ARCADE)) != 0u;
        float x     = uv.x - first - w.ground.z * period;
        if ((flags & TOWER) != 0u)
        {
            x = uv.x - half_;
        }
        float hw    = grand ? 0.85 : 0.52;
        float high  = grand ? 2.35 : 2.08;
        float arch  = grand ? sqrt(max(hw * hw - x * x, 0.0)) : 0.0;
        float ring  = within(x, -hw - 0.15, hw + 0.15, px.x) *
                     within(uv.y, 0.0, high + 0.15 + (grand ? sqrt(max((hw + 0.15) * (hw + 0.15) - x * x, 0.0)) : 0.0), px.y);
        float leaf  = within(x, -hw, hw, px.x) * within(uv.y, 0.0, high + arch, px.y);
        s.albedo    = mix(s.albedo, vec3(0.32, 0.30, 0.26), ring);
        if (leaf > 0.0)
        {
            float close = seen(foot, 0.3);
            vec2  q     = vec2(x, uv.y) - through.xy / max(through.z, 0.2) * 0.16 * close;
            float inside = mix(1.0, within(q.x, -hw, hw, px.x) * within(q.y, 0.0, high + arch, px.y), close);
            float pick  = hash12(vec2(seed * 61.0, 4.0));
            vec3  paint_ = pick < 0.45 ? vec3(0.085, 0.048, 0.026) : (pick < 0.65 ? vec3(0.032, 0.060, 0.042)
                         : (pick < 0.82 ? vec3(0.055, 0.080, 0.100) : vec3(0.115, 0.034, 0.026)));
            float panel = max(stripes(q.x + 0.04, grand ? 0.24 : 0.52, grand ? 0.10 : 0.12, px.x), stripes(q.y + 0.02, 0.66, 0.10, px.y));
            float light = grand ? 0.0 : inRect(q, vec2(-0.30, 1.42), vec2(0.30, 1.86), px);
            vec3  board = paint_ * (1.0 - 0.45 * panel);
            board       = mix(board, vec3(0.015), light);
            s.emission += leaf * inside * light * (windowLight(vec2(31.0, 1.0), seed) * 0.8 + surroundings(p, reflect(-view, n)) * 0.06);
            s.albedo    = mix(s.albedo, mix(vec3(0.17, 0.16, 0.14), board, inside), leaf);
            s.ambient   = mix(s.ambient, 0.62, leaf * close);
            s.sun       = mix(s.sun, 0.7, leaf * close);
        }
    }
    return s;
}

// What the roof keeps from the wall: the sky, more the nearer its eaves; and the sun's own edge of
// shade, whichever way it stands.
void underEaves(inout Surface s, Wall w, vec3 p, vec3 n)
{
    vec2  uv    = inUv;
    float half_ = 0.5 * w.size.x;
    float edge  = w.size.y + (w.size.w > 0.0 ? (half_ - abs(uv.x - half_)) * w.size.w : 0.0);
    edge        = min(edge, w.trim.w);
    float below = max(edge - uv.y, 0.0);
    float deep  = max(w.seed.w, 0.05);
    s.ambient *= 1.0 - 0.62 * exp(-below / (0.9 * deep + 0.15));
    float ground = mix(w.ground.x, w.ground.y, clamp(uv.x / w.size.x, 0.0, 1.0));
    s.ambient *= 1.0 - 0.28 * exp(-max(uv.y - ground, 0.0) / 0.55);
    vec3  toward = beamDirection(p, 0);
    float out_   = dot(toward, n);
    if (out_ > 0.001)
    {
        float drop = deep * max(dot(toward, localUp(p)), 0.0) / out_;
        float soft = max(fwidth(uv.y), 0.03);
        s.sun *= smoothstep(drop - soft, drop + soft, below);
    }
}

// ---- Roofs ----------------------------------------------------------------------------------------

Surface roofing(uint material, vec3 p, vec3 n)
{
    vec3  base  = unpackColour(material);
    uint  cover = (material >> 19u) & 3u;
    float seed  = float((material >> 21u) & 31u);
    float slope = float(material >> 26u) * 0.4;
    vec2  uv    = inUv;  // metres along the eaves, and up the slope from them
    vec2  px    = max(fwidth(uv), vec2(1e-4));
    float foot  = max(px.x, px.y);
    vec2  tile  = cover == SLATE ? vec2(0.26, 0.21) : (cover == SHINGLE ? vec2(0.15, 0.24) : vec2(0.21, 0.31));
    float row   = floor(uv.y / tile.y);
    float x     = uv.x / tile.x + 0.5 * mod(row, 2.0) + 0.07 * hash12(vec2(row, seed));
    vec2  id    = vec2(floor(x), row);
    float near  = seen(foot, tile.x);
    float tone  = mix(0.5, hash12(id + seed * 3.0), near);
    // Fired in different kilns, mended in different years: whole patches differ, and single tiles.
    float broad = valueNoise(uv / vec2(2.6, 1.7) + seed * 7.0);
    vec3  colour = base * (0.72 + 0.40 * tone + 0.26 * broad);
    vec3  other  = cover == TILE ? base.brg * vec3(1.7, 0.95, 0.75) : base * vec3(1.12, 1.02, 0.90);
    colour       = mix(colour, other, 0.55 * mix(0.12, step(0.86, hash12(id * 1.7 + seed)), near));
    // Soot and rain have darkened the lower courses; moss has settled there and by the ridge.
    float up     = clamp(uv.y / max(slope, 1.0), 0.0, 1.0);
    colour *= mix(0.80, 1.04, smoothstep(0.0, 0.45, up));
    float grown  = smoothstep(0.52, 0.80, valueNoise(uv / vec2(1.1, 0.75) + seed * 5.0) + 0.30 * (1.0 - up) - 0.10);
    grown *= mix(0.45, smoothstep(0.40, 0.80, valueNoise(uv / 0.11 + 5.0)), seen(foot, 0.09));
    grown *= cover == SLATE ? 0.3 : 0.7;
    colour       = mix(colour, mix(MOSS, base, 0.35), 0.60 * grown);

    // Each course overlaps the one below: a dark line at its foot, a round to each tile.
    float lap    = stripes(uv.y, tile.y, cover == TILE ? 0.17 : 0.11, px.y);
    float joint  = stripes(x * tile.x, tile.x, 0.10, px.x) * near;
    colour *= (1.0 - 0.52 * lap) * (1.0 - 0.38 * joint);
    Surface s = Surface(colour, n, vec3(0.0), 0.0, 1.0, 1.0);
    vec3  upSlope = normalize(localUp(p) - n * dot(localUp(p), n) + vec3(1e-6));
    vec3  across  = cross(n, upSlope);
    float round_  = cover == TILE ? 0.55 : 0.10;
    float phase   = fract(x) - 0.5;
    vec2  bump    = vec2(round_ * phase * seen(px.x, tile.x), -0.13 * seen(px.y, tile.y));
    s.normal      = normalize(n + across * bump.x + upSlope * bump.y);
    float wet     = habitat.weather.z;
    // Clay drinks the rain and goes dark; slate only shines.
    s.albedo *= 1.0 - (cover == SLATE ? 0.22 : 0.36) * wet;
    s.gloss = wet * (cover == SLATE ? 0.66 : 0.42) * (1.0 - 0.75 * grown) * (0.8 + 0.4 * broad);
    return s;
}

// ---- Stone and paint -------------------------------------------------------------------------------

Surface stonework(uint material, vec3 p, vec3 n, vec2 land)
{
    vec3  base = unpackColour(material);
    uint  kind = (material >> 19u) & 15u;
    float moss = float((material >> 23u) & 15u) / 15.0;
    float seed = float(material >> 27u);
    vec2  uv   = inUv;
    vec2  px   = max(fwidth(uv), vec2(1e-4));
    float foot = max(px.x, px.y);
    float wet  = habitat.weather.z;
    Surface s  = Surface(base, n, vec3(0.0), 0.0, 1.0, 1.0);
    if (kind == RUBBLE)
    {
        vec4 stones = rubble(base, uv, seed * 0.0, foot);
        s.albedo    = stones.rgb;
        s.ambient   = 0.72 + 0.28 * stones.w;
        s.sun       = 0.6 + 0.4 * stones.w;
        float damp  = valueNoise(uv / vec2(2.2, 1.2) + 3.0);
        s.albedo *= 1.0 - wet * (0.22 + 0.32 * smoothstep(0.35, 0.75, damp));
        s.gloss     = 0.20 * wet * smoothstep(0.3, 0.7, damp);
        float grown = moss * smoothstep(0.50, 0.85, valueNoise(uv / vec2(0.7, 0.45)) + 0.35 * (1.0 - stones.w));
        s.albedo    = mix(s.albedo, MOSS * (0.8 + 0.5 * valueNoise(uv / 0.05)), grown);
        return s;
    }
    if (kind == COBBLES || kind == FLAGSTONES)
    {
        // As the land's own streets and squares are paved.
        s.albedo = townAlbedo(vec3(0.05), land, vec4(-2.0, kind == FLAGSTONES ? 1.0 : 0.0, 1.0, 0.0), length(fwidth(land)));
        s.gloss  = 0.25 * wet;
        return s;
    }
    float grain = 0.86 + 0.28 * mix(0.5, valueNoise(uv / 0.07 + seed), seen(foot, 0.07)) * (0.7 + 0.6 * valueNoise(uv / 1.3 + seed));
    s.albedo *= grain;
    if (kind == COPING)
    {
        s.albedo *= 1.0 - 0.45 * stripes(uv.x + seed, 1.05, 0.022, px.x);
    }
    else
    {
        // Steps from afar: treads in the light, risers out of it.
        s.albedo *= 1.0 - 0.42 * stripes(uv.y, 0.38, 0.34, px.y);
    }
    s.albedo = mix(s.albedo, MOSS, 0.5 * moss * smoothstep(0.55, 0.85, valueNoise(uv / 0.55 + seed * 3.0)));
    s.albedo *= 1.0 - 0.38 * wet;
    s.gloss  = 0.30 * wet;
    return s;
}

Surface painted(uint material, vec3 p, vec3 n, vec3 view)
{
    vec3  base  = unpackColour(material);
    uint  kind  = (material >> 19u) & 15u;
    float gloss = float((material >> 23u) & 15u) / 15.0;
    float seed  = float(material >> 27u);
    vec2  uv    = inUv;
    vec2  px    = max(fwidth(uv), vec2(1e-4));
    float foot  = max(px.x, px.y);
    float wet   = habitat.weather.z;
    vec3  up    = localUp(p);
    Surface s   = Surface(base, n, vec3(0.0), gloss, 1.0, 1.0);
    if (kind == BOARDS || kind == FRETWORK)
    {
        float gap;
        s.albedo = boarding(base, uv, seed / 31.0, px, gap);
        if (kind == FRETWORK)
        {
            // Hearts and lozenges sawn out between the boards, a rail above and one below.
            float fx  = (fract(uv.x / 0.38) - 0.5) * 0.38;
            float cut = max(within(abs(fx) + 0.55 * abs(uv.y - 0.60), -1.0, 0.065, foot),
                            within(abs(fx), -1.0, 0.018, px.x) * within(uv.y, 0.16, 0.42, px.y));
            s.albedo  = mix(s.albedo, vec3(0.010), cut * seen(foot, 0.12));
            s.albedo *= 1.0 + 0.25 * (within(uv.y, 0.0, 0.10, px.y) + within(uv.y, 0.80, 0.90, px.y));
        }
        s.albedo *= 1.0 - 0.28 * wet;
        s.gloss = max(gloss, 0.16 * wet);
        return s;
    }
    if (kind == FOLIAGE || kind == FLOWERS)
    {
        // Leaves: clumps lit on top and dark between, by where they are in space.
        vec3  q     = p + vec3(seed * 3.0);
        float clump = mix(0.5, valueNoise3(q / 0.42), seen(foot, 0.5));
        float leaf  = mix(0.5, valueNoise3(q / 0.075), seen(foot, 0.09));
        float upness = clamp(dot(n, up) * 0.5 + 0.5, 0.0, 1.0);
        vec3  green = kind == FLOWERS ? vec3(0.036, 0.066, 0.020) : weathered(base);
        s.albedo    = green * (0.55 + 0.55 * clump + 0.75 * leaf * leaf) * mix(0.75, 1.15, upness);
        s.ambient   = mix(0.55, 1.0, upness) * (0.7 + 0.5 * leaf);
        if (kind == FLOWERS)
        {
            float bloom = mix(0.45, smoothstep(0.50, 0.58, valueNoise3(q / 0.06 + 11.0)), seen(foot, 0.07));
            s.albedo    = mix(s.albedo, base * (0.7 + 0.6 * leaf), bloom);
        }
        vec3 tilt = vec3(valueNoise3(q / 0.16), valueNoise3(q / 0.16 + 7.0), valueNoise3(q / 0.16 + 13.0)) - 0.5;
        s.normal  = normalize(n + tilt * 1.1 * seen(foot, 0.2));
        s.gloss   = 0.22 * wet;
        return s;
    }
    if (kind == STRIPES)
    {
        s.albedo = mix(base, vec3(0.46, 0.44, 0.38), stripes(uv.x, 0.44, 0.5, px.x));
        s.albedo *= 1.0 - 0.25 * wet;
        return s;
    }
    if (kind == LOG_ENDS)
    {
        vec2  cell = uv / 0.17;
        cell.y += 0.5 * mod(floor(cell.x), 2.0);
        vec2  c    = fract(cell) - 0.5;
        float r    = length(c + 0.10 * (vec2(hash12(floor(cell)), hash12(floor(cell) + 9.0)) - 0.5));
        float near = seen(foot, 0.17);
        float log_ = 1.0 - smoothstep(0.40, 0.48, r);
        float ring = 0.85 + 0.15 * sin(r * 60.0);
        s.albedo   = mix(base * 0.62, base * mix(0.10, (0.7 + 0.5 * hash12(floor(cell) + seed)) * ring, log_), near);
        return s;
    }
    if (kind == CLOTH)
    {
        s.albedo *= 0.88 + 0.16 * sin(uv.x * 19.0 + seed) * seen(px.x, 0.3);
        return s;
    }
    if (kind == WATER)
    {
        float t  = frame.time.x;
        vec2  d  = vec2(valueNoise(uv * 5.0 + t * 0.9), valueNoise(uv * 5.0 - t * 0.8 + 7.0)) - 0.5;
        s.normal = normalize(n + 0.10 * (d.x * vec3(0.0, 0.0, 1.0) + d.y * cross(n, vec3(0.0, 0.0, 1.0))));
        s.gloss  = 0.98;
        return s;
    }
    if (kind == LAMP)
    {
        s.emission = vec3(1.0, 0.66, 0.34) * 0.55 * smoothstep(0.30, 0.42, lightsOn());
        return s;
    }
    if (kind == WINDOW)
    {
        Wall  w    = Wall(vec4(0.0), vec4(0.0), vec4((seed + 0.5) / 31.0, 0.0, 0.0, 0.0), vec4(0.0), vec4(base, 1.0),
                        vec4(0.0), vec4(0.07, 0.045, 0.028, 1.0), vec4(base, 0.0));
        vec2  size = vec2(0.57, 1.2);
        vec2  q    = vec2(uv.x * size.x, (uv.y * 0.5 + 0.5) * size.y);
        vec3  along = normalize(cross(up, n));
        s.albedo   = base;
        s.gloss    = 0.0;
        vec2 inner = size - vec2(0.06, 0.12);
        float cover = within(q.x, -inner.x, inner.x, px.x * size.x) * within(q.y, 0.06, 0.06 + inner.y, px.y * size.y * 0.5);
        addPane(s, w, Pane(q - vec2(0.0, 0.06), inner, vec2(seed, 27.0), 0.0), cover,
                vec2(px.x * size.x, px.y * 0.5 * size.y),
                vec3(dot(view, along), dot(view, up), max(dot(view, n), 0.0)) * vec3(0.4, 0.4, 1.0), p, view, along, false);
        return s;
    }
    s.albedo *= 1.0 - 0.18 * wet;
    s.gloss = max(gloss, 0.10 * wet);
    return s;
}

void main()
{
    vec3 p       = inCameraRelative + frame.cameraPosition.xyz;
    vec3 n       = normalize(inNormal);
    vec3 view    = normalize(-inCameraRelative);
    uint surface = inMaterial & 15u;
    // Where on the land this is, as shaders/landscape.frag lays its patterns out.
    float theta  = atan(p.y, p.x);
    float arc    = textureLod(arcMap, vec2((p.z - landscape.extent.x) / (landscape.extent.y - landscape.extent.x), 0.5), 0.0).r;
    vec2  land   = vec2((theta < 0.0 ? theta + 2.0 * PI : theta) * landscape.heights.w, arc);

    Surface s;
    if (surface == FACADE)
    {
        Wall w = facades[inMaterial >> 4u];
        s      = wall(w, p, n, view);
        underEaves(s, w, p, n);
    }
    else if (surface == ROOF)
    {
        s = roofing(inMaterial, p, n);
    }
    else if (surface == PAINT)
    {
        s = painted(inMaterial, p, n, view);
    }
    else if (surface == MASONRY)
    {
        s = stonework(inMaterial, p, n, land);
    }
    else
    {
        // A strip of ground behind a wall: whatever grows on the land round it.
        s = Surface(townAlbedo(vec3(0.05, 0.10, 0.03), land, vec4(4.0, 0.0, 1.0, 0.0), length(fwidth(land))), n,
                    vec3(0.0), 0.0, 1.0, 1.0);
    }

    vec3 even    = ambientLight(p, n);
    vec3 ambient = even + groundGlow(p, n);
    vec3 direct  = surfaceLight(heightMap, profileMap, arcMap, cloudMap, p, n, inCameraRelative) - even;
    // How much of the sun gets here, whatever the surface's own small relief makes of it.
    vec3 open_   = sunlight(p, n);
    vec3 reaches = clamp(direct / max(open_, vec3(1e-6)), 0.0, 1.0) * s.sun;
    vec3 sun     = s.normal == n ? open_ : sunlight(p, s.normal);
    vec3 color   = s.albedo * (sun * reaches + ambient * s.ambient) + s.emission;
    color += shine(p, s.normal, view, s.gloss, reaches, s.ambient);
    Haze haze = aerialPerspective(frame.cameraPosition.xyz, p);
    outColor  = vec4(color * haze.transmittance + haze.inscatter, length(inCameraRelative));
}
