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
// least that can be made out (m): joints narrower than that are drawn wider and fainter; jointed: how
// much of each set of joints shows (one that runs along the face would show as contour lines).
RockBlock rockBlock(vec3 q, float run, float size, float soft, vec2 jointed)
{
    // The beds dip a little and are not quite plane.
    float level  = (q.z + 0.13 * q.x - 0.09 * q.y + 0.55 * size * (valueNoise(q.xy / (9.0 * size)) - 0.5)) / size;
    // Old faults: every few paces the beds go on a bit higher or lower.
    vec2  joint  = vec2(0.891 * q.x + 0.454 * q.y, 0.891 * q.y - 0.454 * q.x) / size;
    joint += 0.42 * vec2(valueNoise(q.xy / (2.1 * size) + 3.1), valueNoise(q.xy / (2.1 * size) + 17.7));
    level += hash12(floor(joint / 2.9) + 11.0);
    // Beds come in threes, no two of a thickness: a massive one, a few thin ones, and so on.
    float three  = floor(level / 3.0);
    vec2  parts  = vec2(0.36, 1.62) + vec2(1.05, 1.02) * vec2(hash12(vec2(three, 5.3)), hash12(vec2(three, 9.1)));
    float within = level - 3.0 * three;
    float which  = step(parts.x, within) + step(parts.y, within);
    float base   = which < 0.5 ? 0.0 : (which < 1.5 ? parts.x : parts.y);
    float thick  = (which < 0.5 ? parts.x : (which < 1.5 ? parts.y : 3.0)) - base;
    float bed    = 3.0 * three + which;
    float up     = (within - base) / thick;
    float own    = hash12(vec2(bed, 3.7));
    float other  = fract(own * 7.3);
    // Joints cut each bed on its own lines, seldom plumb; the thick beds into longer blocks. Here
    // and there one has never opened, and two blocks are one.
    joint.x += (own - 0.5) * 1.1 * up * thick;
    joint.y += (other - 0.5) * 0.9 * up * thick;
    vec2  wide   = vec2(1.0 + 0.8 * own, 0.9 + 0.7 * other) * (0.62 + 0.46 * thick);
    vec2  at     = joint / wide + 19.0 * vec2(own, fract(own * 5.1));
    vec2  cell   = floor(at);
    vec2  f      = at - cell;
    vec2  pair   = floor(0.5 * cell);
    if (hash12(pair + 31.0 * own) < 0.45)
    {
        f.x  = 0.5 * at.x - pair.x;
        cell = vec2(2.0 * pair.x + 0.5, cell.y);
        wide.x *= 2.0;
    }
    vec2  toEdge = min(f, 1.0 - f) * size * wide + (1.0 - jointed) * size;

    RockBlock block;
    block.pick  = hash13(vec3(cell, bed));
    block.bed   = own;
    // Every block has kept a different share of its ledge; soft beds have lost most of theirs, and
    // some lie flush with the next.
    // Toward its joints a block is worn back to what its neighbours have in common.
    float whole = smoothstep(0.0, 0.17 * size, min(min(f.x, 1.0 - f.x) * wide.x, min(f.y, 1.0 - f.y) * wide.y) * size);
    float kept  = mix(0.75, mix(0.30, 1.25, block.pick), whole) * mix(0.10, 1.0, smoothstep(0.22, 0.55, other));
    float sill  = min(ROCK_TREAD / thick, 0.5);  // how much of its height is its top
    block.tread = smoothstep(1.0 - sill, 1.0 - 0.35 * sill, up) * smoothstep(0.22, 0.55, kept);
    float stair = up < 1.0 - sill ? up / (1.0 - sill) : (1.0 - up) / sill;
    float gap   = min(min(toEdge.x, toEdge.y), min(up, 1.0 - up) * thick * size * 1.4 + 0.03 * size);
    float open  = mix(0.012, 0.11, pow(hash12(cell.yx + 7.0 * bed), 2.0));  // some joints have opened, some not
    float seen  = open * size + soft;
    block.crack = 1.0 - (1.0 - smoothstep(0.0, seen, gap)) * open * size / seen;
    block.foot  = smoothstep(0.0, 0.30 / max(thick, 0.6), up);
    // Its face looks its own way, a little.
    vec2  turned = vec2(fract(block.pick * 13.7), fract(block.pick * 29.3)) - 0.5;
    block.stands = size * (ROCK_STAIR * min(run, 1.15) * min(thick, 1.5) * stair * kept +
                           whole * (0.26 * (block.pick - 0.5) + 0.44 * dot(turned, f - 0.5))) -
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

// How much each set of joints shows on a face: those that lie along it do not. turn: how the rock is
// turned from where it is; outward, steep: the way the ground falls, on its plan, and how fast.
vec2 rockJointed(mat3 turn, vec2 outward, float steep)
{
    vec3 face   = normalize(vec3(outward * steep, 1.0));
    vec2 across = vec2(length(cross(normalize(vec3(0.891, 0.454, 0.0) * turn), face)),
                       length(cross(normalize(vec3(-0.454, 0.891, 0.0) * turn), face)));
    return smoothstep(vec2(0.25), vec2(0.55), across);
}

// The distance round starts again from nothing along one line, and beds laid out by it would tear
// apart there. So the ones that begin on its near side go on a few paces over it, to an old fault
// that wanders up the face: a crag may well have one.
vec3 rockPlace(vec3 q)
{
    float round_ = 2.0 * PI * landscape.heights.w;
    float fault  = 1.0 + 3.5 * valueNoise(q.yz / vec2(4.7, 2.9));
    return q.x > round_ - fault ? vec3(q.x - round_, q.yz) : q;
}

// The rock as the terrain is shaped by it: its blocks, on buttresses several times their size.
// slope: d(height) / d(round, along).
RockBlock rockShape(vec3 q, vec2 slope)
{
    q                 = rockPlace(q);
    float     steep   = max(length(slope), 1e-3);
    float     run     = 1.0 / max(steep, 0.6);
    vec2      jointed = rockJointed(mat3(1.0), -slope / steep, steep);
    RockBlock block   = rockBlock(q, run, 0.95, 0.06, jointed);
    // (Not so far back that a block looks like a hole.)
    block.stands = max(block.stands + 0.62 * rockBlock(q + 63.0, run, 2.9, 0.06, jointed).stands, -0.28);
    return block;
}

// How much of it the terrain's vertices follow, by distance (m).
float rockShaped(float away) { return 1.0 - smoothstep(0.5 * ROCK_SHAPED_M, ROCK_SHAPED_M, away); }
