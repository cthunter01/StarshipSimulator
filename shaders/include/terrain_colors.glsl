// The land's colours, in the warm palette of the 1970s NASA habitat paintings. Include habitat.glsl
// and noise.glsl first.

// Linear albedos.
const vec3 MEADOW  = vec3(0.105, 0.200, 0.050);
const vec3 SPROUTS = vec3(0.180, 0.270, 0.060);
const vec3 WHEAT   = vec3(0.420, 0.320, 0.110);
const vec3 SOIL    = vec3(0.170, 0.105, 0.055);
const vec3 ORCHARD = vec3(0.075, 0.150, 0.045);
const vec3 BLOSSOM = vec3(0.330, 0.250, 0.300);
const vec3 FOREST  = vec3(0.040, 0.085, 0.030);
const vec3 HEDGE   = vec3(0.035, 0.070, 0.025);
const vec3 STONE   = vec3(0.360, 0.340, 0.300);
const vec3 ROCK    = vec3(0.170, 0.150, 0.130);
const vec3 METAL   = vec3(0.450, 0.460, 0.480);
const vec3 LUSH    = vec3(0.070, 0.150, 0.038);
const vec3 SAND    = vec3(0.230, 0.205, 0.150);
const vec3 SILT    = vec3(0.090, 0.085, 0.055);

vec3 cropColor(float pick)
{
    if (pick < 0.30) return MEADOW;
    if (pick < 0.50) return SPROUTS;
    if (pick < 0.72) return WHEAT;
    if (pick < 0.84) return SOIL;
    if (pick < 0.97) return mix(ORCHARD, BLOSSOM, habitat.season.z);  // in blossom each spring
    return BLOSSOM;
}

// The turn of the year and the weather on a piece of ground: what is green goes gold in autumn,
// growth is lushest in early summer, and everything is darker while it is wet.
vec3 seasoned(vec3 albedo)
{
    const vec3 AUTUMN = vec3(0.62, 0.42, 0.10);
    float      leafy  = clamp((albedo.g - albedo.b) * 5.0, 0.0, 1.0);
    vec3       gold   = AUTUMN * (albedo.r + albedo.g + albedo.b);
    vec3       color  = mix(albedo, gold, leafy * habitat.season.y * 0.8);
    return color * mix(0.88, 1.1, leafy * habitat.season.x);
}
vec3 weathered(vec3 albedo) { return seasoned(albedo) * (1.0 - (0.4 * habitat.weather.z)); }

// Fades out detail of the given size (m) once a pixel covers more than about half of it.
float detail(float footprint, float size) { return 1.0 - smoothstep(0.25 * size, 0.6 * size, footprint); }

// Value noise of a given feature size (m) over the land. Where the land runs round the axis it is
// taken in 3D, so it wraps with the land; in a valley, over the unrolled floor.
float landNoise(vec2 uv, vec3 p, float size)
{
    return landRunsRound() ? valueNoise3(p / size) : valueNoise(uv / size);
}

// woods and wetness (lush meadows near water) come from the land-cover map, 0..1.
vec3 valleyAlbedo(vec2 uv, vec3 p, float woods, float wetness)
{
    float footprint = length(fwidth(uv));

    // Patchwork fields, their grid gently warped so it doesn't look machine made. Land running
    // round the axis gets a whole number of fields round, so the patchwork closes on itself.
    vec2  warp   = landRunsRound() ? vec2(fbm3(p / 900.0), fbm3(p / 900.0 + 7.3))
                                   : vec2(fbm2(uv / 900.0), fbm2(uv / 900.0 + 7.3));
    float fields = max(floor(habitat.band.y / 170.0 + 0.5), 1.0);
    vec2  size   = vec2(landRunsRound() ? habitat.band.y / fields : 170.0, 240.0);
    vec2  warped = uv + 60.0 * warp;
    vec2  cell   = warped / size;
    vec2  id     = floor(cell);
    id.x         = landRunsRound() ? mod(id.x, fields) : id.x;
    float crop   = hash12(id);
    vec3  field  = cropColor(crop) * (0.85 + 0.3 * landNoise(uv, p, 18.0));

    // Close up: grass tufts, and furrows or crop rows running along each field.
    field *= 1.0 + 0.18 * detail(footprint, 3.0) * (valueNoise(uv / 1.3) - 0.5);
    field *= 1.0 + 0.12 * detail(footprint, 0.6) * (valueNoise(uv / 0.35) - 0.5);
    if (crop >= 0.30 && crop < 0.84)
    {
        float rows = 0.5 + 0.5 * sin(warped.x * (2.0 * PI / 1.1));
        field *= 1.0 - 0.25 * detail(footprint, 1.1) * rows;
    }

    // Hedgerows along field edges, fading out where they would be smaller than a pixel.
    float hedge = gridLines(cell, 0.03);
    vec3  color = mix(field, HEDGE, hedge * 0.8);

    // Meadows beside the rivers and lakes, left unploughed.
    float meadow = smoothstep(0.45, 0.8, wetness + 0.15 * landNoise(uv, p, 70.0));
    vec3  grass  = LUSH * (0.75 + 0.5 * landNoise(uv, p, 23.0)) * (0.9 + 0.2 * landNoise(uv, p, 4.1));
    color        = mix(color, mix(grass, MEADOW, 0.4 * landNoise(uv, p, 140.0)), meadow);

    // Close up: clumps of grass and scattered wildflowers in the meadows and pastures.
    float near   = detail(footprint, 0.5);
    color       *= 1.0 + 0.3 * near * (valueNoise(uv / 0.45) - 0.5);
    vec2  flower = floor(uv / 0.35);
    vec2  centre = vec2(hash12(flower + 3.3), hash12(flower + 5.9)) * 0.25 + 0.05;  // in the cell
    float petal  = 1.0 - smoothstep(0.018, 0.03, length(uv - flower * 0.35 - centre));
    float bloom  = step(0.93, hash12(flower)) * petal * near * max(meadow, step(crop, 0.30));
    vec3  petals = hash12(flower + 7.1) < 0.5 ? vec3(0.55, 0.52, 0.40) : vec3(0.50, 0.38, 0.08);
    color        = mix(color, petals, bloom * 0.8);

    // Woods and copses: tree tops, clumped.
    float forest = smoothstep(0.3, 0.7, woods);
    float canopy = 0.8 + 0.4 * mix(0.5, landNoise(uv, p, 9.0), detail(footprint, 9.0));
    color        = mix(color, FOREST * canopy, forest);

    // A stone promenade along the windows, where the terrain is flat.
    return weathered(mix(STONE, color, smoothstep(promenadeWidth(), 1.4545 * promenadeWidth(), distanceToWindow(p))));
}

vec3 endcapAlbedo(vec3 p, vec3 n, float woods)
{
    // The patterns are drawn for hulls kilometres across: finer ones where a drawn world is small.
    float scale     = habitat.air.z > 0.5 ? clamp(habitat.shape.x / 2000.0, 0.22, 1.0) : 1.0;
    float footprint = length(fwidth(p));
    float slope     = 1.0 - dot(n, localUp(p));  // 0 flat, 1 vertical
    float broad     = valueNoise3(p / (430.0 * scale));
    vec3  grass     = mix(MEADOW, SPROUTS, valueNoise3(p / (120.0 * scale)));
    // Woods climb the gentler slopes in broad tongues and thin out where it gets steep.
    float tongue    = smoothstep(0.42, 0.60, broad + 0.25 * (valueNoise3(p / (90.0 * scale)) - 0.5));
    woods           = max(woods, tongue * (1.0 - smoothstep(0.55, 0.85, slope)));
    vec3  color     = mix(grass, FOREST * (0.8 + 0.4 * valueNoise3(p / (28.0 * scale))), smoothstep(0.3, 0.7, woods));
    // Terraced gardens on the slopes: alternate green and stone bands every 40 m (or less) of height.
    float terrace   = detail(footprint, 40.0 * scale) * smoothstep(0.35, 0.65, fract(length(p.xy) / (40.0 * scale)));
    color           = mix(color, color * 0.75 + STONE * 0.1, terrace * 0.5 * (1.0 - woods));
    // Crags: the steeper the more, coming out along whole shoulders of the mountain rather than on
    // every hump; from far off their edges run together.
    float bare      = slope + 0.45 * (0.5 - broad) + 0.10 * (valueNoise3(p / (60.0 * scale)) - 0.5);
    float edge      = 0.07 + clamp(footprint / 160.0, 0.0, 0.25);
    float rockMask  = smoothstep(0.46 - edge, 0.46 + edge, bare);
    float grain     = mix(0.5, valueNoise3(p / (15.0 * scale)), detail(footprint, 15.0 * scale));
    return weathered(mix(color, ROCK * (0.72 + 0.4 * grain), rockMask));
}

// The walls of a torus's tube, climbing from the land to the ceiling: terraced gardens held up by
// stone walls, as in the study's paintings, going over to bare stone where the wall stands
// upright under the ceiling.
vec3 tubeWallAlbedo(vec3 p, vec3 n, float woods)
{
    // Each stretch of terrace its own garden: grass, crops or flowers, with woods where the cover
    // map says; the risers between them are stone.
    float pick   = hash12(floor(vec2(atan(p.y, p.x) * habitat.shape.x / 23.0, length(p.xy) / 3.0)));
    vec3  garden = pick < 0.6 ? mix(MEADOW, SPROUTS, valueNoise3(p / 30.0))
                              : (pick < 0.85 ? mix(cropColor(pick), MEADOW, 0.4) : mix(LUSH, BLOSSOM, 0.3));
    garden *= 0.8 + 0.25 * valueNoise3(p / 6.0);
    garden        = mix(garden, FOREST * (0.8 + 0.4 * valueNoise3(p / 9.0)), smoothstep(0.3, 0.7, woods));
    // The retaining walls, mostly hidden under what hangs down over them from the terrace above.
    float riser   = smoothstep(0.35, 0.6, 1.0 - dot(n, localUp(p)));
    // Pilasters stand between the lengths of wall, and a coping runs along every storey of it.
    float along   = atan(p.y, p.x) * habitat.shape.x;
    float inward  = habitat.shape.x - length(p.xy);
    float metre   = max(length(fwidth(vec2(along, inward))), 1e-3);
    float seam    = abs(along) > 3.0 * habitat.shape.x ? 1e3 : metre;  // where the angle wraps
    float bay     = abs(fract(along / 24.0) - 0.5) * 24.0;
    float storey  = abs(fract(inward / 9.0) - 0.5) * 9.0;
    float rib     = clamp((bay - 10.9) / seam + 0.5, 0.0, 1.0) * min(1.0, 2.2 / seam);
    float coping  = clamp((storey - 4.1) / metre + 0.5, 0.0, 1.0) * min(1.0, 0.8 / metre);
    float streak  = valueNoise3(vec3(p.xy / 2.3, p.z / 2.3)) * 0.5 + valueNoise3(vec3(along / 1.9, inward / 11.0, 3.0)) * 0.7;
    float hanging = smoothstep(0.18, 0.44, streak) * (1.0 - 0.55 * max(rib, coping));
    vec3  leaves  = mix(HEDGE, LUSH, mix(0.5, valueNoise3(p / 1.7), detail(metre, 1.7))) *
                   (0.9 + 0.5 * valueNoise3(vec3(along / 60.0, inward / 14.0, 9.0)));
    vec3  stone   = STONE * (0.66 + 0.16 * valueNoise3(p / 1.5) + 0.20 * max(rib, coping));
    return weathered(mix(garden, mix(stone, leaves, hanging), riser));
}

// Shores and river beds: sand at the waterline, silt deeper down. depth: below the water level (m).
vec3 shoreAlbedo(vec3 land, vec2 uv, float depth)
{
    vec3 bed = mix(SAND, SILT, smoothstep(0.05, 0.7, depth)) * (0.85 + 0.3 * valueNoise(uv / 3.0));
    return mix(land, bed, smoothstep(-0.18, 0.02, depth));
}

// Towns: lawns and gardens instead of fields; cobbled streets and stone-flagged squares.
// town: from townGround() (town_ground.glsl).
const vec3 LAWN   = vec3(0.080, 0.130, 0.040);
// What the drip, the shade and the fallen leaves about a trunk make of the ground's colour.
const vec3 UNDER_TREE = vec3(0.78, 0.66, 0.60);
const vec3 COBBLE = vec3(0.150, 0.138, 0.120);
const vec3 FLAGS  = vec3(0.232, 0.215, 0.189);

// How much of a pixel lies in a joint of half this width (m), gap metres from its edge.
float jointed(float gap, float halfWide, float footprint)
{
    float blur = max(footprint, 0.003);
    return (1.0 - smoothstep(-0.5 * blur, 0.5 * blur, gap)) * min(1.0, 2.0 * halfWide / blur);
}

// Stones laid by hand in rows: flags on the squares, setts in the streets. size: of the largest
// (m); least: the shortest, as a share of it; joint: half the width between two (m). Returns the
// stone's own three random numbers and, in w, how much of the pixel is joint. from: where in the
// stone, -1 .. 1; gap: how far from its nearest edge (m), which lies the way of toward.
vec4 laidStone(vec2 uv, vec2 size, float least, float joint, float footprint, out vec2 from, out float gap, out vec2 toward)
{
    float row     = floor(uv.y / size.y);
    float lengthM = size.x * mix(least, 1.0, hash12(vec2(row, 3.7)));  // every row has its own
    float at      = uv.x / lengthM + 5.0 * hash12(vec2(row, 8.1));
    from          = 2.0 * vec2(fract(at), uv.y / size.y - row) - 1.0;
    vec2  edges   = (0.5 - 0.5 * abs(from)) * vec2(lengthM, size.y);
    toward        = edges.x < edges.y ? vec2(sign(from.x), 0.0) : vec2(0.0, sign(from.y));
    // Edges have been chipped and worn, none of them is a ruled line.
    gap = min(edges.x, edges.y) - joint;
    gap += footprint < 0.03 ? 0.35 * joint * (2.0 * evenNoise(uv / 0.031) - 1.0) : 0.0;
    float own = hash12(vec2(floor(at), row));
    return vec4(own, fract(own * 17.3), fract(own * 91.7), jointed(gap, joint, footprint));
}

// The squares: slabs of one quarry but not of one bed, trodden, stained and swept, moss in the
// joints where nobody walks. edge: how far inside the paving (m). lean: how the surface slopes.
vec3 flagstones(vec2 uv, float edge, float footprint, out vec2 lean)
{
    vec2  from;
    vec2  toward;
    float gap;
    vec4  slab  = laidStone(uv, vec2(1.10, 0.60), 0.62, 0.0055, footprint, from, gap, toward);
    vec3  own   = mix(vec3(0.5), slab.xyz, detail(footprint, 0.8));
    float fine  = detail(footprint, 0.012);
    float pores = detail(footprint, 0.07);
    float worn  = evenNoise(uv / 2.7 + 3.0);
    float spots = evenNoise(uv / 0.52 + 9.0);
    vec3  waves = pores > 0.0 ? evenGradient(uv / 0.19 + 31.0 * slab.x) : vec3(0.0);
    float tone  = 0.985 + 0.22 * (own.x - 0.5) + 0.26 * (worn - 0.5) + 0.20 * (spots - 0.5) * detail(footprint, 0.5) + 0.10 * pores * waves.x;
    tone += pores > 0.0 ? 0.22 * pores * (evenNoise(uv / 0.045 + 7.0) - 0.5) : 0.0;
    tone += fine > 0.0 ? 0.30 * fine * (evenNoise(uv / 0.0085) - 0.5) : 0.0;
    // Dirt gathers toward the joints and along the walls.
    tone *= 1.0 - 0.17 * detail(footprint, 0.09) * exp(-max(gap, 0.0) / 0.028);
    tone *= 1.0 - 0.14 * exp(-max(edge, 0.0) / 0.45);
    vec3  stone = FLAGS * mix(vec3(1.05, 1.0, 0.92), vec3(0.95, 1.0, 1.06), own.y) * tone;
    float mossy = smoothstep(0.52, 0.74, worn + 0.35 * (spots - 0.5) + 0.25 * exp(-max(edge, 0.0) / 0.8));
    vec3  filled = mix(vec3(0.088, 0.078, 0.062), vec3(0.052, 0.064, 0.026), mossy);
    // None lies quite level, and all are rounded where feet and frost have been at their edges.
    float arris = detail(footprint, 0.035) * (1.0 - smoothstep(0.0, 0.016, gap));
    lean = 0.024 * (own.yz - 0.5) * detail(footprint, 0.3) + 0.022 * pores * waves.yz -
           0.30 * arris * toward;
    return mix(stone, filled, 0.85 * slab.w);
}

// The streets: small stones with round heads, in rows that wander a little.
vec3 setts(vec2 uv, float footprint, out vec2 lean)
{
    vec2  from;
    vec2  toward;
    float gap;
    vec2  laid  = uv + 0.05 * (vec2(evenNoise(uv / 1.7), evenNoise(uv / 1.7 + 6.0)) - 0.5);
    vec4  sett  = laidStone(laid, vec2(0.24, 0.17), 0.70, 0.007, footprint, from, gap, toward);
    vec3  own   = mix(vec3(0.5), sett.xyz, detail(footprint, 0.22));
    float fine  = detail(footprint, 0.012);
    float worn  = evenNoise(uv / 2.3 + 14.0);
    float tone  = 1.0 + 0.44 * (own.x - 0.5) + 0.26 * (worn - 0.5);
    tone += fine > 0.0 ? 0.34 * fine * (evenNoise(uv / 0.0085) - 0.5) : 0.0;
    tone *= 1.0 - 0.25 * detail(footprint, 0.06) * exp(-max(gap, 0.0) / 0.014);
    vec3  stone = COBBLE * mix(vec3(1.05, 0.995, 0.93), vec3(0.965, 1.0, 1.04), own.y) * tone;
    vec3  filled = mix(vec3(0.075, 0.066, 0.052), vec3(0.046, 0.055, 0.024), smoothstep(0.60, 0.80, worn));
    float round_ = detail(footprint, 0.09);
    lean = round_ * (0.05 * (own.yz - 0.5) - 0.42 * from * from * from);
    return mix(stone, filled, 0.85 * sett.w);
}

// footprint: metres per pixel (length(fwidth(uv)), taken in uniform control flow). lean: how the
// paving's own relief slopes, along uv (m per m).
vec3 townAlbedo(vec3 land, vec2 uv, vec4 town, float footprint, out vec2 lean)
{
    lean = vec2(0.0);
    vec3  lawn      = LAWN * (0.85 + 0.3 * valueNoise(uv / 7.0)) *
                (1.0 + 0.25 * detail(footprint, 0.5) * (valueNoise(uv / 0.4) - 0.5));
    // Close by a lawn is blades and tufts, with the old thatch showing between them.
    float close = detail(footprint, 0.055) * smoothstep(0.15, 0.3, town.z);
    if (close > 0.0)
    {
        float blades = valueNoise(uv * vec2(61.0, 97.0)) + valueNoise(uv.yx * vec2(53.0, 89.0) + 9.0);
        float tufts  = valueNoise(uv / 0.13 + 5.3) + valueNoise(uv / 0.31 + 2.1);
        lawn *= mix(vec3(1.0), vec3(0.95, 0.86, 0.80) * (0.40 + 0.38 * blades + 0.22 * tufts), close);
    }
    vec3 color = mix(land, weathered(lawn), smoothstep(0.15, 0.7, town.z));

    float edge  = max(0.05, 0.75 * footprint);
    float paved = 1.0 - smoothstep(-edge, edge, town.x);
    if (paved <= 0.0)
    {
        return color;
    }
    // Setts in the streets, flagstones on the squares and the river front.
    float square = smoothstep(0.3, 0.7, town.y);
    vec2  leans  = vec2(0.0);
    vec3  paving = vec3(0.0);
    if (square < 1.0)
    {
        paving = setts(uv, footprint, lean);
    }
    if (square > 0.0)
    {
        paving = mix(paving, flagstones(uv, -town.x, footprint, leans), square);
        lean   = mix(lean, leans, square);
    }
    // A kerb along street edges.
    paving *= 1.0 - 0.3 * (1.0 - smoothstep(0.3, 0.7, town.y)) * smoothstep(-0.45, -0.15, town.x);
    // Wet paving is darker and shinier than wet grass.
    paving *= 1.0 - (0.45 * habitat.weather.z);
    lean *= paved;
    return mix(color, paving, paved);
}

vec3 townAlbedo(vec3 land, vec2 uv, vec4 town, float footprint)
{
    vec2 lean;
    return townAlbedo(land, uv, town, footprint, lean);
}
