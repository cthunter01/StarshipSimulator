#version 450

// People, instanced: one body in every garment there is, of which each person leaves out what they
// do not wear, bent at the joints into the pose the CPU worked out for them
// (core/procgen/person_figure.h), so a crowd costs a few draw calls. The mesh stands 1.75 m tall
// facing +z with its feet at the origin; each instance shapes it to their build, poses it, scales
// it, stands it on the ground and turns it to face the way they are going.
#define UNIFORM_SET 1
#include "frame.glsl"
#include "habitat.glsl"
#include "people.glsl"

// Must match StarshipSimulator::Vertex.
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv;  // which piece, and how much of the light all round gets there
layout(location = 3) in uint inMaterial;
// Must match StarshipSimulator::PersonInstance. Angles in radians.
layout(location = 4) in vec4  inPlace;    // where their feet are, relative to the camera; their height over 1.75 m
layout(location = 5) in vec4  inForward;  // the way they face (habitat frame); how far up the hips are
layout(location = 6) in vec4  inLegL;     // hip, knee, ankle, out to the side
layout(location = 7) in vec4  inLegR;
layout(location = 8) in vec4  inArmL;     // swing, out to the side, elbow, forearm's twist
layout(location = 9) in vec4  inArmR;
layout(location = 10) in vec4 inHips;     // across, roll, yaw; the head's nod
layout(location = 11) in vec4 inBack;     // lean, to the side, twist; the head's yaw
layout(location = 12) in vec4 inBuild;    // stout, shoulders, hips, hem
layout(location = 13) in uvec4 inLook;    // people.glsl

layout(location = 0) out vec3 outNormal;
layout(location = 1) flat out uint outPiece;
layout(location = 2) out vec3 outCameraRelative;
layout(location = 3) flat out uvec4 outLook;
layout(location = 4) out vec3 outRest;  // where on the body, as the mesh has it
layout(location = 5) out float outOpen;

vec3 aboutX(vec3 v, float angle)
{
    float c = cos(angle);
    float s = sin(angle);
    return vec3(v.x, c * v.y - s * v.z, s * v.y + c * v.z);
}

vec3 aboutY(vec3 v, float angle)
{
    float c = cos(angle);
    float s = sin(angle);
    return vec3(c * v.x + s * v.z, v.y, c * v.z - s * v.x);
}

vec3 aboutZ(vec3 v, float angle)
{
    float c = cos(angle);
    float s = sin(angle);
    return vec3(c * v.x - s * v.y, s * v.x + c * v.y, v.z);
}

float hill(float x, float width) { return exp(-(x * x) / (width * width)); }

struct Point
{
    vec3 p;
    vec3 n;
};

// With the back: bent above the hips, all the way by the shoulders.
Point onBack(Point at, float share)
{
    vec3 joint = vec3(0.0, PERSON_SPINE, 0.0);
    at.p = joint + aboutX(aboutZ(aboutY(at.p - joint, inBack.z * share), inBack.y * share), inBack.x * share);
    at.n = aboutX(aboutZ(aboutY(at.n, inBack.z * share), inBack.y * share), inBack.x * share);
    return at;
}

// With the hips.
Point onHips(Point at)
{
    vec3 joint = vec3(0.0, PERSON_PELVIS, 0.0);
    at.p = joint + vec3(inHips.x, inForward.w, 0.0) + aboutZ(aboutY(at.p - joint, inHips.z), inHips.y);
    at.n = aboutZ(aboutY(at.n, inHips.z), inHips.y);
    return at;
}

// Down a leg. Cloth and skin bend over a hand's breadth at a joint, not along a line.
Point onLeg(Point at, bool foot, vec4 leg, float side)
{
    vec3  joint = vec3(side * PERSON_HIP_ACROSS, PERSON_ANKLE, 0.0);
    float y     = at.p.y;
    if (foot)
    {
        at.p = joint + aboutX(at.p - joint, leg.z);
        at.n = aboutX(at.n, leg.z);
        y    = PERSON_ANKLE;
    }
    float knee  = leg.y * smoothstep(PERSON_KNEE + 0.055, PERSON_KNEE - 0.055, y);
    joint.y     = PERSON_KNEE;
    at.p        = joint + aboutX(at.p - joint, knee);
    at.n        = aboutX(at.n, knee);
    joint.y     = PERSON_HIP;
    float hip   = leg.x * smoothstep(PERSON_HIP + 0.05, PERSON_HIP - 0.09, y);
    at.p        = joint + aboutZ(aboutX(at.p - joint, hip), leg.w);
    at.n        = aboutZ(aboutX(at.n, hip), leg.w);
    // The joint is where the hips have it, and the leg is not turned with them.
    Point hips = onHips(Point(joint, vec3(0.0)));
    at.p += hips.p - joint;
    return at;
}

// Down an arm, from the shoulder the back has carried along.
Point onArm(Point at, vec4 arm, float side)
{
    vec3  joint = vec3(side * PERSON_ARM_ACROSS, PERSON_ELBOW, 0.0);
    float bent  = smoothstep(PERSON_ELBOW + 0.045, PERSON_ELBOW - 0.045, at.p.y);
    at.p        = joint + aboutY(aboutX(at.p - joint, arm.z * bent), arm.w * bent);
    at.n        = aboutY(aboutX(at.n, arm.z * bent), arm.w * bent);
    joint.y     = PERSON_SHOULDER;
    at.p        = joint + aboutZ(aboutX(at.p - joint, arm.x), arm.y);
    at.n        = aboutZ(aboutX(at.n, arm.x), arm.y);
    at.p.x += side * PERSON_ARM_ACROSS * (inBuild.y - 1.0);
    return onHips(onBack(at, 1.0));
}

// What hangs from the waist round both legs: pushed ahead by the one in front and back by the one
// behind, and over the knees of someone sitting.
Point onLap(Point at, float reach)
{
    float right  = smoothstep(-0.11, 0.11, at.p.x);
    float ahead  = clamp(0.5 + at.p.z / 0.16, 0.0, 1.0);
    bool  sits   = activityOf(inLook) == PERSON_SITTING;
    float before = min(inLegL.x, inLegR.x);
    float behind = max(inLegL.x, inLegR.x);
    float hip    = mix(mix(inLegL.x, inLegR.x, right), mix(behind, before, ahead), sits ? 0.0 : 0.6);
    hip *= sits ? 1.0 : 0.82;
    float knee  = sits ? mix(inLegL.y, inLegR.y, right) * smoothstep(PERSON_KNEE + 0.06, PERSON_KNEE - 0.06, at.p.y) : 0.0;
    vec3  joint = vec3(0.0, PERSON_KNEE, 0.0);
    at.p        = joint + aboutX(at.p - joint, knee);
    at.n        = aboutX(at.n, knee);
    joint.y     = PERSON_HIP;
    float share = smoothstep(PERSON_HIP + 0.07, PERSON_HIP - reach, at.p.y);
    at.p        = joint + aboutX(at.p - joint, hip * share);
    at.n        = aboutX(at.n, hip * share);
    return onHips(at);
}

// The mesh's one build made theirs, before anything is bent.
Point shaped(Point at, uint piece)
{
    float stout = inBuild.x;
    float y     = at.p.y;
    if (piece == PIECE_TOP || piece == PIECE_SEAT || piece == PIECE_COAT || piece == PIECE_SKIRT)
    {
        // How broad they are at the shoulders and the hips, and round.
        float waist = smoothstep(0.94, 1.10, y);
        float chest = smoothstep(1.10, 1.34, y);
        float woman = float((inLook.z >> 30) & 1u);
        at.p.x *= mix(mix(inBuild.z, 1.05 - 0.11 * woman, waist), inBuild.y, chest) * (1.0 + 0.09 * stout);
        at.p.z *= 1.0 + 0.11 * stout;
        float front = smoothstep(0.0, 0.08, at.p.z);
        at.p.z += front * (0.075 * max(stout, 0.0) * hill(y - 1.04, 0.13) +
                           0.022 * woman * hill(y - 1.262, 0.070) * smoothstep(0.17, 0.09, abs(at.p.x)));
        at.p.z -= (1.0 - front) * 0.016 * woman * hill(y - 0.93, 0.08);
        if (piece == PIECE_TOP)
        {
            // A jacket stands off the body.
            float thick = ((inLook.z >> 28) & 1u) != 0u ? 0.012 : 0.0;
            at.p += at.n * thick * smoothstep(1.50, 1.42, y);
            // Its hem rides up on somebody's lap.
            float low = max(1.0 - y, 0.0);
            at.p.y += activityOf(inLook) == PERSON_SITTING ? 0.72 * low : 0.0;
        }
        if (piece == PIECE_SKIRT)
        {
            at.p.y = 1.0 - (1.0 - y) * inBuild.w;
        }
        return at;
    }
    if (piece == PIECE_SLEEVE || piece == PIECE_HAND)
    {
        vec3 axis = vec3(at.p.x > 0.0 ? PERSON_ARM_ACROSS : -PERSON_ARM_ACROSS, y, 0.0);
        at.p      = axis + (at.p - axis) * (1.0 + 0.10 * stout + (inBuild.y - 1.0) * 0.6);
        // Sleeves rolled up, or short: the rest of them drawn in under the skin.
        uint  sleeves = sleevesOf(inLook);
        float cuff    = sleeves == 0u ? 0.0 : sleeves == 1u ? 1.06 : 1.225;
        if (piece == PIECE_SLEEVE && y < cuff)
        {
            at.p = mix(axis, at.p, 0.3);
        }
        return at;
    }
    if (piece == PIECE_TROUSERS || piece == PIECE_LEG)
    {
        vec3 axis = vec3(at.p.x > 0.0 ? PERSON_HIP_ACROSS : -PERSON_HIP_ACROSS, y, 0.0);
        at.p      = axis + (at.p - axis) * (1.0 + 0.10 * stout);
    }
    if (piece == PIECE_RUCKSACK)
    {
        at.p.z -= 0.012 * (1.0 + stout);
    }
    return at;
}

void main()
{
    uint piece = uint(inUv.x + 0.5);
    outNormal  = vec3(0.0);
    outPiece   = piece;
    outCameraRelative = vec3(0.0);
    outLook    = inLook;
    outRest    = inPosition;
    outOpen    = inUv.y;
    if (!wears(inLook, piece))
    {
        gl_Position = vec4(0.0, 0.0, -1.0, 1.0);  // nowhere: all of its triangles are points
        return;
    }

    Point at   = shaped(Point(inPosition, inNormal), piece);
    float side = inPosition.x < 0.0 ? -1.0 : 1.0;
    vec4  arm  = side < 0.0 ? inArmL : inArmR;
    switch (inMaterial)
    {
        case PART_HEAD:
        case PART_HAIR:
        {
            float share = inMaterial == PART_HAIR ? 1.0 : smoothstep(PERSON_NECK - 0.05, PERSON_NECK + 0.03, inPosition.y);
            // What falls on the shoulders does not turn as far.
            share *= piece == PIECE_HAIR_LONG ? smoothstep(1.36, 1.52, inPosition.y) : 1.0;
            vec3 joint = vec3(0.0, PERSON_NECK, 0.0);
            at.p       = joint + aboutY(aboutX(at.p - joint, inHips.w * share), inBack.w * share);
            at.n       = aboutY(aboutX(at.n, inHips.w * share), inBack.w * share);
            at         = onHips(onBack(at, 1.0));
            break;
        }
        case PART_ARM_L:
        case PART_ARM_R:
            if (piece == PIECE_BASKET)
            {
                // It hangs straight down from the hand.
                vec3  grip = vec3(-PERSON_ARM_ACROSS, 0.74, 0.0);
                Point hand = onArm(Point(grip, vec3(0.0)), arm, side);
                at.p += hand.p - grip;
            }
            else
            {
                at = onArm(at, arm, side);
            }
            break;
        case PART_THIGH_L:
        case PART_THIGH_R:
        case PART_SHIN_L:
        case PART_SHIN_R:
            at = onLeg(at, piece == PIECE_SHOE, side < 0.0 ? inLegL : inLegR, side);
            break;
        default:
            if (piece == PIECE_SKIRT || piece == PIECE_COAT)
            {
                at = onLap(at, 0.12);
            }
            else if (piece == PIECE_RUCKSACK || piece == PIECE_SCARF)
            {
                at = onHips(onBack(at, 1.0));
            }
            else
            {
                at = onHips(onBack(at, smoothstep(PERSON_SPINE - 0.06, PERSON_SPINE + 0.30, inPosition.y)));
            }
            break;
    }

    // Stand them up: their own up is toward the axis, and they face along the ground.
    vec3 up      = localUp(inPlace.xyz + frame.cameraPosition.xyz);
    vec3 ahead   = normalize(inForward.xyz - (up * dot(inForward.xyz, up)));
    vec3 right   = cross(up, ahead);  // right-handed: mirroring it would flip every face
    mat3 frameOf = mat3(right, up, ahead);

    outCameraRelative = inPlace.xyz + frameOf * (at.p * inPlace.w);
    outNormal         = frameOf * at.n;
    gl_Position       = frame.viewProjection * vec4(outCameraRelative, 1.0);
}
