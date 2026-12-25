// The ground close up and from four kilometres away: meadows, fields that fit the land they are on,
// mountainsides, and the stony shore, gravel path and puddles round a drawn lake. Include
// habitat.glsl, landscape.glsl, noise.glsl and terrain_colors.glsl first.
#include "stone_color.glsl"
#include "meadow.glsl"
#include "shore_edge.glsl"

// How the ground changes from this pixel to the next. A derivative means nothing inside a branch that
// the pixel beside this one does not take, and much of the ground is worked out only where it
// shows, so main() takes them all first, with measureGround.
struct GroundStep
{
    vec2  uvX;  // the metres round and along, to the next pixel across and to the next one down
    vec2  uvY;
    vec2  shore;      // the distance to the shore, likewise (across, down)
    float footprint;  // how much ground a pixel covers (m)
    float level;      // how nearly level the drawn surface lies: 1 flat, 0 upright
};
GroundStep groundStep;

void measureGround(vec2 uv, vec3 p, float shore)
{
    vec3 face            = cross(dFdx(p), dFdy(p));
    groundStep.uvX       = dFdx(uv);
    groundStep.uvY       = dFdy(uv);
    groundStep.shore     = vec2(dFdx(shore), dFdy(shore));
    groundStep.footprint = length(fwidth(uv));
    groundStep.level     = abs(dot(face, localUp(p))) / max(length(face), 1e-12);
}

// What a piece of ground is made of, for lighting.
struct Ground
{
    vec3  albedo;
    vec2  slope;   // small-scale relief: d(height) / d(uv), for the normal
    float gloss;   // 0 matt .. 1 a film of water
    float puddle;  // 1 where water lies on it, flat and mirror-like
    float shade;   // light that small-scale relief keeps out (1: none)
};

// June after rain: greens that lean toward yellow or blue, some hay and barley, little bare soil.
vec3 farmColor(float pick, float shade)
{
    const vec3 PASTURE = vec3(0.098, 0.148, 0.046);
    const vec3 HAY     = vec3(0.150, 0.172, 0.062);
    const vec3 CLOVER  = vec3(0.072, 0.130, 0.048);
    const vec3 BARLEY  = vec3(0.225, 0.198, 0.092);
    const vec3 MAIZE   = vec3(0.084, 0.138, 0.042);
    const vec3 EARTH   = vec3(0.092, 0.068, 0.046);
    const vec3 STUBBLE = vec3(0.150, 0.126, 0.074);
    vec3 color = pick < 0.34   ? PASTURE
                 : pick < 0.52 ? HAY
                 : pick < 0.66 ? CLOVER
                 : pick < 0.78 ? BARLEY
                 : pick < 0.88 ? MAIZE
                 : pick < 0.94 ? EARTH
                               : STUBBLE;
    return color * (0.86 + 0.28 * shade);
}

// Fields of many sizes: big blocks of land split again and again at uneven places, the way farms
// are inherited. Returns the field's random number (x), another one (y), the distance to its nearest
// edge in metres (z) and to the nearest edge of the whole block, where the lanes run (w).
vec4 fieldAt(vec2 p, float round, out float along)
{
    const vec2 BLOCK = vec2(430.0, 390.0);
    vec2  size  = BLOCK;
    float count = max(floor(round / BLOCK.x + 0.5), 1.0);
    if (round > 0.0)
    {
        size.x = round / count;  // a whole number of blocks round the axis
    }
    // Each row of blocks is shifted, so no lane runs on for ever.
    vec2  cell = p / size;
    float row  = floor(cell.y);
    cell.x += hash12(vec2(row, 4.7));
    vec2  id    = floor(cell);
    vec2  local = fract(cell) * size;
    id.x        = round > 0.0 ? mod(id.x, count) : id.x;
    vec2  low   = vec2(0.0);
    vec2  high  = size;
    float lane  = min(min(local.x, size.x - local.x), min(local.y, size.y - local.y));
    float edge  = lane;
    float seed  = hash12(id + 0.5);
    bool  tall  = seed < 0.5;
    for (int i = 0; i < 4; ++i)
    {
        vec2 span = high - low;
        // Split the longer side, not always, and never into strips too thin to turn a tractor in.
        tall = span.x > span.y * 1.25 ? true : (span.y > span.x * 1.25 ? false : !tall);
        float length = tall ? span.x : span.y;
        if (length < 120.0 || (i > 1 && hash12(vec2(seed * 91.7, float(i))) < 0.35))
        {
            break;
        }
        float cut = (tall ? low.x : low.y) + length * mix(0.32, 0.68, hash12(vec2(seed * 37.3, float(i) + 0.5)));
        float at  = tall ? local.x : local.y;
        edge      = min(edge, abs(at - cut));
        bool over = at > cut;
        if (tall)
        {
            low.x  = over ? cut : low.x;
            high.x = over ? high.x : cut;
        }
        else
        {
            low.y  = over ? cut : low.y;
            high.y = over ? high.y : cut;
        }
        seed = hash12(vec2(seed * 53.1 + (over ? 0.37 : 0.11), float(i) + 2.5));
    }
    along = (high.x - low.x) > (high.y - low.y) ? 0.0 : 1.0;  // which way it is ploughed
    return vec4(seed, hash12(vec2(seed * 71.9, 3.1)), edge, lane);
}

// Eight random numbers for a cell of a grid, from integers: the same however large its numbers are.
void cellRandom(vec2 cell, out vec4 a, out vec4 b)
{
    uvec2 v = uvec2(ivec2(cell));
    uint  h = v.x * 0x8DA6B343u ^ v.y * 0xD8163841u;
    h       = (h ^ (h >> 15u)) * 0x2C1B3C6Du;
    h       = (h ^ (h >> 12u)) * 0x297A2D39u;
    h ^= h >> 15u;
    uint  g = (h ^ 0x9E3779B9u) * 0x85EBCA6Bu;
    g ^= g >> 14u;
    a = vec4(uvec4(h, h >> 8u, h >> 16u, h >> 24u) & 255u) / 255.0;
    b = vec4(uvec4(g, g >> 8u, g >> 16u, g >> 24u) & 255u) / 255.0;
}

// How one looks at the ground at a spot, and how the sun does: metres aside for each metre up,
// round the axis and along the profile.
struct Slant
{
    vec2 eye;
    vec2 sun;
};

Slant slantAt(vec3 p)
{
    vec3  up     = localUp(p);
    vec3  round  = vec3(up.y, -up.x, 0.0);
    vec3  eye    = normalize(frame.cameraPosition.xyz - p);
    Slant slant  = Slant(vec2(dot(eye, round), eye.z) / max(dot(eye, up), 0.12), vec2(0.0));
    float most   = 0.0;
    for (int i = 0; i < beamCount(); ++i)
    {
        if (habitat.beams[i].w > most)
        {
            vec3 sun  = beamDirection(p, i);
            most      = habitat.beams[i].w;
            slant.sun = vec2(dot(sun, round), sun.z) / max(dot(sun, up), 0.35);
        }
    }
    return slant;
}

// What one sees of a scatter of stones.
struct Stones
{
    float seen;   // how much of the pixel a stone covers
    float pick;   // random numbers for its looks
    float grey;
    vec2  on;     // where on it, in its own axes (stone sizes)
    vec2  slope;  // of its surface: d(height) / d(uv)
    float open;   // how much light reaches it here, low down between its neighbours
    float bed;    // and how much the ground beside it
};

// Stones of about `size` metres, half bedded in the ground: each an ellipsoid that the line of sight
// is met with, so that they stand up from the ground, hide one another and throw shadows, though
// the ground is flat. many: the share of places that have one. wide: whether to look for them far
// enough to all sides to see them from low down, which costs twice as much.
Stones stonesAt(vec2 uv, float size, float many, float footprint, Slant slant, bool wide)
{
    Stones s = Stones(0.0, 0.0, 0.0, vec2(0.0), vec2(0.0), 1.0, 1.0);
    if (many <= 0.0)
    {
        return s;
    }
    const float HIGH  = 0.42;  // the tallest rise so far (in stone sizes)
    float       pixel = footprint / size;
    // Lines of sight lower than the search can follow are taken as if they were steeper.
    float       most = wide ? 2.6 : 1.15;
    vec2        eye  = slant.eye * min(1.0, most / max(length(slant.eye), 1e-3));
    vec2        p    = uv / size;
    vec2        from = floor(p + 0.5 * HIGH * eye - (wide ? 1.0 : 0.5));
    int         side = wide ? 3 : 2;
    float       top  = 0.0;
    for (int k = 0; k < side * side; ++k)
    {
        vec2 cell = from + vec2(float(k % side), float(k / side));
        vec4 a;
        vec4 b;
        cellRandom(cell, a, b);
        if (b.w >= many)
        {
            continue;
        }
        vec2  radii = 0.53 * mix(0.60, 1.0, a.z) * vec2(1.0, mix(0.60, 0.96, b.x));
        float tall  = radii.y * mix(0.42, 0.72, b.y);        // half its height
        float mid   = tall * mix(-0.35, 0.18, b.z);          // of its middle, above the ground
        float turn  = a.w * PI;
        vec2  axis  = vec2(cos(turn), sin(turn));
        vec2  d     = p - (cell + 0.5 + 0.25 * (2.0 * a.xy - 1.0));
        vec2  q     = vec2(dot(axis, d), axis.x * d.y - axis.y * d.x) / radii;
        float flat_ = 1.0 / (tall * tall);
        float c     = dot(q, q) + mid * mid * flat_ - 1.0;

        // The line of sight.
        vec2  e     = vec2(dot(axis, eye), axis.x * eye.y - axis.y * eye.x) / radii;
        float aa    = dot(e, e) + flat_;
        float bb    = dot(q, e) - mid * flat_;
        float reach = bb * bb - aa * c;
        float h     = reach > 0.0 ? (sqrt(reach) - bb) / aa : 0.0;
        if (h > top)
        {
            top        = h;
            vec2  at   = q + e * h;
            vec2  out_ = at / radii;
            out_       = vec2(axis.x * out_.x - axis.y * out_.y, axis.y * out_.x + axis.x * out_.y);
            s.slope    = -out_ / max((h - mid) * flat_, 0.42 * length(out_));
            s.seen     = clamp(0.5 * reach / aa * radii.y / pixel + 0.25, 0.0, 1.0) * clamp(1.4 * h / pixel, 0.0, 1.0);
            s.pick     = fract(a.x * 7.0 + b.z * 13.0 + a.w);
            s.grey     = fract(b.y * 5.0 + a.y * 3.0);
            s.on       = at * radii + 7.0 * b.xy;
            s.open     = mix(0.42, 1.0, smoothstep(-0.1, 0.75, h / (mid + tall)));
        }
        // The ground's own view of it: the sky it hides, and the sun.
        float near = max(dot(q, q) - 1.0, 0.0);
        // (Heaped stones are dark between them; one alone in trodden dust has a thin line round it.)
        s.bed *= 1.0 - mix(0.26, 0.55, many) * exp(-mix(9.0, 2.2, many) * near);
        vec2  l    = vec2(dot(axis, slant.sun), axis.x * slant.sun.y - axis.y * slant.sun.x) / radii;
        float la   = dot(l, l) + flat_;
        float lb   = dot(q, l) - mid * flat_;
        s.bed *= lb < 0.0 ? 1.0 - 0.45 * smoothstep(-0.08, 0.30, (lb * lb - la * c) / la) : 1.0;
    }
    return s;
}

// The rock a stone is made of, patchy, speckled and here and there banded: as stone.frag has it.
vec3 stoneSkin(Stones s, float size, float footprint)
{
    vec3  albedo = stoneColor(s.pick, s.grey);
    float broad  = evenNoise(s.on * 2.6 + 31.0 * s.pick);
    float middle = mix(0.5, evenNoise(s.on * 9.0 + 57.0 * s.grey), detail(footprint, 0.11 * size));
    float speck  = mix(0.5, evenNoise(s.on * size * 420.0), detail(footprint, 0.0024));
    albedo *= (0.66 + 0.40 * broad + 0.26 * middle) * (0.80 + 0.40 * speck);
    float band   = abs(fract(s.on.x * 1.7 + 0.6 * s.on.y + 0.5 * broad + s.grey) - 0.5);
    float vein   = step(0.86, fract(s.pick * 23.0)) * (1.0 - smoothstep(0.02, 0.05, band)) * detail(footprint, 0.14 * size);
    return mix(albedo, vec3(0.38, 0.37, 0.34), 0.55 * vein);
}

// Loose stones over a finer bed: cobbles, pebbles, grit and grains (many: how thick each lies,
// 0 .. 1), each filtered away as it shrinks under a pixel into the colour it has on average.
const vec4 STONE_M = vec4(0.150, 0.046, 0.0150, 0.0062);

void stony(vec2 uv, vec3 p, float footprint, vec4 many, inout Ground ground)
{
    const vec3 USUAL  = vec3(0.184, 0.174, 0.152);
    vec4  near        = 1.0 - smoothstep(0.35 * STONE_M, 0.84 * STONE_M, vec4(footprint));
    vec4  far         = clamp(many * vec4(0.42, 0.50, 0.55, 0.40), 0.0, 1.0) * (1.0 - near);
    ground.albedo     = mix(ground.albedo, USUAL * 0.74, far.w);
    ground.albedo     = mix(ground.albedo, USUAL * 0.82, far.z);
    ground.albedo     = mix(ground.albedo, USUAL * 0.88, far.y);
    ground.albedo     = mix(ground.albedo, USUAL * 0.95, far.x);
    if (near.x <= 0.0)
    {
        return;
    }
    Slant  slant  = slantAt(p);
    // Bent out of true, or every stone would be a perfect oval.
    vec2   bent   = 0.11 * near.x * evenGradient(uv / 0.052).yz * 0.052;
    // The biggest first: what it hides need not be worked out.
    float  left   = 1.0;
    float  shut   = 1.0;
    vec3   color  = vec3(0.0);
    vec2   slope  = vec2(0.0);
    float  open   = 0.0;
    for (int i = 0; i < 4 && left > 0.02; ++i)
    {
        float size = STONE_M[i];
        float fine = near[i];
        if (fine <= 0.0)
        {
            break;
        }
        Stones s     = stonesAt(uv + (i < 2 ? bent : vec2(0.0)) + 3.7 * float(i), size, many[i], footprint, slant, i == 0);
        float  cover = s.seen * fine * left;
        if (cover > 0.0)
        {
            color += cover * stoneSkin(s, size, footprint);
            if (i < 2)
            {
                // The big ones are not polished: dented, and rough to the touch.
                s.slope += 0.085 * detail(footprint, 0.022) * evenGradient(s.on * size / 0.026).yz +
                           0.105 * detail(footprint, 0.0055) * evenGradient(s.on * size / 0.0066 + 9.0).yz;
            }
            slope += cover * s.slope;
            open += cover * mix(1.0, s.open, fine) * shut;
            left -= cover;
        }
        shut *= mix(1.0, s.bed, fine);
    }
    ground.albedo = ground.albedo * left + color;
    ground.slope  = ground.slope * left + slope;
    ground.shade  = ground.shade * left * shut + open;
}

// The land's surface. n: its normal; height: above the datum (m); shore: signed distance to the
// nearest shore (m); depth: how far below the water level it lies (m).
// The promenade along the windows: flagstones in staggered rows with a darker course now and then,
// and a kerb where the grass begins. How much of it there is here, 0 to 1.
float promenade(vec2 uv, float fromGlass, float footprint, inout vec3 albedo)
{
    float wide  = promenadeWidth();
    float paved = clamp((wide - fromGlass) / max(footprint, 0.03) + 0.5, 0.0, 1.0);
    if (paved <= 0.0)
    {
        return 0.0;
    }
    vec2  slabs = uv / vec2(1.05, 1.6);
    slabs.y += 0.43 * mod(floor(slabs.x), 2.0) + 0.11 * hash12(vec2(floor(slabs.x), 3.0));
    vec2  cell  = floor(slabs);
    vec2  in_   = fract(slabs) * vec2(1.05, 1.6);
    float edge  = min(min(in_.x, 1.05 - in_.x), min(in_.y, 1.6 - in_.y));
    float joint = detail(footprint, 0.5) * (1.0 - smoothstep(0.006, 0.006 + max(footprint, 0.012), edge));
    float tone  = mix(0.5, hash12(cell), detail(footprint, 1.3));
    float grain = mix(0.5, valueNoise(uv * 23.0), detail(footprint, 0.06)) +
                  0.5 * (mix(0.5, valueNoise(uv / 0.31), detail(footprint, 0.4)) - 0.5);
    vec3  stone = STONE * (0.74 + 0.22 * tone + 0.16 * (grain - 0.5)) * (1.0 - 0.55 * joint);
    // The darker course, every ninth row, and the kerb.
    float course = step(8.0, mod(cell.x, 9.0)) * detail(footprint, 2.0);
    stone *= 1.0 - 0.30 * course;
    stone *= 1.0 - 0.22 * smoothstep(wide - 0.32, wide - 0.28, fromGlass) * detail(footprint, 0.4);
    albedo = mix(albedo, stone, paved);
    return paved;
}

// How much ground a pixel covers, for features that are not too fine for it when it is seen aslant.
// Along the line of sight a pixel then covers many times what it does across it, and going by the
// longer way leaves a meadow a hundred paces off as smooth as paint.
float aslant()
{
    return max(sqrt(abs(groundStep.uvX.x * groundStep.uvY.y - groundStep.uvX.y * groundStep.uvY.x)), 0.22 * groundStep.footprint);
}

// The unevenness of a meadow's top, stand by stand: how much lighter or darker (to multiply by).
// relief: how the stands lean the light.
float meadowStands(vec2 uv, float footprint, out vec2 relief)
{
    float a     = detail(footprint, 3.6);
    float b     = detail(footprint, 1.4);
    vec3  wide  = a > 0.0 ? ringGradient(uv, 3.7, 1) * a : vec3(0.0);
    vec3  close = b > 0.0 ? ringGradient(uv, 1.45, 9) * b : vec3(0.0);
    relief      = 0.34 / 3.7 * wide.yz + 0.17 / 1.45 * close.yz;
    return 1.0 + 0.34 * (wide.x + 0.55 * close.x);
}

Ground landGround(vec2 uv, vec3 p, vec3 n, float height, float woods, float wetness, float shore,
                  float depth)
{
    float footprint = groundStep.footprint;
    float steep     = 1.0 - clamp(dot(n, localUp(p)), 0.0, 1.0);
    float slope     = sqrt(max(1.0 / max((1.0 - steep) * (1.0 - steep), 1e-3) - 1.0, 0.0));  // rise / run
    float broad     = landNoise(uv, p, 260.0);
    float middling  = landNoise(uv, p, 31.0);
    float small     = landNoise(uv, p, 6.5);

    // Grass that nobody ploughs: greener in the hollows, yellower on dry backs.
    const vec3 GRASS = vec3(0.088, 0.132, 0.045);
    const vec3 DRY   = vec3(0.142, 0.148, 0.064);
    const vec3 DAMP  = vec3(0.062, 0.104, 0.036);
    vec3 grass = mix(GRASS, DRY, smoothstep(0.35, 0.8, 0.6 * broad + 0.4 * middling));
    grass      = mix(grass, DAMP, smoothstep(0.5, 0.95, wetness) * (0.4 + 0.5 * middling));
    grass *= 0.86 + 0.28 * small;
    float  seen  = aslant();
    Meadow sward = meadowAt(uv, seen);
    vec2   stands;
    grass = meadowColor(grass, sward) * meadowStands(uv, seen, stands);

    // Fields on the gentle land, gently out of true with the grid they were measured on. The rest,
    // and what lies near a shore, is spared the work.
    vec3  color  = grass;
    float tilled = (1.0 - smoothstep(0.16, 0.27, slope + 0.05 * (middling - 0.5))) *
                   (1.0 - smoothstep(48.0, 80.0, height + 24.0 * (broad - 0.5))) *
                   smoothstep(34.0, 58.0, shore + 14.0 * (middling - 0.5));
    if (tilled > 0.0)
    {
        vec2  warp   = landRunsRound() ? vec2(fbm3(p / 700.0), fbm3(p / 700.0 + 7.3))
                                       : vec2(fbm2(uv / 700.0), fbm2(uv / 700.0 + 7.3));
        vec2  warped = uv + 190.0 * (warp - 0.5) + 5.0 * (vec2(middling, landNoise(uv, p + 91.0, 37.0)) - 0.5);
        float ploughed;
        vec4  field  = fieldAt(warped, landRunsRound() ? habitat.band.y : 0.0, ploughed);
        vec3  crop   = farmColor(field.x, field.y);
        crop *= 0.90 + 0.20 * landNoise(uv, p, 17.0);
        crop *= 0.94 + 0.12 * small;
        crop = field.x < 0.66 ? meadowColor(crop, sward) : crop;  // pasture, hay, clover
        if (field.x > 0.66)
        {
            float across = ploughed > 0.5 ? warped.x : warped.y;
            float rows   = 0.5 + 0.5 * sin(across * (2.0 * PI / 0.9));
            crop *= 1.0 - 0.22 * detail(footprint, 0.9) * rows;
            // Tramlines, where the machines go.
            float tram = abs(fract(across / 21.0) - 0.5) * 21.0;
            crop *= 1.0 - 0.22 * detail(footprint, 2.4) * (1.0 - smoothstep(0.3, 0.9, abs(tram - 0.9)));
        }
        // Between fields: grass banks, hedges on some, and gravel lanes round the blocks.
        float width  = 1.5 + 1.6 * small;
        float cover  = clamp((width - field.z) / max(footprint, 0.4) + 0.5, 0.0, 1.0) *
                      min(1.0, 2.0 * width / max(footprint, 1e-3));
        if (cover > 0.0)
        {
            float hedged = smoothstep(0.42, 0.5, landNoise(uv, p + 37.0, 120.0));
            crop         = mix(crop, mix(grass, HEDGE * vec3(1.05, 1.0, 1.0), hedged), cover);
        }
        float laneAt = abs(field.w - 4.2);
        float lane   = clamp((1.5 - laneAt) / max(footprint, 0.3) + 0.5, 0.0, 1.0) *
                     min(1.0, 3.0 / max(footprint, 1e-3)) * step(0.35, hash12(floor(warped / 700.0)));
        crop         = mix(crop, vec3(0.195, 0.180, 0.150), lane * 0.75);
        color        = mix(grass, crop, tilled);
    }

    // Mountainsides: pasture thinning into scree and rock where it is steep.
    float high  = smoothstep(90.0, 230.0, height + 70.0 * (broad - 0.5));
    vec3  alp   = mix(grass, vec3(0.092, 0.100, 0.052), high);
    color       = mix(color, alp, (1.0 - tilled) * high);
    // (A floor that leans by itself, a sphere's or a torus's, keeps its turf on it.)
    float bare  = rockBare(slope - 0.75 * floorLean(p) + 0.10 * high, p);
    if (bare > 0.0)
    {
        float strata = valueNoise3(vec3(p.xy / 60.0, p.z / 60.0) + vec3(0.0, 0.0, length(p.xy) / 5.5));
        float crack  = fbm3(p / 9.0);
        // (On average what rock_surface.glsl makes of it from close by.)
        vec3  rock   = mix(vec3(0.070, 0.069, 0.066), vec3(0.156, 0.147, 0.130), strata) * (0.60 + 0.76 * crack);
        rock         = mix(rock, vec3(0.055, 0.070, 0.028), 0.14 + 0.35 * smoothstep(0.55, 0.75, middling));  // moss
        color        = mix(color, rock, bare);
    }

    // Woods: the floor under them close by, their canopy from far away.
    float forest = smoothstep(0.3, 0.7, woods);
    if (forest > 0.0)
    {
        vec3 canopy = FOREST * vec3(0.92, 0.86, 0.80) * (0.62 + 0.76 * mix(0.5, landNoise(uv, p, 10.0), detail(footprint, 10.0)));
        vec3 floorColor = mix(vec3(0.052, 0.042, 0.026), vec3(0.036, 0.056, 0.022), smoothstep(0.35, 0.7, small));
        color = mix(color, mix(floorColor, canopy, smoothstep(0.35, 2.2, footprint)), forest);
    }

    Ground ground;
    ground.albedo = seasoned(color);
    ground.slope  = stands * (1.0 - tilled) * (1.0 - bare) * (1.0 - forest);
    ground.gloss  = 0.0;
    ground.puddle = 0.0;
    ground.shade  = 1.0;

    // Uneven turf, clump by clump.
    float paved = promenade(uv, distanceToWindow(p), footprint, ground.albedo);
    float turf  = detail(footprint, 0.7) * (1.0 - bare) * (1.0 - paved);
    if (turf > 0.0)
    {
        vec3 clump   = ringGradient(uv, 0.62, 0);
        float fine   = detail(footprint, 0.25);
        vec3 tuft    = fine > 0.0 ? ringGradient(uv, 0.21, 5) : vec3(0.0);
        ground.slope += turf * (0.13 / 0.62 * clump.yz + fine * 0.035 / 0.21 * tuft.yz);
        ground.albedo *= 1.0 + turf * 0.42 * clump.x + fine * 0.40 * tuft.x;
        ground.shade   = 1.0 - turf * 0.16 * (1.0 - clump.x) ;
        // Close by, where the tufts stand thick, one looks between them at old thatch in the shade.
        float thatch  = detail(footprint, 0.055) * (1.0 - forest) * (1.0 - bare) * (1.0 - paved);
        if (thatch > 0.0)
        {
            float litter  = valueNoise(uv * vec2(38.0, 131.0)) + valueNoise(uv.yx * vec2(29.0, 117.0) + 9.0);
            ground.albedo = mix(ground.albedo, ground.albedo * vec3(0.95, 0.76, 0.72) * (0.55 + 0.45 * litter), thatch);
            ground.shade *= 1.0 - 0.40 * thatch;
        }
    }
    return ground;
}

// Where the water has left cobbles in drifts, 0 .. 1: how much of a spot they may cover.
float cobbleDrifts(vec2 uv)
{
    return 0.68 * smoothstep(0.38, 0.62, cobbleHeaps(uv));
}

// Twigs, stalks and scraps of bark that the water has left behind: x: how much of the pixel one
// covers, y: which, 0 .. 1, z: how much light reaches the ground beside it.
vec3 scraps(vec2 uv, float size, float many, float footprint)
{
    vec2 p    = uv / size;
    vec2 from = floor(p - 0.5);
    vec3 seen = vec3(0.0, 0.0, 1.0);
    for (int k = 0; k < 4; ++k)
    {
        vec2 cell = from + vec2(float(k & 1), float(k >> 1));
        vec4 a;
        vec4 b;
        cellRandom(cell + 517.0, a, b);
        if (b.w >= many)
        {
            continue;
        }
        float turn  = PI * a.w;
        vec2  axis  = vec2(cos(turn), sin(turn));
        vec2  d     = p - (cell + 0.5 + 0.3 * (2.0 * a.xy - 1.0));
        float on    = dot(axis, d);
        float reach = mix(0.16, 0.56, a.z * a.z);
        float bent  = axis.x * d.y - axis.y * d.x + 0.5 * (b.x - 0.5) * on * on;
        float thick = mix(0.012, 0.035, b.y * b.y) * (1.0 - 0.5 * abs(on) / reach);
        float gap   = max(abs(bent) - thick, abs(on) - reach) * size;
        float cover = clamp(0.5 - gap / max(footprint, 1e-4), 0.0, 1.0) * min(1.0, 2.0 * thick * size / footprint);
        seen.y      = cover > seen.x ? b.z : seen.y;
        seen.x      = max(seen.x, cover);
        seen.z *= 1.0 - 0.5 * exp(-max(gap, 0.0) / (0.05 * size));
    }
    return seen;
}

// How far a spot is inside the beach (m), which is a strip whose width comes and goes: stones
// first, then grit, then turf. From BEACH_SURE on nothing of the turf is left to see.
const float BEACH_SURE = 0.80;

// Round a drawn lake: the stony beach, wet where the waves reach, the lake bed, and the gravel
// path with puddles in its hollows. rough: the depth from the height map; shore as above.
void shoreGround(vec2 uv, vec3 p, float shore, float depth, float path, inout Ground ground)
{
    float footprint = groundStep.footprint;
    if (shore > SHORE_PATH + SHORE_PATH_HALF_WIDTH + 1.0)
    {
        return;  // farther up than the beach and the path ever reach
    }
    float edge   = insideBeach(uv, shore, depth);
    float soaked = 0.0;
    if (edge > -1.1)
    {
        // Water sorts what it carries. The waves throw cobbles up in drifts and leave lines of grit
        // along the shore, parallel to it; silt settles where the water is deep or slack.
        float lines  = evenNoise(vec2(shore / 0.52 + 2.6 * evenNoise(uv / 3.7 + 4.0), 0.5));
        float slack  = 0.60 * ringNoise(uv, 4.3, 17) + 0.40 * ringNoise(uv, 1.35, 3);
        float deep   = smoothstep(0.8, 3.0, depth);
        float under  = smoothstep(-0.02, 0.10, depth);
        float fine   = smoothstep(0.60, 0.80, slack + 0.34 * deep + 0.05 * under - 0.12 * lines);
        // Up toward the turf stones come fewer, with earth between them.
        float beach  = smoothstep(-0.55, 0.35, edge + 0.9 * (evenNoise(uv / 0.11 + 8.0) - 0.5));
        float earthy = 1.0 - smoothstep(-0.1, 1.3, edge);
        float loose  = smoothstep(-0.55, 0.75, edge + 0.5 * (evenNoise(uv / 0.17) - 0.5));

        // Sand, silt and earth: mottled where it is still damp, crumbly, with a fine grit all through.
        float mottle = evenNoise(uv / 0.31 + 12.0) * 0.6 + evenNoise(uv / 0.083) * 0.4;
        vec3  sand   = mix(vec3(0.186, 0.164, 0.130), vec3(0.128, 0.114, 0.090), smoothstep(0.25, 0.75, mottle));
        vec3  silt   = mix(vec3(0.108, 0.098, 0.074), vec3(0.074, 0.073, 0.050), smoothstep(0.4, 2.8, depth));
        vec3  bed    = mix(sand, silt * (0.80 + 0.40 * mottle), max(under * 0.55, deep));
        bed          = mix(bed, vec3(0.094, 0.074, 0.050) * (0.7 + 0.6 * mottle), 0.85 * earthy);
        // At the foot of a bank lies what has come down it, not what the water has washed clean.
        float flat_  = groundStep.level;
        float scree  = smoothstep(0.985, 0.93, flat_) * smoothstep(-0.05, 0.12, -depth);
        bed          = mix(bed, vec3(0.088, 0.080, 0.064) * (0.6 + 0.8 * mottle), 0.92 * scree);
        float coarse = detail(footprint, 0.022);
        float finest = mix(0.5, evenNoise(uv * 390.0), detail(footprint, 0.0026));
        vec3  crumbs = coarse > 0.0 ? evenGradient(uv * 86.0) * coarse : vec3(0.0);
        vec3  lumps  = evenGradient(uv / 0.061) * detail(footprint, 0.09);
        bed *= clamp(0.72 + 0.56 * finest + 0.42 * crumbs.x + 0.30 * lumps.x, 0.35, 1.9);
        ground.albedo = mix(ground.albedo, bed, beach);
        ground.slope  = mix(ground.slope, 0.17 * crumbs.yz + 0.13 * lumps.yz, beach);
        ground.shade  = mix(ground.shade, 0.92, beach);
        // Sand under water lies in ripples, their crests along the shore.
        float ripple = fine * smoothstep(0.06, 0.3, depth) * (1.0 - deep) * detail(footprint, 0.11);
        if (ripple > 0.0)
        {
            vec3  bend  = evenGradient(uv / 0.55);
            float phase = shore * (2.0 * PI / 0.115) + 5.0 * bend.x + 9.0 * evenNoise(uv / 2.1);
            float crest = sin(phase);
            // Which way the shore lies, from how the distance to it changes across the pixel.
            vec2  ux     = groundStep.uvX;
            vec2  uy     = groundStep.uvY;
            vec2  by     = groundStep.shore;
            vec2  toward = vec2(by.x * uy.y - by.y * ux.y, by.y * ux.x - by.x * uy.x) *
                          sign(ux.x * uy.y - ux.y * uy.x);
            ground.slope += ripple * 0.30 * cos(phase) * toward / max(length(toward), 1e-12);
            ground.albedo *= 1.0 + 0.16 * ripple * crest;
        }

        vec4 many = vec4(cobbleDrifts(uv), mix(1.0, 0.62, smoothstep(0.55, 0.8, lines)),
                         mix(0.80, 1.0, lines), 0.95);
        many *= mix(vec4(1.0), vec4(0.22, 0.30, 0.55, 0.75), fine);
        many *= loose * (1.0 - 0.9 * deep);
        many = mix(many, vec4(0.85, 1.0, 1.0, 1.0) * loose, scree);
        // Nothing lies loose on a steep bank.
        many *= smoothstep(0.62, 0.80, flat_);
        many.x *= 1.0 - 0.75 * earthy;
        stony(uv, p, footprint, many, ground);

        // Along the lines the water has stood at, what it carried there.
        float height = -depth;
        float strand = smoothstep(0.02, 0.07, height) * (1.0 - smoothstep(0.16, 0.42, height)) * beach *
                       smoothstep(0.46, 0.70, evenNoise(vec2(shore / 0.42 + 3.0 * evenNoise(uv / 5.1 + 11.0), 7.5)) * 0.7 + evenNoise(uv / 1.9 + 3.0) * 0.4);
        if (strand > 0.0 && footprint < 0.02)
        {
            vec3 stalks   = scraps(uv, 0.135, 0.85 * strand, footprint);
            vec3 bits     = scraps(uv + 5.0, 0.052, strand, footprint);
            vec3 straw    = mix(vec3(0.052, 0.036, 0.022), vec3(0.205, 0.165, 0.098), stalks.y * stalks.y);
            vec3 bark     = mix(vec3(0.040, 0.028, 0.018), vec3(0.150, 0.112, 0.062), bits.y);
            ground.albedo = mix(mix(ground.albedo, bark, bits.x), straw, stalks.x);
            ground.slope *= 1.0 - max(bits.x, stalks.x);
            ground.shade *= mix(bits.z, 1.0, bits.x) * mix(stalks.z, 1.0, stalks.x);
        }

        // What is always under water wears a brown and green slime, some of it more than the rest.
        // (Under water nothing shines, but it is as dark as when it has just come out.)
        ground.albedo = mix(ground.albedo, pow(max(ground.albedo, vec3(1e-4)), vec3(1.10)) * 0.62, smoothstep(-0.005, 0.03, depth));
        float slime   = smoothstep(0.02, 0.45, depth) * (0.55 + 0.45 * evenNoise(uv / 0.37 + 40.0));
        ground.albedo = mix(ground.albedo, ground.albedo * vec3(0.66, 0.68, 0.42) + vec3(0.004, 0.006, 0.0), slime);
        // Soaked by the lake itself, to just above the water: stones shine, sand only darkens, and
        // draws the water up a little higher.
        float lap    = 0.030 + 0.060 * evenNoise(uv / 0.8);
        float above  = -depth;
        soaked       = (1.0 - smoothstep(0.35 * lap, lap, above)) * beach;
        float damp   = (1.0 - smoothstep(lap, 0.05 + 2.4 * lap, above)) * beach * (1.0 - soaked);
        ground.albedo *= 1.0 - 0.34 * damp;
        soaked *= 1.0 - smoothstep(0.0, 0.03, depth);
    }

    if (path > 0.0)
    {
        float across = shore - SHORE_PATH;
        float on     = 1.0 - smoothstep(-0.16, 0.16, abs(across) + pathRagged(uv) - SHORE_PATH_HALF_WIDTH);
        on *= path * min(1.0, 2.0 * SHORE_PATH_HALF_WIDTH / max(footprint, 1e-3));
        if (on > 0.0)
        {
            // Worn into two hollows by feet and barrows, with a grassy spine here and there.
            float hollow  = smoothstep(0.42, 0.10, abs(abs(across) - 0.42));
            float grain   = mix(0.5, evenNoise(uv * 150.0), detail(footprint, 0.0067));
            float worn    = evenNoise(uv / 0.62 + 21.0);
            float patchy  = evenNoise(uv / 2.7 + 5.0) - 0.5;
            ground.albedo = mix(ground.albedo, vec3(0.190, 0.170, 0.136) * (0.62 + 0.36 * grain + 0.40 * worn + 0.34 * patchy), on);
            ground.slope *= 1.0 - on;
            ground.shade  = mix(ground.shade, 1.0, on);
            stony(uv, p, footprint, vec4(0.0, mix(0.30, 0.10, hollow), mix(0.95, 0.60, hollow * worn), 0.95) * on, ground);
            // Grit, crumbs and scuffed places of every size, each until it is smaller than a pixel:
            // between where the stones are drawn and where all of it is one colour there is still
            // gravel to see.
            float grit    = 0.80 * (evenNoise(uv / 0.026 + 3.0) - 0.5) * detail(footprint, 0.032) * smoothstep(0.002, 0.006, footprint) +
                            0.50 * (evenNoise(uv / 0.071 + 13.0) - 0.5) * detail(footprint, 0.075) +
                            0.20 * (evenNoise(uv / 0.19 + 29.0) - 0.5) * detail(footprint, 0.20) +
                            0.10 * (hollow - 0.5);  // fine pale dust where the feet go
            ground.albedo *= 1.0 + on * grit * mix(vec3(1.06, 1.0, 0.90), vec3(0.94, 1.0, 1.08), worn);
            // (Seedlings and crumbs of turf, thicker here and gone there, with no edge anywhere.)
            float sprouts = smoothstep(0.30, 0.02, abs(across) + 0.30 * (evenNoise(uv / 0.19 + 2.0) - 0.5)) *
                            smoothstep(0.46, 0.92, evenNoise(uv / 2.6) + 0.55 * (evenNoise(uv / 0.55 + 7.0) - 0.5));
            ground.albedo = mix(ground.albedo, vec3(0.096, 0.118, 0.052), 0.62 * sprouts * on);
            float low     = 0.62 * evenNoise(uv / 1.35 + 3.7) + 0.26 * evenNoise(uv / 0.42) + 0.30 * hollow;
            float full    = 1.02 - 0.34 * habitat.weather.z;
            ground.puddle = smoothstep(full, full + 0.035, low) * on * detail(footprint, 0.6) *
                            smoothstep(0.3, 0.6, habitat.weather.z);
            soaked        = max(soaked, smoothstep(full - 0.16, full, low) * on);
        }
    }
    ground.gloss = max(ground.gloss, soaked);
}

// Rain on all of it: darker, for ground that soaks water up, and with a film on what does not.
void wetGround(float forest, inout Ground ground)
{
    float wet     = max(habitat.weather.z, ground.gloss);
    // Soil and stone drink the water and darken; leaves shed it and hardly change.
    float leafy   = smoothstep(1.15, 1.45, ground.albedo.g / max(ground.albedo.r, 1e-4));
    float porous  = 1.0 - mix(0.42, 0.14, leafy) * wet;
    ground.albedo = pow(max(ground.albedo, vec3(1e-4)), vec3(1.0 + 0.10 * wet)) * porous;
    ground.albedo = mix(ground.albedo, ground.albedo * vec3(0.52, 0.50, 0.46), ground.puddle);
    ground.gloss  = max(ground.gloss, 0.14 * habitat.weather.z * (1.0 - forest));
    ground.slope *= 1.0 - ground.puddle;
    ground.shade  = mix(ground.shade, 1.0, ground.puddle);
}
