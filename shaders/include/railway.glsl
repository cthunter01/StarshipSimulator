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
const uint LOOSE_STONE = 53u, FASTENING = 54u, NUMBER_PLATE = 55u, CAR_CASE = 56u, BOGIE = 57u,
           SPRING = 58u, RUBBER = 59u, COIN = 60u;

// Bits of a train car's tint; must match GpuTransit.cpp. Above bit 8: a number of its own.
const uint CAR_WHITE_LAMPS = 4u, CAR_RED_LAMPS = 8u, CAR_DRIVING = 16u, CAR_DOOR_AWAY = 32u;

const float SLEEPER_STEP = 0.65;  // kSleeperStepM
const float LAMP_STEP    = 14.0;  // kPlatformLampM
const float RAIL_LENGTH  = 18.2;  // kRailSleepers of them
// The track's uv.x is short of its way along the line by so many of these (an instance's tint), so
// that it has digits to spare for a stone. The sleepers, the joints and the relief all fit into one
// a whole number of times; what does not is worked out from trackPlace.
const float TRACK_REPEAT = 145.6, REPEAT_SLEEPERS = 224.0;  // kTrackRepeatM, kRepeatSleepers
vec2 trackPlace(vec2 uv, uint repeats) { return vec2(uv.x + TRACK_REPEAT * float(repeats), uv.y); }
// Must match track_details.h.
const float STONE_TILE = 1.6, STONE_RELIEF = 0.050, STONE_PIXELS = 1024.0;
const float BED_TOE = 2.16, BED_END = 2.42;  // measured over the shoulder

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
    return (material >= STONES && material <= RAIL_SIDE) || material == LOOSE_STONE || material == FASTENING || material == COIN;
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

// What a rough or wet surface at p gives back from direction r: the far side of the habitat
// overhead, trees and hills along the horizon, the darker ground below, the glass end where the sun
// is. `soft` blurs it (in the same units as r).
vec3 glimmer(vec3 p, vec3 r, float soft)
{
    vec3  over_ = localUp(p);
    float up    = dot(r, over_);
    vec3  land  = habitat.ambientDown.rgb * 0.55 + habitat.ambientUp.rgb * 0.05;
    vec3  trees = habitat.ambientUp.rgb * mix(0.07, 0.16, saturate(up * 5.0)) + airLight() * 0.02;
    vec3  sky   = habitat.ambientUp.rgb * 0.95 + airLight() * 0.12;
    vec3  seen  = mix(land, trees, smoothstep(-0.06 - soft, 0.02 + soft, up));
    seen        = mix(seen, sky, smoothstep(-0.012 - soft, 0.012 + soft, up - 0.13));
    if (pointImages())
    {
        seen += airLight() * 0.8 * smoothstep(0.55, 1.0, r.z) * smoothstep(-0.03 - soft, 0.05 + soft, up - 0.13);
    }
    return seen + vec3(0.0010, 0.0011, 0.0014);
}

// Where a point of the land is on the maps.
vec2 mapAt(vec3 q)
{
    float u = textureLod(arcMap, vec2((q.z - landscape.extent.x) / (landscape.extent.y - landscape.extent.x), 0.5), 0.0).r;
    return heightUv(vec2(atan(q.y, q.x) / landscape.grid.w, u / landscape.grid.z));
}

// How far a point is above the ground under it, trees and all where `woods` say there are some.
float overGround(vec3 q, float woods)
{
    float u       = textureLod(arcMap, vec2((q.z - landscape.extent.x) / (landscape.extent.y - landscape.extent.x), 0.5), 0.0).r;
    float row     = u / landscape.grid.z;
    vec2  uv      = heightUv(vec2(atan(q.y, q.x) / landscape.grid.w, row));
    float groundR = textureLod(profileMap, profileUv(row), 0.0).y - decodeHeight(textureLod(heightMap, uv, 0.0).r);
    float above   = groundR - length(q.xy);
    if (woods > 0.0 && above < 16.0)
    {
        // Crowns of all heights, with gaps between them.
        float cover = textureLod(coverMap, uv, 1.0).r;
        vec2  plan  = vec2(atan(q.y, q.x) * habitat.shape.x, q.z);
        above -= woods * smoothstep(0.20, 0.60, cover) * (3.0 + 11.0 * valueNoise(plan / 5.5) + 3.0 * valueNoise(plan / 1.7));
    }
    return above;
}

// The colour of the land in a mirror: meadows and fields, woods, water, and the roofs and walls of
// a town. `spread` is how wide the mirror sees it (m), `above` how far over the ground.
vec3 mirroredLand(vec3 q, float spread, float above)
{
    vec2  uv    = mapAt(q);
    float lod   = clamp(log2(max(spread, 1.0) / (2.0 * landscape.grid.z)), 0.0, 8.0);
    vec4  cover = textureLod(coverMap, uv, lod);
    float shore = textureLod(shoreMap, uv, lod).r * SHORE_REACH;
    vec2  plan  = vec2(atan(q.y, q.x) * habitat.shape.x, q.z);
    // Fields: blocks of land cut unevenly, each its own green or gold.
    vec2  block = plan / vec2(74.0, 52.0);
    block.x    += hash12(vec2(floor(block.y), 4.0));
    float pick  = hash12(floor(block) + 3.0);
    float clear_ = 1.0 - saturate(spread / 40.0 - 0.3);
    vec3  field = pick < 0.45 ? vec3(0.080, 0.125, 0.040) : (pick < 0.70 ? vec3(0.125, 0.150, 0.055) : (pick < 0.86 ? vec3(0.185, 0.165, 0.080) : vec3(0.090, 0.068, 0.046)));
    vec3  land  = mix(vec3(0.090, 0.128, 0.046), field, 0.75 * clear_);
    land       *= 0.80 + 0.40 * mix(0.5, valueNoise(plan / 9.0), saturate(1.5 - spread / 9.0));
    // Woods and single trees, lit on their crowns and dark between them.
    float tree  = max(smoothstep(0.22, 0.65, cover.r), smoothstep(0.8, 2.0, above));
    float crown = mix(0.55, 0.25 + 0.75 * valueNoise(plan / 3.1), saturate(1.4 - spread / 4.0));
    land        = mix(land, vec3(0.044, 0.070, 0.022) * (0.45 + 1.1 * crown), tree);
    vec3 up     = localUp(q);
    vec3 direct = vec3(0.0);
    for (int i = 0; i < beamCount(); ++i)
    {
        direct += beamLight(q, up, i);
    }
    vec3 light = direct + ambientLight(q, up);
    vec3 lit   = land * (1.0 - 0.35 * habitat.weather.z) * light;
    vec3 water = habitat.ambientUp.rgb * 0.10 + skyGlassOpacity() * vec3(0.010, 0.022, 0.032);
    return mix(water, lit, max(smoothstep(-1.5 - spread, 1.5 + spread, shore), tree));
}

// What a mirror at p shows in direction r: the land curving up and over with its woods, fields and
// water, the far side through its air, and the bright ends or windows. `soft` blurs it (in the same
// units as r). Near a `true_` mirror the hills and the woods round about are looked for too, so
// that they slide along a train's windows as it goes by.
vec3 surroundings(vec3 p, vec3 r, float soft, bool true_)
{
    float travelled = 1e9;
    float above     = 0.0;
    if (true_)
    {
        // Along the ray in growing steps until it is in the ground or in a tree, then halved.
        float from = 0.0;
        float t    = 3.0;
        for (int k = 0; k < 13; ++k)
        {
            vec3 q = p + r * t;
            if (q.z <= landscape.extent.x || q.z >= landscape.extent.y || (torusTube() && !inTube(q)))
            {
                break;
            }
            if (overGround(q, 1.0) < 0.0)
            {
                float to = t;
                for (int i = 0; i < 4; ++i)
                {
                    float middle = 0.5 * (from + to);
                    bool  in_    = overGround(p + r * middle, 1.0) < 0.0;
                    to           = in_ ? middle : to;
                    from         = in_ ? from : middle;
                }
                travelled = to;
                above     = max(overGround(p + r * to, 0.0), 0.0);
                break;
            }
            from = t;
            t    = t * 1.42 + 1.0;
        }
    }
    vec3  q;
    vec3  light;
    if (travelled < 1e8)
    {
        q     = p + r * travelled;
        light = mirroredLand(q, travelled * max(soft, 0.002), above);
    }
    else
    {
        // Across to the far side, or out through an end or a window.
        float R    = sphericalHull() ? habitat.light.w : habitat.shape.x;
        vec3  o    = p;
        vec3  d    = r;
        if (torusTube())
        {
            // Near enough for a mirror: the tube as a straight one, bending with the ring.
            R = habitat.band.w;
            vec3 over_ = localUp(p);
            vec3 ring  = vec3(-over_.y, over_.x, 0.0);
            o = vec3(length(p.xy) - habitat.light.z, p.z, 0.0);
            d = vec3(-dot(r, over_), r.z, dot(r, ring));
        }
        float a    = sphericalHull() ? 1.0 : max(dot(d.xy, d.xy), 1e-5);
        float b    = sphericalHull() ? dot(o, d) : dot(o.xy, d.xy);
        float c    = (sphericalHull() ? dot(o, o) : dot(o.xy, o.xy)) - R * R;
        float t    = (-b + sqrt(max(b * b - a * c, 0.0))) / a;
        float end  = r.z > 0.0 ? habitat.strips.w : habitat.strips.z;
        float out_ = abs(r.z) > 1e-4 && !torusTube() && !sphericalHull() ? (end - p.z) / r.z : 1e9;
        t          = min(t, 6000.0);
        travelled  = min(t, out_);
        q          = p + r * travelled;
        float spread = travelled * max(soft, 0.004) + 1.0;
        float open_  = smoothstep(-1.0, 1.0, (t - out_) / spread);
        vec3  sky    = habitat.air.y > 0.0 ? skyGlass(q, r) : habitat.ambientUp.rgb * 0.5;
        if (pointImages() && !sphericalHull())
        {
            // The frames that hold the glass of an end: rings and spokes.
            float ring = length(q.xy);
            float bar  = max(strokes(ring, 50.0, 0.8, spread), strokes(atan(q.y, q.x) * ring, 2.0 * PI * ring / 24.0, 0.8, spread) * step(25.0, ring));
            sky       *= 1.0 + 0.25 * bar;
        }
        if (sphericalHull())
        {
            open_ = smoothstep(-1.0, 1.0, (abs(q.z) - habitat.strips.w) / spread);
        }
        else if (torusTube())
        {
            float psi = abs(atan(o.y + d.y * t, -(o.x + d.x * t)));
            open_     = 1.0 - smoothstep(1.45, 1.75, psi);
            sky       = mix(0.6 * sky + 0.4 * habitat.ambientUp.rgb, sky, 1.0 - smoothstep(habitat.shape.w - 0.03, habitat.shape.w + 0.03, psi));
            float bent = max(length(q.xy), 1.0);
            q.xy      *= (habitat.light.z + (open_ > 0.5 ? 0.0 : habitat.band.w - 1.0)) / bent;
        }
        else if (!pointImages())
        {
            float window = 1.0 - smoothstep(-spread, spread, windowEdge(q));
            sky          = open_ > 0.5 ? habitat.ambientUp.rgb * 0.5 : sky;
            open_        = max(open_, window);
        }
        light = open_ < 1.0 ? mix(mirroredLand(q, spread, 0.0), sky, open_) : sky;
    }
    // The air between, taken as thick as it is halfway.
    vec3 clear_ = exp(-extinction() * airDensity(0.5 * (p + q)) * travelled);
    return light * clear_ + airLight() * (1.0 - clear_) + vec3(0.0010, 0.0011, 0.0014);
}

// ---- Lettering ---------------------------------------------------------------------------------

// Five by seven dots to a letter, rows from the top, the left dot in the highest of a row's five
// bits: the upper four rows, then the lower three. Digits first, then R I N G L E.
const uint  LETTER_R = 10u, LETTER_I = 11u, LETTER_N = 12u, LETTER_G = 13u, LETTER_L = 14u, LETTER_E = 15u, BLANK = 16u;
const uvec2 GLYPHS[16] = uvec2[](
    uvec2(0x74631u, 0x462Eu), uvec2(0x23084u, 0x108Eu), uvec2(0x74422u, 0x111Fu), uvec2(0xF8882u, 0x062Eu),
    uvec2(0x11952u, 0x7C42u), uvec2(0xFC3C1u, 0x062Eu), uvec2(0x3221Eu, 0x462Eu), uvec2(0xF8444u, 0x2108u),
    uvec2(0x7462Eu, 0x462Eu), uvec2(0x7462Fu, 0x044Cu), uvec2(0xF463Eu, 0x5251u), uvec2(0x71084u, 0x108Eu),
    uvec2(0x8E6B3u, 0x4631u), uvec2(0x74617u, 0x462Fu), uvec2(0x84210u, 0x421Fu), uvec2(0xFC21Eu, 0x421Fu));

// Whether a letter has a dot at (column, row), rows from the top.
float dot_(uint letter, ivec2 at)
{
    if (letter >= BLANK || at.x < 0 || at.x > 4 || at.y < 0 || at.y > 6)
    {
        return 0.0;
    }
    uvec2 rows = GLYPHS[letter];
    uint  bit_ = at.y < 4 ? uint((3 - at.y) * 5 + (4 - at.x)) : uint((6 - at.y) * 5 + (4 - at.x));
    return float(((at.y < 4 ? rows.x : rows.y) >> bit_) & 1u);
}

// How far p (in dots) is from the stroke between two dots, if both are there.
float strokeFrom(uint letter, ivec2 a, ivec2 way, vec2 p)
{
    if (dot_(letter, a) * dot_(letter, a + way) < 0.5)
    {
        return 9.0;
    }
    vec2  ab = vec2(way);
    vec2  ap = p - vec2(a);
    return length(ap - ab * saturate(dot(ap, ab) / dot(ab, ab)));
}

// A painted letter: p from 0 to 1 across and up it, aa a pixel's size in the same units. Its dots
// are joined up into strokes of one width.
float painted(uint letter, vec2 p, float aa)
{
    vec2  at    = vec2(p.x * 5.0, (1.0 - p.y) * 7.0) - 0.5;
    ivec2 cell  = ivec2(floor(at));
    float least = 9.0;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 2; ++x)
        {
            ivec2 from = cell + ivec2(x, y);
            least      = min(least, strokeFrom(letter, from, ivec2(1, 0), at));
            least      = min(least, strokeFrom(letter, from, ivec2(0, 1), at));
            // Across a corner only where the strokes do not already go round it.
            if (dot_(letter, from + ivec2(1, 0)) + dot_(letter, from + ivec2(0, 1)) < 0.5)
            {
                least = min(least, strokeFrom(letter, from, ivec2(1, 1), at));
            }
            if (dot_(letter, from + ivec2(-1, 0)) + dot_(letter, from + ivec2(0, 1)) < 0.5)
            {
                least = min(least, strokeFrom(letter, from, ivec2(-1, 1), at));
            }
        }
    }
    return within(least - 0.52, aa * 7.0);
}

// The digit of a number at a place counted from its left, of `digits` in all.
uint digitOf(uint number, int place, int digits)
{
    for (int k = place + 1; k < digits; ++k)
    {
        number /= 10u;
    }
    return place < 0 || place >= digits ? BLANK : number % 10u;
}

// A number painted at p (0 to 1 across all of it and up it).
float paintedNumber(uint number, int digits, vec2 p, float aa)
{
    if (p.x < 0.0 || p.x >= 1.0 || p.y < 0.0 || p.y > 1.0)
    {
        return 0.0;
    }
    float x     = p.x * float(digits);
    int   place = int(x);
    return painted(digitOf(number, place, digits), vec2((fract(x) - 0.10) / 0.80, p.y), aa);
}

// Where the trains go: round and round. Amber dots on a dark board, `p` from 0 to 1 over it.
vec3 lineBoard(vec2 p, vec2 aa)
{
    const uint TEXT[11] = uint[](1u, BLANK, LETTER_R, LETTER_I, LETTER_N, LETTER_G, BLANK, LETTER_L, LETTER_I, LETTER_N, LETTER_E);
    vec2  grid   = vec2(68.0, 9.0);
    vec2  at     = vec2(p.x, 1.0 - p.y) * grid;
    float pixel  = max(aa.x * grid.x, aa.y * grid.y);
    // Dots smaller than a pixel run together into the shapes of the letters, instead of some of
    // them being missed.
    vec2  apart  = 0.27 * min(aa * grid, vec2(6.0, 4.0)) * smoothstep(0.4, 0.8, pixel);
    float on     = 0.0;
    for (int k = 0; k < 4; ++k)
    {
        ivec2 dots = ivec2(floor(at + apart * vec2(k % 2 == 0 ? -1.0 : 1.0, k < 2 ? -1.0 : 1.0))) - ivec2(1, 1);
        if (dots.x >= 0 && dots.x < 66)
        {
            on += 0.25 * dot_(TEXT[dots.x / 6], ivec2(dots.x % 6, dots.y));
        }
    }
    float round_ = mix(1.0 - smoothstep(0.34, 0.46, length(fract(at) - 0.5)), 0.55, saturate(pixel * 1.6 - 0.4));
    float edge   = step(0.0, p.x) * step(p.x, 1.0) * step(0.0, p.y) * step(p.y, 1.0);
    return vec3(1.0, 0.40, 0.045) * ((0.012 + 1.8 * on) * round_ * edge);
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
    vec3  c = mix(vec3(0.128, 0.125, 0.116), vec3(0.090, 0.073, 0.057), 0.85 * exp(-pow((x - 0.52) / 0.24, 2.0)));
    c       = mix(c, vec3(0.074, 0.064, 0.054), 0.65 * exp(-pow(x / 0.22, 2.0)));
    return c;
}

// One broken stone's colour by its number: granite, mostly grey, a few rusty, a few nearly black.
vec3 brokenStone(float number)
{
    float light = fract(number * 7.31);
    vec3  c     = vec3(0.62 + 0.72 * light);
    c           = mix(c, vec3(1.02, 0.88, 0.74) * (0.50 + 0.55 * light), step(0.88, number));
    return mix(c, vec3(0.50, 0.53, 0.58), step(number, 0.12));
}

// Where the ballast has thinned out: soil between the last stones.
const vec3 TRACKSIDE_SOIL = vec3(0.105, 0.088, 0.062);

// Crushed stone from its relief: near the eye the line of sight is followed down between the stones
// (parallax), each lies in the shade of its neighbours, and all of it fades into its own average.
// `along` and `over_` are the ways uv runs, `rel` the point from the camera.
void ballast(vec2 uv, uint repeats, vec3 rel, vec3 p, inout Surface s)
{
    vec2  place = trackPlace(uv, repeats);
    vec2  dx    = dFdx(uv);
    vec2  dy    = dFdy(uv);
    vec3  px    = dFdx(rel);
    vec3  py    = dFdy(rel);
    // Ahead is the way along which uv.y stays the same, and it grows to the left of that: so there is
    // no need of uv.x, which has few digits left for a pixel.
    vec3  face  = cross(px, py);
    float turn  = dot(face, s.normal) < 0.0 ? -1.0 : 1.0;
    vec3  along = (px * dy.y - py * dx.y) * turn;
    if (min(dot(face, face), dot(along, along)) > 1e-30)
    {
        face  = normalize(face * turn);
        along = normalize(along);
    }
    else
    {
        // Two pixels at one place: any way over the bed will do.
        face  = s.normal;
        along = normalize(cross(face, abs(face.z) < 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0)));
    }
    vec3  over_ = cross(face, along);
    float minor = min(length(dx), length(dy));  // a pixel's smaller extent (m)
    vec3  view  = normalize(rel);

    // The relief repeats, so every sleeper's bay starts somewhere else in it. The joins lie under
    // the sleepers, and beyond their ends they wander.
    float wander = smoothstep(0.90, 1.05, abs(uv.y)) * 0.30 * (valueNoise(vec2(uv.y * 11.0, 3.0)) - 0.5);
    float bay    = floor((uv.x + wander) / SLEEPER_STEP) + REPEAT_SLEEPERS * float(repeats);
    vec2  at     = uv / STONE_TILE + vec2(hash12(vec2(bay, 1.0)), hash12(vec2(bay, 2.0)));
    vec2  gx     = dx / STONE_TILE;
    vec2  gy     = dy / STONE_TILE;

    // The way down between them is left out where a pixel is as wide as they are deep.
    float fine  = highDetail() ? 1.6 : (lighterDetail() ? 0.75 : 1.0);
    float deep  = 1.0 - smoothstep(0.004 * fine, 0.011 * fine, minor);
    // A little blurred, or the upright sides of the stones would come out in rags.
    float level = max(log2(minor / STONE_TILE * STONE_PIXELS), 0.0) + 0.7;
    float steep = max(-dot(view, s.normal), 0.16);
    float hit   = 1.0;  // the height at which the line of sight meets a stone
    if (deep > 0.0)
    {
        // Fewer steps where the line of sight falls steeply through it, or little is left of it.
        float most  = highDetail() ? 26.0 : (lighterDetail() ? 8.0 : 14.0);
        int   steps = int(ceil(mix(4.0, most, sqrt(deep) * (1.0 - 0.65 * saturate(-dot(view, s.normal))))));
        vec2  fall  = vec2(dot(view, along), dot(view, over_)) / steep * (STONE_RELIEF / STONE_TILE * deep / float(steps));
        float layer = 1.0;
        float is    = textureLod(stoneMap, at, level).b;
        float was   = is;
        for (int k = 0; k < steps && is < layer; ++k)
        {
            was    = is;
            at    += fall;
            layer -= 1.0 / float(steps);
            is     = textureLod(stoneMap, at, level).b;
        }
        // Between the last two layers, where the line of sight meets the stone: halved twice, for
        // the stones' upright sides, then straight between what is left.
        if (layer < 1.0)
        {
            vec2  out_ = at - fall;
            float high = layer + 1.0 / float(steps);
            for (int k = 0; k < 3; ++k)
            {
                vec2  half_  = 0.5 * (at + out_);
                float middle = 0.5 * (layer + high);
                float there  = textureLod(stoneMap, half_, level).b;
                if (there < middle)
                {
                    out_ = half_;
                    high = middle;
                    was  = there;
                }
                else
                {
                    at    = half_;
                    layer = middle;
                    is    = there;
                }
            }
            float under = is - layer;
            float back  = saturate(under / max(under + high - was, 1e-3));
            at          = mix(at, out_, back);
            layer       = mix(layer, high, back);
        }
        hit = layer;
    }
    vec4  stone  = textureGrad(stoneMap, at, gx, gy);
    float height = mix(stone.b, hit, deep);
    // A stone's own number, unmixed with its neighbour's as long as a pixel is smaller than one of
    // the relief's.
    float own    = textureLod(stoneMap, (floor(at * STONE_PIXELS) + 0.5) / STONE_PIXELS, 0.0).a;
    stone.a      = mix(own, stone.a, saturate(level - 1.2));
    vec2  lean   = stone.rg * 2.0 - 1.0;
    vec3  normal = normalize(along * lean.x + over_ * lean.y + s.normal * sqrt(max(1.0 - dot(lean, lean), 0.05)));

    // How finely one stone can still be told from the next.
    float apart  = 1.0 - smoothstep(0.012, 0.050, minor);
    float number = fract(stone.a + hash12(vec2(bay, 5.0)));
    vec3  c      = ballastColour(uv.y) * mix(vec3(0.97), brokenStone(number), apart);
    // Grain on their faces, and the dust that lies on whatever faces up.
    float grain  = 1.0 - smoothstep(0.0008, 0.0030, minor);
    c           *= 1.0 + grain * (0.55 * (valueNoise(at * STONE_TILE * 420.0) - 0.5) + 0.35 * (valueNoise(at * STONE_TILE * 150.0) - 0.5));
    float dusty  = saturate(dot(normal, s.normal)) * smoothstep(0.35, 0.95, height);
    c            = mix(c, vec3(0.135, 0.118, 0.098), 0.30 * dusty * (1.0 - smoothstep(1.0, 1.7, abs(uv.y))));
    // Patches tipped at different times, and streaks where water has run or oil has dripped.
    c           *= 0.78 + 0.44 * fbm2(place * vec2(0.9, 1.7));
    // Stones too small to tell apart still make a rough grey, not a smooth one.
    float wide   = max(length(dx), length(dy));
    c           *= 1.0 + (1.0 - apart) * (0.80 * (valueNoise(place * 13.0) - 0.5) * (1.0 - smoothstep(0.03, 0.10, wide)) +
                                          0.34 * (valueNoise(place * 5.7 + 5.0) - 0.5) * (1.0 - smoothstep(0.07, 0.22, wide)));
    // Out at the toe they thin out: what lies between the last of them is the ground's own, and a
    // little soil at their feet.
    float thin = smoothstep(BED_TOE - 0.04, BED_END, abs(uv.y) + 0.24 * (fbm2(place * 3.1) - 0.5));
    if (thin > 0.0 && height < mix(0.22, 1.02, thin) - 0.5 * (1.0 - apart) * (1.0 - thin))
    {
        discard;
    }
    float foot = smoothstep(BED_TOE - 0.35, BED_TOE + 0.20, abs(uv.y));
    c          = mix(c, TRACKSIDE_SOIL * (0.7 + 0.6 * fbm2(place * 9.0)),
                     foot * mix(0.45, 0.9 - 0.9 * smoothstep(0.30, 0.72, height), apart));

    s.normal = normalize(mix(s.normal, normal, mix(0.55, 1.0, apart)));
    s.open   = mix(0.66, 0.14 + 0.86 * smoothstep(0.10, 0.86, height), apart);
    if (deep > 0.0)
    {
        // The sun, looked for over the neighbours' heads.
        vec3  sun_ = beamDirection(p, int(shadow.params.y + 0.5));
        vec3  way  = vec3(dot(sun_, along), dot(sun_, over_), max(dot(sun_, s.normal), 0.12));
        vec2  rise = way.xy / way.z * (STONE_RELIEF / STONE_TILE);
        float over = 0.0;
        int   looks = highDetail() ? 6 : 3;
        for (int k = 1; k <= looks; ++k)
        {
            float up = 0.51 * float(k) / float(looks);
            over     = max(over, textureLod(stoneMap, at + rise * up, level).b - height - up);
        }
        s.sunny = 1.0 - deep * smoothstep(0.0, 0.14, over);
    }
    s.sunny  = mix(0.74, s.sunny, deep);  // about a quarter of it stands in the shade of the rest
    s.albedo = c * mix(1.0, 0.58, wetness());
    s.gloss  = 0.30 * wetness();
    s.round_ = 30.0;
}

// A stone lying loose on the rest: uv.x its number, uv.y how far above the bed. away: how far off it
// is, of as far as such stones are drawn.
void looseStone(vec2 uv, vec3 local, vec3 up, float away, inout Surface s)
{
    vec3 c   = 1.12 * ballastColour(local.x) * brokenStone(uv.x);
    c       *= 0.80 + 0.40 * valueNoise(local.xz * 130.0 + local.y * 90.0);
    s.albedo = c * mix(1.0, 0.58, wetness());
    s.open   = 0.52 + 0.48 * smoothstep(-0.012, 0.020, uv.y);
    // Out on the grass there is only ground round it, and the light that comes back up from that.
    float alone = smoothstep(1.85, 2.15, abs(local.x));
    s.open      = mix(s.open, 1.15, alone);
    s.normal    = normalize(s.normal + 0.45 * alone * up);
    // Going under (transit.vert) they take on the bed's own shade, so that none is left as a dot.
    float under = smoothstep(0.40, 0.83, away);
    s.normal    = normalize(mix(s.normal, up, 0.75 * under));
    s.open      = mix(s.open, 0.72, under * (1.0 - alone));
    s.sunny     = mix(s.sunny, 0.80, under * (1.0 - alone));
    s.gloss  = 0.30 * wetness();
    s.round_ = 30.0;
}

vec3 sleeperColour(float number)
{
    return vec3(0.168, 0.160, 0.146) * (0.82 + 0.3 * hash12(vec2(number, 1.0)));
}

// A concrete sleeper: uv.x along it and uv.y over it, both from its middle.
void sleeper(vec2 uv, float number, inout Surface s)
{
    float minor = min(length(dFdx(uv)), length(dFdy(uv)));
    float x     = abs(uv.x);
    vec3  c     = sleeperColour(number);
    // Each its own patch of concrete; not from its whole number, or the grain of those far along the
    // line would come out in blocks for want of digits.
    vec2  at    = uv + vec2(mod(number, 128.0) * 3.7, 0.0);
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
void railHead(vec2 uv, uint repeats, vec3 along, inout Surface s)
{
    float x     = trackPlace(uv, repeats).x;
    float aa    = max(length(fwidth(uv.yy)), 5e-4);
    float edge  = 0.0025 * (valueNoise(vec2(x * 2.3, 1.0)) - 0.5) + 0.0015 * (valueNoise(vec2(x * 37.0, 2.0)) - 0.5);
    float band  = smoothstep(-0.021 - aa, -0.017 + aa, uv.y + edge) * (1.0 - smoothstep(0.013 - aa, 0.018 + aa, uv.y + edge));
    // Seen from farther off than its width can be, it is all one brightness.
    band        = mix(band, 0.52, saturate(aa / 0.030 - 0.5));
    vec3  old   = vec3(0.080, 0.058, 0.045) * (0.75 + 0.5 * valueNoise(vec2(x * 9.0, uv.y * 300.0)));
    // Fine scratches along it, and here and there where a wheel has slipped.
    float fine  = 1.0 - smoothstep(0.0006, 0.0025, aa);
    float line  = valueNoise(vec2(x * 3.0, uv.y * 1400.0)) - 0.5;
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
void railSide(vec2 uv, uint repeats, inout Surface s)
{
    vec2  place = trackPlace(uv, repeats);
    vec3  c     = mix(vec3(0.040, 0.030, 0.023), vec3(0.058, 0.041, 0.030), fbm2(place * vec2(6.0, 60.0)));
    float flake = valueNoise(place * vec2(90.0, 160.0));
    float minor = min(length(dFdx(uv)), length(dFdy(uv)));
    c          *= 1.0 + 0.5 * (flake - 0.5) * (1.0 - smoothstep(0.002, 0.008, minor));
    c           = mix(c, vec3(0.076, 0.065, 0.052), 0.55 * smoothstep(-0.115, -0.138, uv.y));
    c          *= 0.80 + 0.4 * valueNoise(vec2(place.x * 0.8, 4.0));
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
    s.albedo = mix(vec3(0.044, 0.032, 0.024), vec3(0.085, 0.060, 0.042), n);
    // What stands up off the plates is spring steel, darker and less rusty than they are.
    float up = step(-0.128, local.y) * step(0.043, abs(abs(local.x) - 0.5));
    s.albedo = mix(s.albedo, mix(vec3(0.046, 0.046, 0.047), vec3(0.090, 0.082, 0.073), n), 0.85 * up);
    s.gloss  = 0.30 + 0.25 * up + 0.3 * wetness();
    s.metal  = 0.10;
    s.round_ = 24.0;
}

// The track drawn on its bed, for when its sleepers are a few pixels apart or less.
void trackBed(vec2 uv, uint repeats, inout Surface s)
{
    vec2  aa    = max(fwidth(uv), vec2(1e-3));
    vec3  c     = ballastColour(uv.y) * 0.97 * (0.78 + 0.44 * fbm2(trackPlace(uv, repeats) * vec2(0.9, 1.7)));
    float under = strokes(uv.x, SLEEPER_STEP, 0.10, aa.x) * stroke(uv.y, 0.94, aa.y);
    c           = mix(c * 0.75, sleeperColour(floor(uv.x / SLEEPER_STEP + 0.5) + REPEAT_SLEEPERS * float(repeats)), under * 0.92);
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

const vec3 TRAIN_RED   = vec3(0.300, 0.013, 0.011);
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
vec3 carInside(vec3 at, vec3 ray, bool driving, float seed, vec3 p, vec3 view)
{
    float side  = sign(at.x);
    vec3  o     = vec3(side * 1.22, at.yz);
    float tSide = 2.44 / max(-side * ray.x, 1e-3);
    float tUp   = ray.y > 0.0 ? (2.975 - o.y) / max(ray.y, 1e-3) : (1.0 - o.y) / min(ray.y, -1e-3);
    float t     = min(tSide, tUp);
    vec3  hit   = o + ray * t;
    vec3  room  = insideLight();
    vec3  c;
    if (t == tSide)
    {
        // Out through the windows on the other side, or the wall between them.
        float pane = within(paneDistance(hit.zy, driving), 0.03);
        c          = room * vec3(0.42, 0.40, 0.36);
        c          = pane > 0.0 ? mix(c, surroundings(p, view, 0.004, false) * 0.72, pane) : c;
    }
    else if (ray.y > 0.0)
    {
        // Two rows of long lamps in a panelled ceiling.
        float along = abs(fract(hit.z / 1.5) - 0.5) * 1.5;
        float lamp  = step(abs(abs(hit.x) - 0.62), 0.075) * step(along, 0.62);
        float seam  = step(0.735, along) + step(abs(abs(hit.x) - 0.36), 0.012);
        c           = room * (0.62 - 0.30 * min(seam, 1.0) + 5.0 * lamp);
    }
    else
    {
        c = room * vec3(0.085, 0.09, 0.10);
    }
    // Poles from the floor to the ceiling beside the aisle, and a rail between their heads.
    for (int row = 0; row < 2; ++row)
    {
        float k = (side * (row == 0 ? 0.34 : -0.34) - o.x) / (abs(ray.x) > 1e-3 ? ray.x : -1e-3 * side);
        vec3  q = o + ray * k;
        if (k > 0.0 && k < t && (abs(fract(q.z * 0.5 + 0.5) - 0.5) * 2.0 < 0.020 || abs(q.y - 2.74) < 0.018))
        {
            c = room * vec3(1.05, 0.86, 0.30);
            t = k;
        }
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
    s.albedo = mix(s.albedo, vec3(0.003), amount);
    s.glow   = mix(s.glow, behind * 0.80, amount);
    s.gloss  = mix(s.gloss, 1.0, amount);
    s.metal  = mix(s.metal, 0.085, amount);  // two panes, four faces, and a tint
    s.round_ = mix(s.round_, 30000.0, amount);
}

// No two panes hang quite alike, and each is a little bent, so what they mirror breaks from one to
// the next. `across` is how far from a pane's middle, -1 to 1.
void hang(float pane, vec2 across, vec3 along, vec3 up, inout Surface s)
{
    s.normal = normalize(s.normal + along * (0.024 * (hash12(vec2(pane, 1.0)) - 0.5) + 0.007 * across.x) +
                         up * (0.030 * (hash12(vec2(pane, 2.0)) - 0.5) + 0.006 * across.y));
}

// The dust and rust a train carries low down.
const vec3 BRAKE_DUST = vec3(0.100, 0.081, 0.062);

// The livery at height y: red below, cream round the windows, a red line under the roof.
vec3 livery(float y, float aa)
{
    vec3 paint = mix(TRAIN_RED, TRAIN_CREAM, saturate(0.5 + (y - 1.53) / aa));
    paint      = mix(paint, TRAIN_CREAM, stroke(y - 1.33, 0.022, aa));
    paint      = mix(paint, TRAIN_RED, stroke(y - 2.93, 0.055, aa));
    return paint;
}

// The number painted on a car: the class, the train and the car in it.
uint fleetNumber(uint tint) { return 500u + ((tint >> 12u) % 10u) * 10u + ((tint >> 8u) & 15u); }

// What weather and brakes leave on paint: dust from the wheels thinning out upward, runs of rain
// below the windows, and a dull film over all of it. `u` runs along the car.
void weather(float u, float y, float aa, inout Surface s)
{
    float cloud = fbm2(vec2(u * 0.9, y * 1.6));
    float dust  = exp(-max(y - 0.80, 0.0) / 0.20) * (0.35 + 0.90 * cloud);
    // Streaks drawn out backward along the side by the wind of its running.
    dust       += 0.16 * smoothstep(1.55, 0.95, y) * smoothstep(0.45, 0.75, valueNoise(vec2(u * 0.7, y * 21.0)));
    float fine  = 1.0 - smoothstep(0.004, 0.020, aa);
    float run   = smoothstep(0.55, 0.90, valueNoise(vec2(u * 23.0, y * 0.7))) * smoothstep(0.95, 1.70, y) * smoothstep(1.80, 1.66, y) * fine;
    s.albedo    = mix(s.albedo, BRAKE_DUST, saturate(0.42 * dust));
    s.albedo   *= 1.0 - 0.16 * run - 0.07 * (cloud - 0.5);
    s.gloss    *= 1.0 - 0.75 * saturate(dust);
}

// The painted side of a car, at `at` in its own frame and `p` in the habitat's.
void carSide(vec3 at, vec3 p, vec3 eye, uint tint, vec3 rel, inout Surface s)
{
    bool  driving = (tint & CAR_DRIVING) != 0u;
    float seed    = float(tint >> 8u);
    vec2  aa2     = max(fwidth(at.zy), vec2(5e-4));
    float aa      = max(aa2.x, aa2.y);
    float y       = at.y;
    float z       = at.z;
    float side    = at.x > 0.0 ? 1.0 : -1.0;
    vec3  up      = localUp(p);
    vec3  along   = normalize(cross(up, s.normal));

    vec3  paint = livery(y, aa2.y);
    float open_ = 1.0;
    // Doors are red from top to bottom, in two leaves with rubber where they meet and all round,
    // standing back from the side (kDoorDeepM in train_mesh.cpp). They are drawn by themselves,
    // for they open, but `at` is where they are when shut.
    for (int k = 0; k < 2; ++k)
    {
        float dz   = z - doorAt(driving, k);
        float leaf = roundBox(vec2(dz, y - 1.85), vec2(0.66, 0.93), 0.01);
        float door = within(leaf, aa);
        paint      = mix(paint, TRAIN_RED, door);
        float seal = max(stroke(dz, 0.011, aa2.x) * door, within(abs(leaf + 0.012) - 0.012, aa));
        paint      = mix(paint, vec3(0.012), seal);
        open_     *= mix(1.0, 0.45 + 0.55 * smoothstep(0.0, 0.10, -leaf), door);
        // The button in its ring of light, and the yellow edge that says where the leaves part.
        float button = length(vec2(dz - 0.80, y - 1.62));
        paint        = mix(paint, vec3(0.030), within(button - 0.052, aa));
        paint        = mix(paint, vec3(0.42, 0.40, 0.05), within(abs(button - 0.036) - 0.008, aa));
        s.glow      += vec3(0.04, 0.30, 0.06) * (within(button - 0.022, aa) * mix(0.35, 0.10, lightsOn()));
    }
    // Panels: the seams between them, with the light caught on one edge of each.
    float seams = max(strokes(z - 0.02, 2.0, 0.0035, aa2.x) * step(2.80, y), strokes(z, 4.1, 0.0035, aa2.x) * step(y, 1.52));
    seams       = max(seams, stroke(y - 0.985, 0.003, aa2.y));
    paint      *= 1.0 - 0.60 * seams;
    // The solebar.
    paint = mix(TRAIN_DARK, paint, saturate(0.5 + (y - 0.90) / aa2.y));
    // The number, on the red by the middle of the car.
    vec2 plate = vec2(0.5 - (z - (driving ? 0.9 : -3.6)) * side / 0.40, (y - 1.075) / 0.185);
    paint      = mix(paint, TRAIN_CREAM, 0.95 * paintedNumber(fleetNumber(tint), 3, plate, aa / 0.185));
    s.albedo   = paint;
    s.open     = open_;
    s.gloss    = mix(0.70, 0.90, wetness());
    s.metal    = 0.030;
    s.round_   = 420.0;
    // Sheet metal is never flat: it bellies a little between its ribs.
    vec3 belly = gradientNoise(vec2(z * 0.85 + seed * 3.0, y * 1.5));
    s.normal   = normalize(s.normal + (along * belly.y + up * belly.z) * (0.0060 * (1.0 - smoothstep(0.02, 0.10, aa))));
    weather(z, y, aa, s);

    // Glass, set back in its rubber.
    vec3  ray    = normalize(at - eye);
    vec2  shift  = ray.zy / max(abs(ray.x), 0.08) * 0.014;
    float rim    = paneDistance(at.zy, driving);
    float d      = paneDistance(at.zy + shift, driving);
    float gasket = within(rim - 0.030, aa);
    float hole   = within(rim, aa);
    float pane   = min(within(d, aa), hole);
    s.albedo     = mix(s.albedo, vec3(0.014), gasket);
    s.gloss      = mix(s.gloss, 0.30, gasket);
    s.round_     = mix(s.round_, 60.0, gasket);
    s.open      *= mix(1.0, 0.55, hole);
    if (pane > 0.0)
    {
        vec2 w     = nearestWindow(z, driving);
        // From far off a pane shows only how bright it is in there.
        vec3 seen  = aa < 0.35 ? carInside(at, ray, driving, seed, p, normalize(rel))
                               : insideLight() * mix(0.30, 0.75, lightsOn());
        if ((tint & CAR_DOOR_AWAY) != 0u)
        {
            // An open door hangs in front of the car's side: that is what is behind its glass.
            seen = livery(y, aa2.y) * habitat.ambientUp.rgb * 0.30;
        }
        // The board behind the glass that says where it goes.
        float from = z + shift.x - (driving ? 1.0 : 3.0);
        vec2  sign_ = vec2(0.5 - from * side / 0.78, (y + shift.y - 2.555) / 0.105);
        if (abs(sign_.x - 0.5) < 0.52 && abs(sign_.y - 0.5) < 0.62)
        {
            seen = vec3(0.0025) + lineBoard(sign_, vec2(aa2.x / 0.78, aa2.y / 0.105)) * mix(0.55, 0.12, lightsOn());
        }
        // A black printed edge hides the glue.
        seen *= smoothstep(0.0, 0.030, -d);
        glaze(seen, pane, s);
        if (pane > 0.5)
        {
            hang(floor(z * 0.5) + seed * 17.0, vec2(w.x / max(w.y, 0.1), (y - 2.22) * 2.0), along, up, s);
        }
    }
}

// A driving car's nose: the windscreen in its black surround, the lamps, the number of the line.
void carNose(vec3 at, vec3 localNormal, uint tint, inout Surface s)
{
    float aa    = max(length(fwidth(at.xy)), 5e-4);
    vec3  paint = livery(at.y, aa);
    paint       = mix(TRAIN_DARK, paint, saturate(0.5 + (at.y - 0.90) / aa));
    paint      *= 1.0 - 0.60 * stroke(at.y - 0.985, 0.003, aa);
    float front  = smoothstep(0.10, 0.22, localNormal.z);
    // Its number between the lamps, and the lid over the coupler's gear.
    vec2 plate  = vec2(0.5 + at.x / 0.36, (at.y - 1.085) / 0.165);
    paint       = mix(paint, TRAIN_CREAM, 0.95 * front * paintedNumber(fleetNumber(tint), 3, plate, aa / 0.165));
    float lid   = roundBox(vec2(at.x, at.y - 1.10), vec2(0.42, 0.155), 0.04);
    paint      *= 1.0 - 0.55 * front * stroke(lid, 0.0035, aa);
    s.albedo    = paint;
    s.gloss     = mix(0.70, 0.90, wetness());
    s.metal     = 0.030;
    s.round_    = 420.0;
    weather(at.x * 1.7 + 40.0, at.y, aa, s);

    float mask   = within(roundBox(vec2(at.x, at.y - 2.28), vec2(1.24, 0.60), 0.24), aa) * front;
    float screen = within(roundBox(vec2(at.x, at.y - 2.20), vec2(1.10, 0.46), 0.18), aa) * front;
    s.albedo     = mix(s.albedo, vec3(0.008), mask);
    s.gloss      = mix(s.gloss, 1.0, mask);
    // The driver's desk and the wall behind, dimmer than the car behind them; the driver to one
    // side: a head, and shoulders in a light shirt.
    vec3  behind = insideLight() * mix(0.05, 0.24, smoothstep(1.85, 2.3, at.y));
    float head   = length(vec2(at.x - 0.35, (at.y - 2.21) * 0.82)) - 0.095;
    float torso  = roundBox(vec2(at.x - 0.35, at.y - 1.86), vec2(0.22, 0.20), 0.13);
    behind       = mix(behind, insideLight() * vec3(0.30, 0.33, 0.38), within(torso, aa + 0.01));
    behind       = mix(behind, insideLight() * vec3(0.30, 0.19, 0.14), within(head, aa + 0.01));
    behind       = mix(behind, insideLight() * 0.03, smoothstep(1.86, 1.82, at.y));
    glaze(behind, screen, s);
    // Two wipers at rest.
    for (int k = 0; k < 2; ++k)
    {
        float x    = at.x - (k == 0 ? -0.52 : 0.22);
        float arm  = stroke(x - 0.55 * (at.y - 1.72), 0.007, aa) * step(at.y, 2.28);
        float rub  = stroke(x - 0.55 * (at.y - 1.72) - 0.035, 0.012, aa) * step(1.86, at.y) * step(at.y, 2.42);
        float on   = screen * max(arm, rub);
        s.albedo   = mix(s.albedo, vec3(0.010), on);
        s.glow    *= 1.0 - on;
        s.gloss   *= 1.0 - 0.8 * on;
    }
    // Where it is going, in amber dots.
    vec2 sign_ = vec2(0.5 + at.x / 1.06, (at.y - 2.700) / 0.130);
    if (max(abs(sign_.x - 0.5), abs(sign_.y - 0.5)) < 0.5 && front > 0.0)
    {
        s.glow = mix(s.glow, lineBoard(sign_, vec2(aa / 1.06, aa / 0.130)) * mix(0.60, 0.13, lightsOn()), front);
    }
    // Lamps: a pair low down and one over the windscreen, white in front and red behind, each in a
    // bowl behind its glass.
    vec2  low    = vec2(abs(at.x) - 0.84, at.y - 1.16);
    float dLow   = roundBox(low, vec2(0.17, 0.085), 0.08);
    float dHigh  = length(vec2(at.x, at.y - 3.02)) - 0.075;
    float lens   = max(within(dLow, aa), within(dHigh, aa)) * front;
    float rim    = max(within(dLow - 0.022, aa), within(dHigh - 0.018, aa)) * front;
    s.albedo     = mix(s.albedo, vec3(0.012), rim);
    // A lamp smaller than a pixel must not grow to fill it.
    float share  = saturate(0.035 / (aa * aa));
    float night  = lightsOn();
    s.albedo     = mix(s.albedo, (tint & CAR_RED_LAMPS) != 0u ? vec3(0.22, 0.015, 0.012) : vec3(0.30), lens);
    s.gloss      = mix(s.gloss, 1.0, lens);
    // The bulbs are brighter than the bowls round them.
    float bulb   = max(exp(-dot(low, low) / 0.0022), exp(-dot(vec2(at.x, at.y - 3.02), vec2(at.x, at.y - 3.02)) / 0.0011));
    float glare  = mix(0.35 + 1.9 * bulb, 1.0, saturate(aa / 0.03));
    if ((tint & CAR_WHITE_LAMPS) != 0u)
    {
        s.glow += vec3(1.0, 0.93, 0.80) * (lens * share * glare * mix(6.0, 1.2, night));
    }
    else if ((tint & CAR_RED_LAMPS) != 0u)
    {
        float inner = within(roundBox(low - vec2(0.07, 0.0), vec2(0.075, 0.06), 0.05), aa) * front;
        s.glow += vec3(1.0, 0.035, 0.015) * (inner * share * mix(3.0, 0.30, night));
    }
}

// How much of the light from all round gets to a place under or beside a car: little in the middle
// and up against the floor. Bogies are measured from their own middle, which is near enough.
float besideCar(vec3 local)
{
    if (local.y > 0.80)
    {
        return 1.0;
    }
    float out_ = smoothstep(0.10, 1.20, abs(local.x));
    return mix(0.30, 1.0, out_) * mix(1.0, 0.70, smoothstep(0.48, 0.76, local.y) * (1.0 - smoothstep(1.15, 1.27, abs(local.x))));
}

// What hangs under a car, painted dark once: dust settles on whatever faces up, and is thrown at
// whatever is low down and near the wheels; oil keeps other places black.
void underneath(vec3 local, float upward, vec3 paint, inout Surface s)
{
    float cloud = valueNoise(local.zy * 4.0 + local.x * 3.0);
    float fine  = valueNoise(local.zy * 31.0 + local.x * 17.0);
    float dust  = saturate(0.30 + 0.45 * upward + 0.35 * smoothstep(0.62, 0.30, local.y) + 0.5 * (cloud - 0.5) + 0.25 * (fine - 0.5));
    s.albedo    = mix(paint * (0.75 + 0.5 * cloud), BRAKE_DUST * 0.80, dust * 0.62);
    s.albedo   *= mix(1.0, 0.72, smoothstep(0.55, 0.90, valueNoise(local.zy * vec2(46.0, 3.0) + 9.0)) * (1.0 - upward));
    s.gloss     = 0.10 + 0.3 * wetness();
    s.round_    = 24.0;
    s.open      = besideCar(local);
}

// A coil spring drawn on a cylinder: uv.x round it, uv.y up it.
void spring(vec2 uv, vec3 local, vec3 up, inout Surface s)
{
    underneath(local, 0.0, vec3(0.055, 0.052, 0.050), s);
    float aa    = max(fwidth(uv.y), 1e-4);
    float turn  = fract((uv.y + uv.x * 0.105) / 0.041) - 0.5;
    float show  = 1.0 - smoothstep(0.006, 0.018, aa);
    float wire  = smoothstep(0.40, 0.32, abs(turn));
    s.normal    = normalize(mix(s.normal, s.normal + up * (turn * 3.2), show * wire));
    s.albedo   *= mix(0.70, mix(0.10, 1.25, wire), show);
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

// uv is where on the wheel's disc a point is, in radii; beyond that it is the tread.
void carWheel(vec2 uv, vec3 local, inout Surface s)
{
    float r     = length(uv);
    float tread = step(1.5, r);
    float aa    = max(fwidth(r), 1e-3);
    // Only the tread and the edge it wears are bright; brake dust has browned the rest, darker
    // where grease has crept out from the axle.
    float worn  = max(tread, smoothstep(0.968 - aa, 0.968 + aa, r) * step(r, 1.5));
    float n     = valueNoise(local.zy * 14.0 + local.x * 9.0);
    vec3  dull  = mix(vec3(0.062, 0.045, 0.034), vec3(0.105, 0.074, 0.052), n);
    dull       *= mix(0.50, 1.0, smoothstep(0.30, 0.52, r));
    s.albedo    = mix(dull, vec3(0.135, 0.130, 0.125), worn);
    s.gloss     = mix(0.15 + 0.35 * wetness(), 0.9, worn);
    s.metal     = mix(0.04, 0.42, worn);
    s.round_    = mix(24.0, 130.0, worn);
    s.open      = besideCar(vec3(local.x * 1.35, local.yz));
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
// camera is in the mesh's frame; `rel` is p from the camera.
Surface railwaySurface(uint material, vec2 uv, vec3 n, vec3 p, vec3 local, vec3 localNormal, vec3 eye,
                       uint tint, vec3 rel)
{
    Surface s = Surface(vec3(0.2), n, 0.0, 0.03, 30.0, vec3(0.0), 1.0, 1.0);
    vec3    up = localUp(p);
    float   upward = smoothstep(0.55, 0.85, dot(n, up));
    float   night  = lightsOn();
    float   wet    = wetness();
    switch (material)
    {
        case STONES: ballast(uv, tint, rel, p, s); break;
        case LOOSE_STONE: looseStone(uv, local, up, length(rel) / float(tint & 255u), s); break;
        case FASTENING: fastening(local, s); break;
        case SLEEPER: sleeper(uv, float(tint >> 8u), s); break;
        case TRACK_BED: trackBed(uv, tint, s); break;
        case TRACK_FAR: trackFar(uv, s); break;
        case RAIL_HEAD:
            railHead(uv, tint, normalize(dFdx(rel) * dFdy(uv.y) - dFdy(rel) * dFdx(uv.y)), s);
            break;
        case RAIL_SIDE: railSide(uv, tint, s); break;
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
        case CAR_UNDER: underneath(local, upward, vec3(0.042, 0.041, 0.040), s); break;
        case BOGIE: underneath(local, upward, vec3(0.105, 0.106, 0.108), s); break;
        case CAR_CASE:
            // Painted grey, with soot where it breathes.
            underneath(local, upward, vec3(0.088, 0.090, 0.092), s);
            s.albedo *= 1.0 - 0.16 * smoothstep(0.35, 0.85, fbm2(vec2(local.z * 9.0, local.y * 5.0)));
            break;
        case SPRING: spring(uv, local, up, s); break;
        case COIN:
        {
            // Rolled out thin and bright; what was struck on it is smeared the way the wheels went.
            float aa   = max(fwidth(uv.y), 1e-3);
            float r    = length(uv);
            float ink  = painted(1u, uv * vec2(0.85, 0.50) + 0.5, 0.5 * aa) * step(abs(uv.x), 0.55) * step(abs(uv.y), 0.95);
            float rim  = smoothstep(0.80, 0.86, r);
            float worn = valueNoise(uv * vec2(9.0, 1.6) + 3.0);
            s.albedo   = vec3(0.42, 0.24, 0.085) * (0.75 + 0.5 * worn) * mix(1.0, 0.45, max(ink * 0.8, rim * 0.6));
            s.gloss    = 1.0;
            s.metal    = 0.45;
            s.round_   = 160.0;
            break;
        }
        case RUBBER:
            s.albedo = vec3(0.040, 0.040, 0.041) * (0.8 + 0.4 * valueNoise(local.zy * 9.0 + local.x * 5.0));
            s.albedo = mix(s.albedo, BRAKE_DUST * 0.6, 0.25 * upward);
            s.gloss  = 0.35;
            s.round_ = 14.0;
            s.open   = besideCar(local);
            break;
        case NUMBER_PLATE:
        {
            // White enamel with a black edge; chipped, and rusty where it is.
            float number = floor(uv.x / 10.0);
            vec2  at     = vec2((uv.x - number * 10.0) / 9.0, uv.y);
            float aa     = max(fwidth(uv.y), 1e-3);
            float edge   = -roundBox(at - 0.5, vec2(0.5), 0.06);
            vec2  in_    = (at - vec2(0.10, 0.20)) / vec2(0.80, 0.60);
            // From too far off to read it, the number is only a grey patch.
            float blur   = smoothstep(0.07, 0.16, aa);
            float digits = mix(blur < 1.0 ? paintedNumber(uint(number), 3, in_, aa / 0.6) : 0.0, 0.32 * within(roundBox(in_ - 0.5, vec2(0.5), 0.1), aa), blur);
            float ink    = max((1.0 - smoothstep(0.035, 0.035 + aa, edge)) * (1.0 - 0.6 * blur), digits);
            s.albedo     = mix(vec3(0.62, 0.61, 0.57), vec3(0.015), ink);
            float chip   = smoothstep(0.72, 0.78, valueNoise(at * vec2(13.0, 9.0) + number));
            s.albedo     = mix(s.albedo, vec3(0.110, 0.050, 0.025), chip * smoothstep(0.25, 0.0, edge));
            s.gloss      = 0.8;
            s.metal      = 0.04;
            s.round_     = 300.0;
            break;
        }
        case CAR_WHEEL: carWheel(uv, local, s); break;
        case CAR_KIT:
        {
            // Louvres in the sides of the boxes on the roof, dark behind their slats.
            float tone = 0.80 + 0.4 * fbm2(vec2(local.z * 1.3, local.y * 5.0 + local.x * 2.0));
            s.albedo   = vec3(0.225, 0.226, 0.226) * tone;
            vec2  aa   = max(fwidth(uv), vec2(1e-3));
            float grid = roundBox(vec2((fract(uv.x / 0.58 + 0.5) - 0.5) * 0.58, uv.y), vec2(0.235, 0.072), 0.012);
            float in_  = within(grid, max(aa.x, aa.y)) * (1.0 - upward);
            float slat = mix(strokes(uv.y, 0.024, 0.0075, aa.y), 0.6, saturate(aa.y / 0.016 - 0.5));
            s.albedo   = mix(s.albedo, mix(vec3(0.150), vec3(0.018), slat), in_);
            s.albedo   = mix(s.albedo, vec3(0.090, 0.080, 0.068), 0.45 * smoothstep(0.02, -0.12, uv.y) * (1.0 - upward));
            s.gloss    = 0.12 + 0.5 * wet;
            break;
        }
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
                carSide(local, p, eye, tint, rel, s);
            }
            break;
    }
    return s;
}
