// A drawn railway's surfaces: its track, masonry, steel, stations and trains (transit.frag).
// Include frame, habitat, landscape, noise, shadow, sky_glass and lit first, and declare heightMap,
// profileMap, arcMap, coverMap, shoreMap and stoneMap (the crushed stone's relief) before it.
// Lengths are metres; colours are linear albedos.

// Must match StarshipSimulator::transit_material, from kStones on.
const uint STONES = 9u, SLEEPER = 10u, TRACK_BED = 11u, TRACK_FAR = 12u, RAIL_HEAD = 13u,
           RAIL_SIDE = 14u, MASONRY = 15u, VOUSSOIR = 16u, ARCH_SOFFIT = 17u, COPING = 18u,
           GIRDER = 19u, GALVANISED = 20u, INSULATOR = 21u, WIRE = 22u, CONCRETE = 23u;
const uint PAVING = 24u, PLASTER = 25u, BOARDS = 26u, TIMBER = 27u, SLATES = 28u, PANE = 29u,
           SIGN_BLUE = 30u, LETTERING = 31u, CLOCK_FACE = 32u, STATION_LAMP = 33u, IRON = 34u;
const uint CAR_SHELL = 40u, CAR_CAB = 41u, CAR_ROOF = 42u, CAR_UNDER = 43u, CAR_WHEEL = 44u,
           CAR_KIT = 45u, CAR_FAR = 46u, PANTOGRAPH = 47u, IN_WALL = 48u, IN_TRIM = 49u,
           IN_FLOOR = 50u, IN_SEAT = 51u, IN_LAMP = 52u;
const uint LOOSE_STONE = 53u, FASTENING = 54u, NUMBER_PLATE = 55u;

// Bits of a train car's tint; must match GpuTransit.cpp. Above bit 8: a number of its own.
const uint CAR_WHITE_LAMPS = 4u, CAR_RED_LAMPS = 8u, CAR_DRIVING = 16u;

const float SLEEPER_STEP = 0.65;  // kSleeperStepM
const float LAMP_STEP    = 14.0;  // kPlatformLampM
const float RAIL_LENGTH  = 18.2;  // kRailSleepers of them
// Must match track_details.h.
const float STONE_TILE = 1.6, STONE_RELIEF = 0.050, STONE_PIXELS = 1024.0;
const float BED_HALF = 1.30, BED_TOE = 2.02;

// What a surface is, before the light falls on it.
struct Surface
{
    vec3  albedo;
    vec3  normal;
    float gloss;   // how much of a mirror it is, 0..1 of what Fresnel gives
    float metal;   // how much of its mirror is there face on
    float round_;  // how sharp the sun's glint is (a power)
    vec3  glow;    // light of its own
    float open;    // how much of the light from all round gets to it
    float sunny;   // and of the sun's
};

// The track's own surfaces, which the trains stand over.
bool isTrack(uint material)
{
    return (material >= STONES && material <= RAIL_SIDE) || material == LOOSE_STONE || material == FASTENING;
}

float saturate(float x) { return clamp(x, 0.0, 1.0); }

float wetness() { return habitat.weather.z; }

// Inside a line of half width w around 0, blurred over a pixel's width aa; a line thinner than the
// pixel fades instead of breaking up.
float stroke(float d, float w, float aa)
{
    return saturate((min(d + 0.5 * aa, w) - max(d - 0.5 * aa, -w)) / aa);
}

// The same for a pattern that repeats every `step`, from its cell's own middle.
float strokes(float x, float step_, float w, float aa)
{
    float inCell = (fract(x / step_ + 0.5) - 0.5) * step_;
    return mix(stroke(inCell, w, aa), 2.0 * w / step_, saturate(aa / step_ * 2.0 - 1.0));
}

// Distance from the edge of a rounded rectangle, negative inside.
float roundBox(vec2 p, vec2 half_, float r)
{
    vec2 q = abs(p) - half_ + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

float within(float d, float aa) { return saturate(0.5 - d / aa); }

// What a mirror at p would show in direction r: the far side of the habitat overhead, trees and
// hills along the horizon, the darker ground below, the glass end where the sun is. `soft` blurs it
// (in the same units as r) for a mirror that is not a perfect one.
vec3 surroundings(vec3 p, vec3 r, float soft)
{
    vec3  over_ = localUp(p);
    float up    = dot(r, over_);
    vec3  level = r - over_ * up;
    float turn  = atan(level.z, dot(level, vec3(-over_.y, over_.x, 0.0)));  // about the vertical
    // The skyline: hills, and the tops of the trees on them.
    float sharp = 1.0 - saturate(soft * 8.0);
    float hills = 0.05 + 0.16 * mix(0.5, valueNoise(vec2(turn * 3.1 + 11.0, 2.0)), 1.0 - 0.5 * saturate(soft * 2.0)) +
                  0.10 * mix(0.5, valueNoise(vec2(turn * 13.0, 5.0)), sharp) +
                  0.035 * mix(0.5, valueNoise(vec2(turn * 61.0, 9.0)), sharp);
    vec3  land  = habitat.ambientDown.rgb * 0.55 + habitat.ambientUp.rgb * 0.05;
    vec3  trees = habitat.ambientUp.rgb * mix(0.07, 0.16, saturate(up * 5.0)) + airLight() * 0.02;
    vec3  sky   = habitat.ambientUp.rgb * 0.95 + airLight() * 0.12;
    vec3  seen  = mix(land, trees, smoothstep(-0.06 - soft, 0.02 + soft, up));
    seen        = mix(seen, sky, smoothstep(-0.012 - soft, 0.012 + soft, up - hills));
    if (pointImages())
    {
        seen += airLight() * 1.2 * smoothstep(0.55, 1.0, r.z) * smoothstep(-0.03 - soft, 0.05 + soft, up - hills);
    }
    return seen + vec3(0.0010, 0.0011, 0.0014);
}

// ---- Stone -------------------------------------------------------------------------------------

// Water runs down a wall and leaves its tracks: 0..1, in streaks.
float streaks(float along, float y, float seed)
{
    float a = valueNoise(vec2(along * 1.9 + seed, y * 0.13));
    float b = valueNoise(vec2(along * 5.3 - seed, y * 0.31));
    return smoothstep(0.42, 0.85, 0.65 * a + 0.35 * b);
}

// Coursed stone, uv.y the height above the water.
void masonry(vec2 uv, vec3 up, vec3 p, inout Surface s)
{
    vec2  aa     = max(fwidth(uv), vec2(1e-3));
    float wobble = 0.05 * (valueNoise(uv * 0.9) - 0.5) + 0.015 * (valueNoise(uv * 5.0) - 0.5);
    float rowY   = (uv.y + wobble) / 0.36;
    float row    = floor(rowY);
    float width  = 0.55 + 0.38 * hash12(vec2(row, 3.7));
    float colX   = (uv.x + 0.02 * (valueNoise(uv * 4.0) - 0.5)) / width + hash12(vec2(row, 9.1)) * 7.0;
    // Some blocks are cut in two.
    float col    = floor(colX);
    vec2  in_    = vec2(fract(colX) * width, fract(rowY) * 0.36);
    float tone   = hash12(vec2(col, row));
    float far    = saturate(max(aa.x / 0.5, aa.y / 0.24) - 0.4);
    vec2  edge   = min(in_, vec2(width, 0.36) - in_);
    float joint  = 1.0 - min(smoothstep(0.004, 0.018 + aa.x, edge.x), smoothstep(0.004, 0.018 + aa.y, edge.y));
    joint        = mix(joint, 0.10, far);

    // Gneiss, some of it rusty and some nearly white.
    vec3 stone = mix(vec3(0.240, 0.228, 0.208), vec3(0.390, 0.370, 0.335), tone);
    stone      = mix(stone, vec3(0.280, 0.225, 0.165), 0.55 * step(0.80, hash12(vec2(col, row) + 17.0)));
    stone      = mix(stone, vec3(0.312, 0.295, 0.265), far);
    stone     *= 0.82 + 0.36 * fbm2(uv * vec2(7.0, 9.0));
    vec3 lime  = vec3(0.30, 0.285, 0.26) * 0.62;
    vec3 c     = mix(stone, lime, joint * 0.75);

    // The faces are roughly dressed: each leans its own way a little.
    vec3  side = normalize(cross(up, s.normal));
    float near = 1.0 - far;
    s.normal   = normalize(s.normal + near * (side * (0.16 * (hash12(vec2(col, row) + 5.0) - 0.5) +
                                                      0.25 * (valueNoise(uv * 11.0) - 0.5)) +
                                              up * (0.16 * (tone - 0.5) + 0.25 * (valueNoise(uv * 11.0 + 31.0) - 0.5))));

    // A century of weather: soot and water down from the string course, lime weeping from the
    // joints, and green where it never dries.
    float run  = streaks(uv.x, uv.y, 3.0);
    c         *= mix(1.0, 0.60, run * 0.75);
    float weep = streaks(uv.x * 0.7 + 40.0, uv.y, 11.0);
    c          = mix(c, vec3(0.38, 0.37, 0.34), 0.30 * weep * weep * (1.0 - run));
    float patch_ = fbm2(uv * vec2(0.55, 0.8) + 7.0);
    float low    = exp(-max(uv.y - 0.35, 0.0) / 0.85);
    float moss   = saturate(smoothstep(0.42, 0.72, patch_ + 0.42 * low) * (0.25 + 0.75 * low) + 0.35 * joint * low);
    c            = mix(c, mix(vec3(0.045, 0.060, 0.022), vec3(0.080, 0.095, 0.030), valueNoise(uv * 3.1)), moss * 0.85);
    // The tidemark: black with algae where the water laps.
    float lap = 1.0 - smoothstep(0.10, 0.42, uv.y + 0.10 * valueNoise(vec2(uv.x * 2.0, 1.0)));
    c         = mix(c, vec3(0.022, 0.024, 0.016), lap * 0.9);

    float damp = wetness() * mix(0.45, 1.0, saturate(run + low + 0.4 * patch_));
    s.albedo   = c * mix(1.0, 0.60, damp);
    s.gloss    = 0.35 * damp;
    s.round_   = 24.0;
}

// The ring of an arch: wedge-shaped blocks, uv.x round it.
void voussoirs(vec2 uv, inout Surface s)
{
    vec2  aa    = max(fwidth(uv), vec2(1e-3));
    float cell  = uv.x / 0.42;
    float tone  = hash12(vec2(floor(cell), 2.0));
    float d     = (0.5 - abs(fract(cell) - 0.5)) * 0.42;
    float joint = mix(1.0 - smoothstep(0.004, 0.016 + aa.x, d), 0.08, saturate(aa.x / 0.3 - 0.4));
    vec3  c     = mix(vec3(0.27, 0.26, 0.235), vec3(0.37, 0.355, 0.32), tone);
    c          *= 0.85 + 0.3 * fbm2(uv * 8.0);
    c           = mix(c, vec3(0.14, 0.13, 0.115), joint * 0.8);
    c          *= mix(1.0, 0.62, smoothstep(0.35, 0.8, valueNoise(uv * vec2(0.9, 0.6) + 4.0)));
    s.albedo    = c * mix(1.0, 0.62, wetness());
    s.gloss     = 0.22 * wetness();
    s.round_    = 24.0;
}

// The underside of an arch: courses along the barrel, dark with damp and white with lime.
void archSoffit(vec2 uv, inout Surface s)
{
    vec2  aa    = max(fwidth(uv), vec2(1e-3));
    float row   = uv.x / 0.34;
    float shift = hash12(vec2(floor(row), 5.0));
    float tone  = hash12(vec2(floor(row), floor(uv.y / 0.7 + shift * 3.0)));
    float d     = (0.5 - abs(fract(row) - 0.5)) * 0.34;
    float joint = mix(1.0 - smoothstep(0.004, 0.016 + aa.x, d), 0.09, saturate(aa.x / 0.24 - 0.4));
    vec3  c     = mix(vec3(0.17, 0.16, 0.145), vec3(0.26, 0.25, 0.225), tone);
    c           = mix(c, vec3(0.40, 0.39, 0.36), 0.6 * smoothstep(0.55, 0.8, fbm2(uv * vec2(1.7, 0.8))));
    c           = mix(c, vec3(0.05, 0.05, 0.04), 0.55 * joint);
    s.albedo    = c * mix(1.0, 0.65, wetness());
    s.gloss     = 0.2 * wetness();
    s.round_    = 16.0;
}

void coping(vec2 uv, float upward, inout Surface s)
{
    float aa    = max(fwidth(uv.x), 1e-3);
    float cell  = uv.x / 1.15;
    float tone  = hash12(vec2(floor(cell), 8.0));
    float joint = strokes(uv.x, 1.15, 0.008, aa);
    vec3  c     = mix(vec3(0.36, 0.35, 0.32), vec3(0.46, 0.44, 0.40), tone);
    c          *= 0.82 + 0.36 * fbm2(uv * 6.0);
    // Lichen, and moss in the joints of what faces up.
    c           = mix(c, vec3(0.30, 0.30, 0.17), 0.45 * smoothstep(0.62, 0.78, fbm2(uv * 3.0 + 9.0)));
    c           = mix(c, vec3(0.055, 0.070, 0.024), upward * 0.8 * smoothstep(0.55, 0.75, fbm2(uv * vec2(0.8, 2.2) + 2.0)));
    c           = mix(c, vec3(0.07, 0.065, 0.055), joint * 0.8);
    s.albedo    = c * mix(1.0, 0.70, wetness());
    s.gloss     = (0.25 + 0.5 * upward) * wetness();
    s.round_    = 40.0;
}

// ---- The track ---------------------------------------------------------------------------------

// The stones' colour by how far from the middle: brake dust and rust beside the rails, oil down the
// middle, clean stone out on the shoulders.
vec3 ballastColour(float across)
{
    float x = abs(across);
    vec3  c = mix(vec3(0.162, 0.155, 0.146), vec3(0.118, 0.090, 0.068), 0.85 * exp(-pow((x - 0.52) / 0.24, 2.0)));
    c       = mix(c, vec3(0.092, 0.080, 0.068), 0.65 * exp(-pow(x / 0.22, 2.0)));
    return c;
}

// One broken stone's colour by its number: granite, mostly grey, a few rusty, a few nearly black.
vec3 brokenStone(float number)
{
    float light = fract(number * 7.31);
    vec3  c     = vec3(0.62 + 0.72 * light);
    c           = mix(c, vec3(1.10, 0.92, 0.72) * (0.55 + 0.55 * light), step(0.86, number));
    return mix(c, vec3(0.50, 0.53, 0.58), step(number, 0.12));
}

// Where the ballast has thinned out: soil between the last stones.
const vec3 TRACKSIDE_SOIL = vec3(0.105, 0.088, 0.062);

// Crushed stone from its relief: near the eye the line of sight is followed down between the stones
// (parallax), each lies in the shade of its neighbours, and all of it fades into its own average.
// `along` and `across` are the ways uv runs, `rel` the point from the camera.
void ballast(vec2 uv, vec3 rel, vec3 p, inout Surface s)
{
    vec2  dx    = dFdx(uv);
    vec2  dy    = dFdy(uv);
    vec3  px    = dFdx(rel);
    vec3  py    = dFdy(rel);
    float turn  = sign(dx.x * dy.y - dx.y * dy.x);
    vec3  along = normalize((px * dy.y - py * dx.y) * turn);
    vec3  over_ = normalize((py * dx.x - px * dy.x) * turn);
    float minor = min(length(dx), length(dy));  // a pixel's smaller extent (m)
    vec3  view  = normalize(rel);

    // The relief repeats, so every sleeper's bay starts somewhere else in it. The joins lie under
    // the sleepers, and beyond their ends they wander.
    float wander = smoothstep(0.90, 1.05, abs(uv.y)) * 0.30 * (valueNoise(vec2(uv.y * 11.0, 3.0)) - 0.5);
    float bay    = floor((uv.x + wander) / SLEEPER_STEP);
    vec2  at     = uv / STONE_TILE + vec2(hash12(vec2(bay, 1.0)), hash12(vec2(bay, 2.0)));
    vec2  gx     = dx / STONE_TILE;
    vec2  gy     = dy / STONE_TILE;

    float deep  = 1.0 - smoothstep(0.004, 0.011, minor);
    float level = max(log2(minor / STONE_TILE * STONE_PIXELS), 0.0);
    float steep = max(-dot(view, s.normal), 0.16);
    if (deep > 0.0)
    {
        const int STEPS = 10;
        vec2  fall  = vec2(dot(view, along), dot(view, over_)) / steep * (STONE_RELIEF / STONE_TILE * deep / float(STEPS));
        float layer = 1.0;
        float is    = textureLod(stoneMap, at, level).b;
        float was   = is;
        for (int k = 0; k < STEPS && is < layer; ++k)
        {
            was    = is;
            at    += fall;
            layer -= 1.0 / float(STEPS);
            is     = textureLod(stoneMap, at, level).b;
        }
        // Between the last two layers, where the line of sight meets the stone.
        float under = is - layer;
        float above = layer + 1.0 / float(STEPS) - was;
        at         -= fall * (layer < 1.0 ? under / max(under + above, 1e-3) : 0.0);
    }
    vec4  stone  = textureGrad(stoneMap, at, gx, gy);
    float height = stone.b;
    vec2  lean   = stone.rg * 2.0 - 1.0;
    vec3  normal = normalize(along * lean.x + over_ * lean.y + s.normal * sqrt(max(1.0 - dot(lean, lean), 0.05)));

    // How finely one stone can still be told from the next.
    float apart  = 1.0 - smoothstep(0.010, 0.035, minor);
    float number = fract(stone.a + hash12(vec2(bay, 5.0)));
    vec3  c      = ballastColour(uv.y) * mix(vec3(0.97), brokenStone(number), apart);
    // Grain on their faces, and the dust that lies on whatever faces up.
    float grain  = 1.0 - smoothstep(0.0008, 0.0030, minor);
    c           *= 1.0 + grain * (0.55 * (valueNoise(at * STONE_TILE * 420.0) - 0.5) + 0.35 * (valueNoise(at * STONE_TILE * 150.0) - 0.5));
    float dusty  = saturate(dot(normal, s.normal)) * smoothstep(0.35, 0.95, height);
    c            = mix(c, vec3(0.170, 0.150, 0.125), 0.22 * dusty * (1.0 - smoothstep(1.0, 1.7, abs(uv.y))));
    // Patches tipped at different times, and streaks where water has run or oil has dripped.
    c           *= 0.78 + 0.44 * fbm2(uv * vec2(0.9, 1.7));
    // Out at the toe the stones thin out into the soil.
    float toe    = smoothstep(BED_TOE - 0.45, BED_TOE + 0.30, abs(uv.y) + 0.35 * (fbm2(uv * 3.1) - 0.5));
    c            = mix(c, TRACKSIDE_SOIL * (0.7 + 0.6 * fbm2(uv * 9.0)), toe * mix(0.6, 1.0 - smoothstep(0.35, 0.65, height), apart));

    s.normal = normalize(mix(s.normal, normal, mix(0.55, 1.0, apart)));
    s.open   = mix(0.72, 0.14 + 0.86 * smoothstep(0.10, 0.86, height), apart);
    if (deep > 0.0)
    {
        // The sun, looked for over the neighbours' heads.
        vec3  sun_ = beamDirection(p, int(shadow.params.y + 0.5));
        vec3  way  = vec3(dot(sun_, along), dot(sun_, over_), max(dot(sun_, s.normal), 0.12));
        vec2  rise = way.xy / way.z * (STONE_RELIEF / STONE_TILE);
        float over = 0.0;
        for (int k = 1; k <= 3; ++k)
        {
            float up = 0.17 * float(k);
            over     = max(over, textureLod(stoneMap, at + rise * up, level).b - height - up);
        }
        s.sunny = 1.0 - deep * smoothstep(0.0, 0.14, over);
    }
    else
    {
        s.sunny = mix(0.80, 1.0, 0.0);
    }
    s.sunny  = mix(0.80, s.sunny, max(deep, 0.0));
    s.albedo = c * mix(1.0, 0.58, wetness());
    s.gloss  = 0.30 * wetness();
    s.round_ = 30.0;
}

// A stone lying loose on the rest: uv.x its number, uv.y how far above the bed.
void looseStone(vec2 uv, vec3 local, inout Surface s)
{
    vec3 c   = ballastColour(local.x) * brokenStone(uv.x);
    c       *= 0.80 + 0.40 * valueNoise(local.xz * 130.0 + local.y * 90.0);
    s.albedo = c * mix(1.0, 0.58, wetness());
    s.open   = 0.30 + 0.70 * smoothstep(-0.012, 0.024, uv.y);
    s.gloss  = 0.30 * wetness();
    s.round_ = 30.0;
}

vec3 sleeperColour(float number)
{
    return vec3(0.205, 0.197, 0.182) * (0.82 + 0.3 * hash12(vec2(number, 1.0)));
}

// A concrete sleeper: uv.x along it and uv.y over it, both from its middle.
void sleeper(vec2 uv, float number, inout Surface s)
{
    float minor = min(length(dFdx(uv)), length(dFdy(uv)));
    float x     = abs(uv.x);
    vec3  c     = sleeperColour(number);
    vec2  at    = uv + vec2(number * 3.7, 0.0);
    c          *= 0.80 + 0.40 * fbm2(at * vec2(7.0, 11.0));
    // The stone in it shows where the skin has weathered away, with little holes between.
    float fine  = 1.0 - smoothstep(0.0012, 0.0045, minor);
    if (fine > 0.0)
    {
        float grit = valueNoise(at * 310.0);
        float hole = smoothstep(0.80, 0.90, valueNoise(at * 170.0 + 9.0));
        c         *= 1.0 + fine * (0.45 * (grit - 0.5) - 0.55 * hole);
        s.normal   = normalize(s.normal + fine * 0.10 * (vec3(grit, valueNoise(at * 310.0 + 40.0), 0.5) - 0.5));
    }
    // Rust from the plates runs over it, brake dust lies beside the rails and oil in the middle.
    float seat = exp(-pow(max(x - 0.5, 0.5 - x) / 0.13, 2.0));
    float run  = 0.45 + 0.75 * valueNoise(vec2(uv.x * 38.0 + number, uv.y * 6.0));
    c          = mix(c, vec3(0.100, 0.062, 0.038), saturate(0.72 * seat * run));
    c          = mix(c, vec3(0.060, 0.050, 0.042), 0.50 * exp(-x * x / 0.035) * fbm2(at * 9.0) * 1.6);
    // Its sides are in the dirt, and green on some where the water stands.
    float down = smoothstep(0.10, 0.17, abs(uv.y));
    c          = mix(c, vec3(0.085, 0.074, 0.060), 0.65 * down);
    c          = mix(c, vec3(0.060, 0.068, 0.030), 0.5 * smoothstep(0.62, 0.80, fbm2(at * vec2(2.0, 5.0) + 3.0)) * smoothstep(0.6, 0.9, x));
    s.open     = 1.0 - 0.55 * smoothstep(0.11, 0.20, abs(uv.y));
    s.albedo   = c * mix(1.0, 0.62, wetness());
    s.gloss    = 0.35 * wetness();
    s.round_   = 40.0;
}

// How much of a rail's length near u is a joint: the gap between two lengths, a few millimetres.
float railGap(float u, float aa)
{
    float from = u - 0.5 * SLEEPER_STEP;
    return stroke((fract(from / RAIL_LENGTH + 0.5) - 0.5) * RAIL_LENGTH, 0.004, aa);
}

// The top of a rail: uv.y across it, outward from its middle. The wheels keep a band of it bright;
// to either side it is the brown of old steel.
void railHead(vec2 uv, vec3 along, inout Surface s)
{
    float aa    = max(length(fwidth(uv.yy)), 5e-4);
    float edge  = 0.0025 * (valueNoise(vec2(uv.x * 2.3, 1.0)) - 0.5) + 0.0015 * (valueNoise(vec2(uv.x * 37.0, 2.0)) - 0.5);
    float band  = smoothstep(-0.021 - aa, -0.017 + aa, uv.y + edge) * (1.0 - smoothstep(0.013 - aa, 0.018 + aa, uv.y + edge));
    // Seen from farther off than its width can be, it is all one brightness.
    band        = mix(band, 0.52, saturate(aa / 0.030 - 0.5));
    vec3  old   = vec3(0.080, 0.058, 0.045) * (0.75 + 0.5 * valueNoise(uv * vec2(9.0, 300.0)));
    // Fine scratches along it, and here and there where a wheel has slipped.
    float fine  = 1.0 - smoothstep(0.0006, 0.0025, aa);
    float line  = valueNoise(vec2(uv.x * 3.0, uv.y * 1400.0)) - 0.5;
    s.normal    = normalize(s.normal + cross(along, s.normal) * (0.07 * line * fine * band));
    s.albedo    = mix(old, vec3(0.115, 0.113, 0.110) * (1.0 + 0.5 * line * fine), band);
    s.gloss     = mix(0.25 + 0.4 * wetness(), 1.0, band);
    s.metal     = mix(0.04, 0.50, band);
    s.round_    = mix(20.0, 160.0, band);
    float gap   = railGap(uv.x, max(fwidth(uv.x), 5e-4));
    s.albedo   *= 1.0 - 0.95 * gap;
    s.gloss    *= 1.0 - gap;
    s.open      = 1.0 - 0.9 * gap;
}

// Its sides: rust, dark under the head, and dust on the foot. uv.y the height from the rail head.
void railSide(vec2 uv, inout Surface s)
{
    vec3  c     = mix(vec3(0.066, 0.041, 0.028), vec3(0.098, 0.060, 0.038), valueNoise(uv * vec2(1.7, 45.0)));
    float flake = valueNoise(uv * vec2(90.0, 160.0));
    float minor = min(length(dFdx(uv)), length(dFdy(uv)));
    c          *= 1.0 + 0.5 * (flake - 0.5) * (1.0 - smoothstep(0.002, 0.008, minor));
    c           = mix(c, vec3(0.120, 0.098, 0.078), 0.55 * smoothstep(-0.115, -0.138, uv.y));
    c          *= 0.80 + 0.4 * valueNoise(vec2(uv.x * 0.8, 4.0));
    s.open      = mix(0.45, 1.0, smoothstep(0.0, 0.04, abs(uv.y + 0.062)));
    float gap   = railGap(uv.x, max(fwidth(uv.x), 5e-4));
    s.albedo    = c * (1.0 - 0.9 * gap);
    s.gloss     = 0.12 + 0.4 * wetness();
    s.round_    = 24.0;
}

// The spring clips, screws and plates on the sleepers, and the plates that join two rails.
void fastening(vec3 local, inout Surface s)
{
    float n  = valueNoise(local.xz * 95.0 + local.y * 60.0);
    s.albedo = mix(vec3(0.060, 0.040, 0.028), vec3(0.120, 0.078, 0.050), n);
    s.gloss  = 0.30 + 0.3 * wetness();
    s.metal  = 0.10;
    s.round_ = 24.0;
}

// The track drawn on its bed, for when its sleepers are a few pixels apart or less.
void trackBed(vec2 uv, inout Surface s)
{
    vec2  aa    = max(fwidth(uv), vec2(1e-3));
    vec3  c     = ballastColour(uv.y) * 0.97 * (0.78 + 0.44 * fbm2(uv * vec2(0.9, 1.7)));
    float under = strokes(uv.x, SLEEPER_STEP, 0.10, aa.x) * stroke(uv.y, 0.94, aa.y);
    c           = mix(c * 0.75, sleeperColour(floor(uv.x / SLEEPER_STEP + 0.5)), under * 0.92);
    s.albedo    = c * mix(1.0, 0.60, wetness());
    s.gloss     = 0.25 * wetness();
    s.round_    = 60.0;
}

void trackFar(vec2 uv, inout Surface s)
{
    float shoulder = smoothstep(1.3, 2.4, abs(uv.y));
    vec3  c        = mix(vec3(0.142, 0.130, 0.116), vec3(0.095, 0.098, 0.060), shoulder);
    s.albedo       = c * mix(1.0, 0.64, wetness());
    s.gloss        = 0.3 * wetness();
    s.metal        = 0.02;
    s.round_       = 20.0;
}

// ---- Trains ------------------------------------------------------------------------------------

// Must match car_layout in train_mesh.h.
const float SILL = 1.72, HEAD = 2.72, CAB_FROM = 5.5, NOSE_FROM = 6.55;

const vec3 TRAIN_RED   = vec3(0.330, 0.017, 0.013);
const vec3 TRAIN_CREAM = vec3(0.600, 0.545, 0.420);
const vec3 TRAIN_DARK  = vec3(0.022, 0.023, 0.026);

// The window nearest z along a car's side: how far z is from its middle, and half its width.
vec2 nearestWindow(float z, bool driving)
{
    vec2 best = vec2(z + 6.75, 0.62);  // the pair at the ends
    vec2 end  = driving ? vec2(z - 4.6, 0.62) : vec2(z - 6.75, 0.62);
    best      = abs(end.x) - end.y < abs(best.x) - best.y ? end : best;
    float bay = clamp(round((z + 3.0) / 2.0), 0.0, driving ? 2.0 : 3.0) * 2.0 - 3.0;
    vec2  mid = vec2(z - bay, 0.86);
    return abs(mid.x) - mid.y < abs(best.x) - best.y ? mid : best;
}

float doorAt(bool driving, int which) { return which == 0 ? -5.0 : (driving ? 2.9 : 5.0); }

// Glass along a car's side at (z, y): the distance to the nearest pane's edge, negative inside.
float paneDistance(vec2 at, bool driving)
{
    vec2  w = nearestWindow(at.x, driving);
    float d = roundBox(vec2(w.x, at.y - 0.5 * (SILL + HEAD)), vec2(w.y, 0.5 * (HEAD - SILL)), 0.11);
    for (int k = 0; k < 2; ++k)
    {
        float x = abs(at.x - doorAt(driving, k)) - 0.30;
        d       = min(d, roundBox(vec2(x, at.y - 1.985), vec2(0.22, 0.735), 0.09));
    }
    return d;
}

// How bright it is inside a train: by day a little light comes in, and after dark its own lamps.
vec3 insideLight()
{
    return habitat.ambientUp.rgb * 0.085 + airLight() * 0.02 + vec3(1.0, 0.80, 0.55) * mix(0.004, 0.034, lightsOn());
}

// What is seen through a pane of a car from outside: a room mapped behind the glass, with its
// seats, some of them taken, and the windows on its other side. All in the car's own frame.
vec3 carInside(vec3 at, vec3 ray, bool driving, float seed, vec3 outside)
{
    float side  = sign(at.x);
    vec3  o     = vec3(side * 1.22, at.yz);
    float tSide = 2.44 / max(-side * ray.x, 1e-3);
    float tUp   = ray.y > 0.0 ? (3.02 - o.y) / max(ray.y, 1e-3) : (1.0 - o.y) / min(ray.y, -1e-3);
    float t     = min(tSide, tUp);
    vec3  hit   = o + ray * t;
    vec3  room  = insideLight();
    vec3  c;
    if (t == tSide)
    {
        float pane = within(paneDistance(hit.zy, driving), 0.03);
        c          = mix(room * vec3(0.42, 0.40, 0.36), outside, pane);
    }
    else if (ray.y > 0.0)
    {
        float lamp = step(abs(abs(hit.x) - 0.68), 0.07);
        c          = room * (0.55 + 3.5 * lamp);
    }
    else
    {
        c = room * vec3(0.085, 0.09, 0.10);
    }
    // Seats stand back to back every two metres; see the first few planes of them the ray meets.
    float from = driving ? 2.1 : 4.1;
    float step_ = ray.z > 0.0 ? 1.0 : -1.0;
    for (int half_ = 0; half_ < 4; ++half_)
    {
        // Two planes to a pair: the seats' backs, and whoever sits in front of them.
        float back   = (floor((o.z * step_) * 0.5) + 1.0 + float(half_ / 2)) * 2.0 * step_;
        bool  people = half_ % 2 == 0;
        float z      = back - step_ * (people ? 0.36 : 0.10);
        float k      = (z - o.z) / (abs(ray.z) > 1e-3 ? ray.z : 1e-3 * step_);
        if (k <= 0.0 || k >= t || abs(back) > from)
        {
            continue;
        }
        vec3  q    = o + ray * k;
        float seat = abs(q.x) > 0.735 ? 0.96 : 0.51;  // window or aisle
        float dx   = abs(q.x) - seat;
        if (people)
        {
            vec2  who   = vec2(back + step_ * 0.3, sign(q.x) * seat);
            float taken = step(hash12(who * 3.1 + seed), 0.34);
            float h     = hash12(who + seed * 1.7);
            dx         += 0.05 * (h - 0.5);
            // Head and hair, neck, and shoulders that slope away under a coat.
            float tall  = 2.09 + 0.09 * fract(h * 7.0);
            float head  = length(vec2(dx, (q.y - tall) * 0.76)) - 0.082;
            float hair  = length(vec2(dx, (q.y - tall - 0.030) * 0.80)) - 0.096;
            float neck  = roundBox(vec2(dx, q.y - tall + 0.13), vec2(0.045, 0.08), 0.03);
            float slope = 1.90 - 1.1 * dx * dx / 0.20;
            float body  = max(roundBox(vec2(dx, q.y - 1.60), vec2(0.215, 0.32), 0.12), (q.y - slope) * 0.7);
            if (taken > 0.5 && min(min(head, hair), min(neck, body)) < 0.0)
            {
                vec3 coat = mix(vec3(0.035, 0.040, 0.060), vec3(0.16, 0.075, 0.050), fract(h * 3.0));
                coat      = h > 0.8 ? vec3(0.26, 0.24, 0.20) : coat;
                vec3 tone = mix(vec3(0.34, 0.21, 0.15), vec3(0.12, 0.065, 0.04), fract(h * 5.0));
                vec3 dark = mix(vec3(0.018, 0.013, 0.010), vec3(0.16, 0.10, 0.05), fract(h * 11.0) * fract(h * 11.0));
                // Seen from in front they have a face; from behind, only hair.
                bool face = step_ * (back - z) > 0.0 && head < 0.0 && q.y < tall + 0.045;
                return room * (body < 0.0 && head > 0.0 ? coat : (face ? tone * (0.75 + 0.5 * smoothstep(-0.08, 0.08, dx)) : (hair < 0.0 ? dark : tone)));
            }
        }
        else if (min(roundBox(vec2(dx, q.y - 1.80), vec2(0.205, 0.38), 0.05),
                     roundBox(vec2(dx, q.y - 2.20), vec2(0.15, 0.09), 0.05)) < 0.0)
        {
            return room * (q.y > 2.13 ? vec3(0.30, 0.03, 0.025) : vec3(0.05, 0.075, 0.14));
        }
    }
    return c;
}

// Glass in front of a view: keeps the view in s.glow, for the light in there is not the light here.
void glaze(vec3 behind, float amount, inout Surface s)
{
    s.albedo = mix(s.albedo, vec3(0.004), amount);
    s.glow   = mix(s.glow, behind * 0.80, amount);
    s.gloss  = mix(s.gloss, 1.0, amount);
    s.metal  = mix(s.metal, 0.13, amount);  // two panes, four faces, and a tint
    s.round_ = mix(s.round_, 900.0, amount);
}

// No two panes hang quite alike, so what they mirror breaks from one to the next.
void hang(float pane, vec3 along, vec3 up, inout Surface s)
{
    s.normal = normalize(s.normal + along * (0.030 * (hash12(vec2(pane, 1.0)) - 0.5)) +
                         up * (0.045 * (hash12(vec2(pane, 2.0)) - 0.5)));
}

// The painted side of a car, at `at` in its own frame and `at_` in the habitat's.
void carSide(vec3 at, vec3 at_, vec3 eye, uint tint, vec3 outside, inout Surface s)
{
    bool  driving = (tint & CAR_DRIVING) != 0u;
    float seed    = float(tint >> 8u);
    vec2  aa2     = max(fwidth(at.zy), vec2(2e-3));
    float aa      = max(aa2.x, aa2.y);
    float y       = at.y;
    float z       = at.z;

    vec3 paint = mix(TRAIN_RED, TRAIN_CREAM, saturate(0.5 + (y - 1.53) / aa2.y));
    paint      = mix(paint, TRAIN_CREAM, stroke(y - 1.33, 0.022, aa2.y));
    paint      = mix(paint, TRAIN_RED, stroke(y - 2.93, 0.055, aa2.y));
    // Doors are red from top to bottom, in two leaves.
    for (int k = 0; k < 2; ++k)
    {
        float dz   = z - doorAt(driving, k);
        float door = within(roundBox(vec2(dz, y - 1.90), vec2(0.66, 1.00), 0.05), aa);
        paint      = mix(paint, TRAIN_RED, door);
        float seam = max(stroke(dz, 0.008, aa2.x), stroke(abs(dz) - 0.66, 0.010, aa2.x)) *
                     step(abs(y - 1.90), 1.0);
        paint     *= 1.0 - 0.75 * seam;
        // The button, with its ring of light.
        float button = length(vec2(dz - 0.80, y - 1.62));
        paint        = mix(paint, vec3(0.45, 0.42, 0.05), within(button - 0.045, aa) * 0.9);
    }
    // Panels, and the number by the door.
    paint *= 1.0 - 0.35 * strokes(z, 4.1, 0.005, aa2.x) * step(y, 2.9);
    vec2  digits = vec2((z - (driving ? 0.9 : -3.6)) * sign(at.x) / 0.075, (y - 1.18) / 0.10);
    if (aa < 0.05 && abs(digits.x) < 3.0 && abs(digits.y) < 0.5)
    {
        vec2  cell = floor(vec2(digits.x, digits.y * 5.0 + 2.5));
        vec2  in_  = fract(vec2(digits.x, digits.y * 5.0 + 2.5));
        float ink  = step(0.45, hash12(cell + vec2(seed * 3.0, 0.0))) * step(0.2, in_.x);
        paint      = mix(paint, TRAIN_CREAM, 0.9 * ink);
    }
    // The solebar, and the dust the brakes throw up over it: even washed by the rain it is there.
    paint = mix(TRAIN_DARK, paint, saturate(0.5 + (y - 0.90) / aa2.y));
    float dust = exp(-max(y - 0.85, 0.0) / 0.22) * (0.35 + 0.65 * valueNoise(vec2(z * 1.3, y * 2.0)));
    paint = mix(paint, vec3(0.10, 0.085, 0.070), 0.45 * dust);
    s.albedo = paint;
    s.gloss  = mix(0.55, 0.85, wetness());
    s.metal  = 0.045;
    s.round_ = 260.0;

    float d      = paneDistance(at.zy, driving);
    float gasket = within(d - 0.035, aa);
    float pane   = within(d, aa);
    s.albedo     = mix(s.albedo, vec3(0.018), gasket);
    if (pane > 0.0)
    {
        // From far off a pane shows only how bright it is in there.
        vec3 view = at - eye;
        vec3 ray  = normalize(view);
        vec3 seen = aa < 0.35 ? carInside(at, ray, driving, seed, outside)
                              : insideLight() * mix(0.30, 0.75, lightsOn());
        glaze(seen, pane, s);
        if (pane > 0.5)
        {
            vec3 up = localUp(at_);
            hang(floor(z * 0.5) + seed * 17.0, normalize(cross(up, s.normal)), up, s);
        }
    }
}

// A driving car's nose: the windscreen in its black surround, the lamps, the number of the line.
void carNose(vec3 at, vec3 localNormal, uint tint, inout Surface s)
{
    float aa    = max(length(fwidth(at.xy)), 2e-3);
    vec3  paint = mix(TRAIN_RED, TRAIN_CREAM, saturate(0.5 + (at.y - 1.53) / aa));
    paint       = mix(paint, TRAIN_CREAM, stroke(at.y - 1.33, 0.022, aa));
    paint       = mix(paint, TRAIN_RED, stroke(at.y - 2.93, 0.055, aa));
    paint       = mix(TRAIN_DARK, paint, saturate(0.5 + (at.y - 0.90) / aa));
    s.albedo    = paint;
    s.gloss     = mix(0.55, 0.85, wetness());
    s.metal     = 0.045;
    s.round_    = 260.0;

    float front  = smoothstep(0.10, 0.22, localNormal.z);
    float mask   = within(roundBox(vec2(at.x, at.y - 2.28), vec2(1.24, 0.60), 0.24), aa) * front;
    float screen = within(roundBox(vec2(at.x, at.y - 2.20), vec2(1.10, 0.46), 0.18), aa) * front;
    s.albedo     = mix(s.albedo, vec3(0.010), mask);
    s.gloss      = mix(s.gloss, 1.0, mask);
    // The driver's desk and the wall behind, dimmer than the car behind them.
    vec3 behind  = insideLight() * mix(0.05, 0.22, smoothstep(1.85, 2.3, at.y)) *
                  (1.0 - 0.7 * within(length(vec2(at.x - 0.35, (at.y - 2.10) * 0.8)) - 0.16, aa + 0.02));
    glaze(behind, screen, s);
    s.albedo = mix(s.albedo, vec3(0.012),
                   screen * stroke(at.x + 0.25 * (at.y - 1.75) - 0.12, 0.012, aa) * step(at.y, 2.45));
    // Where it is going, in amber dots.
    vec2 sign_ = vec2(at.x, at.y - 2.765) / vec2(0.52, 0.065);
    if (max(abs(sign_.x), abs(sign_.y)) < 1.0 && front > 0.0)
    {
        vec2  dots = vec2(sign_.x * 28.0, sign_.y * 3.5);
        float on   = step(0.42, hash12(vec2(floor(dots.x * 0.5), floor(dots.y)))) *
                   step(0.3, fract(dots.x / 6.0));
        s.glow     = mix(s.glow, vec3(1.0, 0.42, 0.05) * mix(0.20, 0.045, lightsOn()) * on, front);
    }
    // Lamps: a pair low down and one over the windscreen, white in front and red behind.
    vec2  low    = vec2(abs(at.x) - 0.84, at.y - 1.16);
    float dLow   = roundBox(low, vec2(0.17, 0.085), 0.08);
    float dHigh  = length(vec2(at.x, at.y - 3.02)) - 0.075;
    float lens   = max(within(dLow, aa), within(dHigh, aa)) * front;
    // A lamp smaller than a pixel must not grow to fill it.
    float share  = saturate(0.035 / (aa * aa));
    float night  = lightsOn();
    s.albedo     = mix(s.albedo, (tint & CAR_RED_LAMPS) != 0u ? vec3(0.22, 0.015, 0.012) : vec3(0.35), lens);
    if ((tint & CAR_WHITE_LAMPS) != 0u)
    {
        s.glow += vec3(1.0, 0.93, 0.80) * (lens * share * mix(9.0, 1.4, night));
    }
    else if ((tint & CAR_RED_LAMPS) != 0u)
    {
        float inner = within(roundBox(low - vec2(0.07, 0.0), vec2(0.075, 0.06), 0.05), aa) * front;
        s.glow += vec3(1.0, 0.035, 0.015) * (inner * share * mix(3.0, 0.30, night));
    }
}

void carRoof(vec3 at, inout Surface s)
{
    float ribs = strokes(at.x, 0.22, 0.012, max(fwidth(at.x), 1e-3));
    // Pale: in here a roof is the side of a train most people see, from four kilometres overhead.
    vec3  c    = vec3(0.420, 0.415, 0.400) * (0.85 + 0.3 * fbm2(at.xz * vec2(3.0, 0.8)));
    c         *= 1.0 - 0.25 * ribs;
    c          = mix(c, vec3(0.14, 0.12, 0.10), 0.5 * valueNoise(at.xz * vec2(2.0, 0.5) + 3.0));
    s.albedo   = c * mix(1.0, 0.72, wetness());
    s.gloss    = 0.65 * wetness();
    s.round_   = 90.0;
}

void carWheel(vec2 uv, inout Surface s)
{
    float r  = length(uv);
    s.albedo = mix(vec3(0.045, 0.036, 0.030), vec3(0.30, 0.29, 0.28), step(0.86, r) * step(r, 1.5));
    s.albedo = r > 1.5 ? vec3(0.22) : s.albedo;
    s.albedo *= r < 0.24 ? 0.6 : 1.0;
    s.gloss  = 0.35 * wetness();
    s.metal  = step(0.86, r) * 0.35;
    s.round_ = 40.0;
}

// ---- Stations ----------------------------------------------------------------------------------

// Lamplight on the ground from the row of lamps along a platform: u along it, v in from its edge.
vec3 platformLamps(vec2 uv)
{
    float along = (fract(uv.x / LAMP_STEP) - 0.5) * LAMP_STEP;
    vec2  d     = vec2(along, uv.y - 2.4);
    float r2    = dot(d, d) + 3.95 * 3.95;
    return LAMPLIGHT * (0.030 * lightsOn() * pow(15.6 / r2, 2.0));
}

void paving(vec2 uv, vec3 local, inout Surface s)
{
    vec2  aa    = max(fwidth(uv), vec2(1e-3));
    float row   = floor(uv.y / 0.5);
    float shift = 0.5 * mod(row, 2.0);
    vec2  cell  = vec2(floor(uv.x / 0.75 + shift), row);
    float joint = max(strokes(uv.x + (shift - 0.5) * 0.75, 0.75, 0.005, aa.x), strokes(uv.y - 0.25, 0.5, 0.005, aa.y));
    vec3  c     = vec3(0.235, 0.228, 0.215) * (0.86 + 0.26 * hash12(cell)) * (0.85 + 0.3 * fbm2(uv * 5.0));
    c           = mix(c, vec3(0.06, 0.06, 0.05), 0.7 * joint);
    // The line not to stand beyond, and its ridges for a stick to find.
    float line  = stroke(uv.y - 0.72, 0.09, aa.y);
    c           = mix(c, vec3(0.62, 0.61, 0.57), 0.85 * line);
    float ridge = stroke(uv.y - 0.95, 0.10, aa.y);
    c          *= 1.0 - 0.25 * ridge * strokes(uv.y, 0.04, 0.008, aa.y);
    // Puddles in the low places.
    float pool  = smoothstep(0.52, 0.66, fbm2(uv * 0.55 + 3.0)) * wetness();
    s.albedo    = c * mix(1.0, 0.55, wetness());
    s.gloss     = mix(0.45 * wetness(), 1.0, pool);
    s.round_    = mix(60.0, 700.0, pool);
    s.glow      = s.albedo * platformLamps(uv);
}

void plaster(vec2 uv, inout Surface s)
{
    vec3 c   = vec3(0.555, 0.505, 0.400) * (0.90 + 0.16 * fbm2(uv * 0.8) + 0.06 * (valueNoise(uv * 14.0) - 0.5));
    c       *= mix(0.72, 1.0, smoothstep(0.4, 1.3, uv.y + 0.25 * valueNoise(vec2(uv.x * 2.0, 0.0))));
    s.albedo = c * mix(1.0, 0.86, wetness());
    s.gloss  = 0.08;
    s.glow   = s.albedo * LAMPLIGHT * 0.010 * lightsOn();
}

void boards(vec2 uv, vec3 tone, float width, inout Surface s)
{
    float aa   = max(fwidth(uv.x), 1e-3);
    float n    = floor(uv.x / width);
    vec3  c    = tone * (0.72 + 0.5 * hash12(vec2(n, 4.0)));
    c         *= 0.80 + 0.4 * valueNoise(vec2(uv.x * 40.0, uv.y * 2.0 + n * 7.0));
    c         *= 1.0 - 0.75 * strokes(uv.x, width, 0.006, aa);
    s.albedo   = c * mix(1.0, 0.75, wetness());
    s.gloss    = 0.12 * wetness();
    s.round_   = 20.0;
}

void slates(vec2 uv, inout Surface s)
{
    vec2  aa   = max(fwidth(uv), vec2(1e-3));
    float row  = floor(uv.y / 0.26);
    float x    = uv.x / 0.28 + 0.5 * mod(row, 2.0);
    float tone = hash12(vec2(floor(x), row));
    vec3  c    = mix(vec3(0.085, 0.090, 0.100), vec3(0.150, 0.152, 0.158), tone);
    float lap  = (1.0 - fract(uv.y / 0.26)) * 0.26;
    c         *= mix(1.0, 0.45, (1.0 - smoothstep(0.0, 0.03 + aa.y, lap)) * (1.0 - saturate(aa.y / 0.15)));
    c         *= 1.0 - 0.5 * strokes(uv.x + 0.14 * mod(row, 2.0), 0.28, 0.005, aa.x);
    c          = mix(c, vec3(0.06, 0.075, 0.030), 0.6 * smoothstep(0.55, 0.75, fbm2(uv * 0.9)));
    s.albedo   = c * mix(1.0, 0.70, wetness());
    s.gloss    = 0.7 * wetness();
    s.round_   = 70.0;
}

// A station clock: a white face, black strokes, and a red second hand with a disc on it.
void clockFace(vec2 uv, inout Surface s)
{
    float aa   = max(length(fwidth(uv)), 1e-3);
    float r    = length(uv);
    float turn = atan(uv.x, uv.y);  // clockwise from twelve
    vec3  c    = vec3(0.70);
    float hour = (fract(turn / (2.0 * PI) * 12.0 + 0.5) - 0.5) * 2.0 * PI / 12.0 * r;
    float mins = (fract(turn / (2.0 * PI) * 60.0 + 0.5) - 0.5) * 2.0 * PI / 60.0 * r;
    float ink  = max(stroke(hour, 0.035, aa) * step(0.68, r) * step(r, 0.93),
                     stroke(mins, 0.013, aa) * step(0.85, r) * step(r, 0.93));
    float now  = frame.time.y;
    vec3  at   = vec3(now / 43200.0, floor(now / 60.0) / 60.0, fract(now / 60.0)) * 2.0 * PI;
    for (int hand = 0; hand < 3; ++hand)
    {
        vec2  way   = vec2(sin(at[hand]), cos(at[hand]));
        float along = dot(uv, way);
        float off   = dot(uv, vec2(way.y, -way.x));
        vec3  size  = hand == 0 ? vec3(-0.22, 0.60, 0.050) : (hand == 1 ? vec3(-0.22, 0.88, 0.036) : vec3(-0.30, 0.58, 0.012));
        float on    = stroke(off, size.z, aa) * step(size.x, along) * step(along, size.y);
        if (hand == 2)
        {
            on = max(on, within(length(uv - way * 0.58) - 0.085, aa));
            c  = mix(c, vec3(0.55, 0.012, 0.012), on);
        }
        else
        {
            ink = max(ink, on);
            c   = hand == 1 ? mix(c, vec3(0.012), ink) : c;
        }
    }
    c        = mix(c, vec3(0.03), step(0.95, r));
    s.albedo = c;
    s.gloss  = 0.8;
    s.metal  = 0.04;
    s.round_ = 600.0;
    s.glow   = c * 0.030 * lightsOn();
}

// Everything above, by material. `local` is where on its mesh the point is and `eye` where the
// camera is in the mesh's frame; `rel` is p from the camera; `outside` is what a window on a car's far side would show.
Surface railwaySurface(uint material, vec2 uv, vec3 n, vec3 p, vec3 local, vec3 localNormal, vec3 eye,
                       uint tint, vec3 rel, vec3 outside)
{
    Surface s = Surface(vec3(0.2), n, 0.0, 0.03, 30.0, vec3(0.0), 1.0, 1.0);
    vec3    up = localUp(p);
    float   upward = smoothstep(0.55, 0.85, dot(n, up));
    float   night  = lightsOn();
    float   wet    = wetness();
    switch (material)
    {
        case STONES: ballast(uv, rel, p, s); break;
        case LOOSE_STONE: looseStone(uv, local, s); break;
        case FASTENING: fastening(local, s); break;
        case SLEEPER: sleeper(uv, float(tint >> 8u), s); break;
        case TRACK_BED: trackBed(uv, s); break;
        case TRACK_FAR: trackFar(uv, s); break;
        case RAIL_HEAD:
            railHead(uv, normalize(dFdx(rel) * dFdy(uv.y) - dFdy(rel) * dFdx(uv.y)), s);
            break;
        case RAIL_SIDE: railSide(uv, s); break;
        case MASONRY: masonry(uv, up, p, s); break;
        case VOUSSOIR: voussoirs(uv, s); break;
        case ARCH_SOFFIT: archSoffit(uv, s); break;
        case COPING: coping(uv, upward, s); break;
        case GIRDER:
            // Grey-green paint, rusting where the water sits.
            s.albedo = mix(vec3(0.072, 0.088, 0.080), vec3(0.120, 0.055, 0.028),
                           0.75 * smoothstep(0.60, 0.80, fbm2(uv * vec2(1.3, 5.0) + local.xz * 0.7)));
            s.gloss  = 0.25 + 0.45 * wet;
            s.round_ = 60.0;
            break;
        case GALVANISED:
            s.albedo = vec3(0.195, 0.200, 0.200) * (0.8 + 0.4 * valueNoise(uv * vec2(3.0, 9.0)));
            s.gloss  = 0.5;
            s.metal  = 0.10;
            break;
        case INSULATOR:
        {
            float shed = 0.5 + 0.5 * cos(uv.x * 2.0 * PI / 0.045);
            s.albedo   = mix(vec3(0.030, 0.016, 0.011), vec3(0.085, 0.038, 0.024), shed);
            s.gloss    = 0.9;
            s.metal    = 0.04;
            s.round_   = 300.0;
            break;
        }
        case CONCRETE:
            s.albedo = vec3(0.215, 0.208, 0.192) * (0.75 + 0.5 * fbm2(uv * 2.5)) *
                       mix(1.0, 0.7, streaks(uv.x, uv.y, 6.0)) * mix(1.0, 0.65, wet);
            s.gloss  = 0.25 * wet;
            break;
        case PAVING: paving(uv, local, s); break;
        case PLASTER: plaster(uv, s); break;
        case BOARDS: boards(uv, vec3(0.150, 0.082, 0.042), 0.16, s); break;
        case TIMBER: boards(uv.yx * 0.35, vec3(0.120, 0.066, 0.036), 5.0, s); break;
        case SLATES: slates(uv, s); break;
        case PANE:
        {
            // A lit room, no more than hinted at: curtains at the sides, a lamp, someone's desk.
            vec3 room = insideLight() * (0.18 + 0.5 * valueNoise(uv * vec2(2.2, 1.6) + floor(uv.x / 2.0) * 5.0));
            glaze(room, 1.0, s);
            break;
        }
        case SIGN_BLUE:
            s.albedo = vec3(0.012, 0.040, 0.165);
            s.gloss  = 0.8;
            s.metal  = 0.04;
            s.round_ = 300.0;
            s.glow   = s.albedo * 0.020 * night;
            break;
        case LETTERING:
            s.albedo = vec3(0.68);
            s.gloss  = 0.5;
            s.glow   = s.albedo * 0.020 * night;
            break;
        case CLOCK_FACE: clockFace(uv, s); break;
        case STATION_LAMP:
            s.albedo = vec3(0.55);
            s.glow   = LAMPLIGHT * 0.45 * night;
            break;
        case IRON:
            s.albedo = vec3(0.020, 0.034, 0.028);
            s.gloss  = 0.4 + 0.4 * wet;
            s.round_ = 80.0;
            break;
        case CAR_CAB: carNose(local, localNormal, tint, s); break;
        case CAR_ROOF: carRoof(local, s); break;
        case CAR_UNDER:
            s.albedo = vec3(0.038, 0.034, 0.031) * (0.7 + 0.6 * valueNoise(local.zy * 4.0 + local.x));
            s.gloss  = 0.3 * wet;
            break;
        case CAR_WHEEL: carWheel(uv, s); break;
        case CAR_KIT:
            s.albedo = vec3(0.215, 0.218, 0.222) * (0.8 + 0.4 * valueNoise(local.xz * 3.0));
            s.albedo *= 1.0 - 0.45 * strokes(local.z, 0.09, 0.02, max(fwidth(local.z), 1e-3)) * (1.0 - upward);
            s.gloss  = 0.5 * wet;
            break;
        case PANTOGRAPH:
            s.albedo = vec3(0.075, 0.075, 0.078);
            s.gloss  = 0.5;
            s.metal  = 0.10;
            break;
        case IN_WALL:
            s.albedo = vec3(0.50, 0.485, 0.44) * (local.y < 1.55 ? 0.75 : 1.0);
            break;
        case IN_TRIM: s.albedo = vec3(0.30, 0.30, 0.295); break;
        case IN_FLOOR: s.albedo = vec3(0.075, 0.08, 0.09) * (0.8 + 0.4 * hash12(floor(uv * 90.0))); break;
        case IN_SEAT:
            s.albedo = local.y > 2.12 ? vec3(0.30, 0.03, 0.025)
                                      : vec3(0.040, 0.062, 0.120) * (0.75 + 0.5 * hash12(floor(local.xy * 130.0) + floor(local.z * 130.0)));
            break;
        case IN_LAMP: s.glow = vec3(1.0, 0.86, 0.66) * mix(0.14, 0.12, night); break;
        default:
            if (tint != 0u && abs(local.z) > 8.5 && (tint & CAR_DRIVING) != 0u && local.z > 0.0)
            {
                carNose(local, localNormal, tint, s);  // the flat end of a car far away
            }
            else if (local.y > 3.03)
            {
                carRoof(local, s);
            }
            else
            {
                carSide(local, p, eye, tint, outside, s);
            }
            break;
    }
    return s;
}
