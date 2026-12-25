// Bare rock on steep ground: beds laid down level and since tilted, cut by joints into blocks, each
// of which has weathered back by its own amount. It is all worked out in three dimensions from
// where the rock is, never from a flat plan, so that no slope stretches it. Close by, the terrain's
// vertices are pushed out along it, so its ledges are really there; the same shape gives every
// pixel its normal, however far off. Include noise.glsl and terrain_colors.glsl first.

// How far out a bed's edge stands from the slope behind it (as a share of a whole stair).
const float ROCK_STAIR = 0.80;
// How much of a bed's height is its sloping top, where soil and moss lie.
const float ROCK_TREAD = 0.24;
// The terrain's vertices follow the rock to here (m), fading out from half way.
const float ROCK_SHAPED_M = 95.0;

struct RockBlock
{
    float stands; // how far it stands out from the slope, level with the ground's plan (m)
    float tread;  // 1 on its top, 0 on its face
    float crack;  // 0 in the joints round it .. 1
    float foot;   // 0 where its face stands on the bed below .. 1
    float pick;   // a random number for its colour
    float bed;    // and one for the bed it belongs to
};

// q: metres round, along and up; run: metres out for each metre up, as the slope lies; soft: the
// least that can be made out (m): joints narrower than that are drawn wider and fainter.
RockBlock rockBlock(vec3 q, float run, float size, float soft)
{
    // The beds dip a little and are not quite plane.
    float level  = (q.z + 0.13 * q.x - 0.09 * q.y + 0.55 * size * (valueNoise(q.xy / (9.0 * size)) - 0.5)) / size;
    // Old faults: every few paces the beds go on a bit higher or lower.
    vec2  joint  = vec2(0.891 * q.x + 0.454 * q.y, 0.891 * q.y - 0.454 * q.x) / size;
    joint += 0.42 * vec2(valueNoise(q.xy / (2.1 * size) + 3.1), valueNoise(q.xy / (2.1 * size) + 17.7));
    level += hash12(floor(joint / 2.9) + 11.0);
    // Some beds are thick, some thin.
    level += 0.30 * sin(level * 2.1) + 0.12 * sin(level * 4.7 + 1.0);
    float bed    = floor(level);
    float up     = level - bed;
    float own    = hash12(vec2(bed, 3.7));
    vec2  at     = joint / vec2(1.05 + 0.9 * own, 0.9 + 0.8 * fract(own * 7.3)) + 19.0 * vec2(own, fract(own * 5.1));
    vec2  cell   = floor(at);
    vec2  f      = at - cell;
    vec2  toEdge = min(f, 1.0 - f) * size;

    RockBlock block;
    block.pick  = hash13(vec3(cell, bed));
    block.bed   = own;
    float top   = smoothstep(1.0 - ROCK_TREAD, 1.0 - 0.35 * ROCK_TREAD, up);
    block.tread = top;
    float stair = up < 1.0 - ROCK_TREAD ? up / (1.0 - ROCK_TREAD) : (1.0 - up) / ROCK_TREAD;
    // Every block has kept a different share of its ledge; soft beds have lost most of theirs.
    float kept  = mix(0.35, 1.25, block.pick) * mix(0.45, 1.0, smoothstep(0.12, 0.35, own));
    float gap   = min(min(toEdge.x, toEdge.y), min(up, 1.0 - up) * size * 1.4 + 0.03 * size);
    float open  = mix(0.02, 0.11, hash12(cell.yx + 7.0 * bed));  // some joints have opened, some not
    float seen  = open * size + soft;
    block.crack = 1.0 - (1.0 - smoothstep(0.0, seen, gap)) * open * size / seen;
    block.foot  = smoothstep(0.0, 0.30, up);
    block.stands   = size * (ROCK_STAIR * min(run, 1.15) * stair * kept + 0.20 * (block.pick - 0.5)) -
                  0.07 * size * (1.0 - block.crack);
    return block;
}

// How bare the ground is, 0 .. 1: rock comes through turf in patches, more the steeper it is. slope:
// rise over run, less what the floor itself leans.
float rockBare(float slope, vec3 p)
{
    if (slope < 0.55)
    {
        return 0.0;  // no patch reaches so far down
    }
    float patches = 0.62 * (valueNoise3(p / 7.0) - 0.5) + 0.34 * (valueNoise3(p / 2.3) - 0.5);
    return smoothstep(0.84, 0.97, slope + patches * smoothstep(0.35, 0.8, slope));
}

// The rock as the terrain is shaped by it: its blocks, on buttresses several times their size.
RockBlock rockShape(vec3 q, float slope)
{
    float     run   = 1.0 / max(slope, 0.6);
    RockBlock block = rockBlock(q, run, 0.95, 0.06);
    // (Not so far back that a block looks like a hole.)
    block.stands = max(block.stands + 0.62 * rockBlock(q + 63.0, run, 2.9, 0.06).stands, -0.28);
    return block;
}

// How much of it the terrain's vertices follow, by distance (m).
float rockShaped(float away) { return 1.0 - smoothstep(0.5 * ROCK_SHAPED_M, ROCK_SHAPED_M, away); }
