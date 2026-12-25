#pragma once

#include <array>
#include <cstdint>

#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/people.h"

// What a person looks like and how they hold themselves: their build and clothes follow from who
// they are, their pose from what they are doing and how far through it they are. One mesh carries
// every garment there is; shaders/person.vert leaves out what someone does not wear, and bends the
// rest at the joints given here.
namespace StarshipSimulator
{

/// Vertex materials of the person mesh: the part of the body each vertex moves with.
namespace person_part
{
inline constexpr std::uint32_t kHead   = 0;  // and the neck
inline constexpr std::uint32_t kHair   = 1;  // and hats
inline constexpr std::uint32_t kTorso  = 2;  // and the hips, and what hangs from them
inline constexpr std::uint32_t kArmL   = 3;  // on the side of -x
inline constexpr std::uint32_t kArmR   = 4;
inline constexpr std::uint32_t kThighL = 5;
inline constexpr std::uint32_t kThighR = 6;
inline constexpr std::uint32_t kShinL  = 7;  // and the foot
inline constexpr std::uint32_t kShinR  = 8;
}  // namespace person_part

/// What a vertex belongs to (its uv.x); a person wears those whose bit is set in their look.
/// Must match shaders/include/people.glsl.
enum class PersonPiece : std::uint8_t
{
    HEAD,
    NECK,
    HAND,  // and the forearm
    TOP,
    SLEEVE,
    SEAT,  // of the trousers
    TROUSERS,
    LEG,  // bare, or stockings
    SHOE,
    SKIRT,
    COAT,  // its tails
    HAIR_SHORT,
    HAIR_LONG,
    BUN,
    HAT,
    CAP,
    BEANIE,
    RUCKSACK,
    BASKET,
    SATCHEL,
    SCARF,
};
inline constexpr std::uint32_t kPersonPieces = 21;

/// Where the joints are in the mesh's own frame (metres, y up), as in shaders/include/people.glsl.
inline constexpr double kPersonHeightM    = 1.75;  // the mesh is built this tall
inline constexpr double kPersonHipM       = 0.92;
inline constexpr double kPersonHipAcrossM = 0.088;
inline constexpr double kPersonKneeM      = 0.48;
inline constexpr double kPersonAnkleM     = 0.08;
inline constexpr double kPersonShoulderM  = 1.41;
inline constexpr double kPersonArmAcrossM = 0.187;
inline constexpr double kPersonElbowM     = 1.12;

enum class Pattern : std::uint8_t
{
    PLAIN,
    CHECK,
    STRIPES,
    KNITTED,  // with a band of figures round the yoke
};

enum class Sleeves : std::uint8_t
{
    LONG,
    ROLLED,  // to below the elbow
    SHORT,
};

/// How somebody stands about.
enum class Stance : std::uint8_t
{
    EASY,
    POCKETS,
    ARMS_CROSSED,
    HAND_ON_HIP,
    HANDS_BEHIND,
    TALKING,
};

/// Everything about someone's looks. Colours are linear albedos.
struct PersonLook
{
    bool          woman  = false;
    bool          elder  = false;
    bool          young  = false;  // half grown
    std::uint32_t pieces = 0;      // a bit for each PersonPiece worn
    Vec3f         top{0.2F};
    Vec3f         bottom{0.1F};
    Vec3f         accent{0.1F};   // hat, bag, scarf
    std::uint8_t  hair      = 0;  // 0..5, shaders/person.frag
    bool          beard     = false;
    bool          open      = false;  // a jacket or a coat worn open over a shirt
    Pattern       pattern   = Pattern::PLAIN;
    Sleeves       sleeves   = Sleeves::LONG;
    Stance        stance    = Stance::EASY;
    float         stout     = 0.0F;  // -1 thin .. 1 stout
    float         shoulders = 1.0F;  // how broad, over the mesh's
    float         hips      = 1.0F;
    float         hem       = 1.0F;  // how far below the waist a skirt reaches, over the mesh's

    [[nodiscard]] bool wears(PersonPiece piece) const
    {
        return ((pieces >> static_cast<std::uint32_t>(piece)) & 1U) != 0U;
    }
};

/// Angles in radians, in the mesh's frame (x to their left, y up, z ahead). About x, positive
/// swings what hangs down backward.
struct LegPose
{
    double hip   = 0.0;  // the thigh, from hanging straight down
    double knee  = 0.0;  // the shin, from the thigh
    double ankle = 0.0;  // the foot, from square to the shin
    double out   = 0.0;  // the whole leg about z
};

struct ArmPose
{
    double swing = 0.0;  // the whole arm about x...
    double out   = 0.0;  // ...and about z
    double elbow = 0.0;  // the forearm about x
    double twist = 0.0;  // the forearm about the upper arm
};

struct PersonPose
{
    Vec2d  shift{0.0};     // the hips, across and up (metres in the mesh's frame)
    double roll    = 0.0;  // the hips about z
    double yaw     = 0.0;  // and about y
    double lean    = 0.0;  // the back about x (positive: forward), from the hips up
    double side    = 0.0;  // about z
    double twist   = 0.0;  // about y
    double headYaw = 0.0;
    double headNod = 0.0;
    // The left of the picture first, as in person_part: -x, then +x.
    std::array<LegPose, 2> legs;
    std::array<ArmPose, 2> arms;
};

[[nodiscard]] PersonLook lookOf(const Person& person);
[[nodiscard]] PersonPose poseOf(const Person& person, const PersonLook& look);

/// Where a pose puts an ankle (side 0: -x, 1: +x), in the mesh's frame with the feet's ground at
/// y = 0: what the shader does to the mesh there.
[[nodiscard]] Vec3d ankleOf(const PersonPose& pose, int side);

/// Everything anybody wears on one body, standing straight, 1.75 m tall, feet at the origin, facing
/// +z. `coarseness` 0 is for near by, 2 for the far side of a square. uv.x says which PersonPiece,
/// uv.y how much of the light all round gets there.
inline constexpr int  kPersonDetails = 3;
[[nodiscard]] CpuMesh buildPersonMesh(int coarseness = 0);

}  // namespace StarshipSimulator
