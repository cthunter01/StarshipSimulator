#pragma once

#include <optional>
#include <vector>

#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/SimplexNoise.h"

// The valleys' water and woods. Water in a habitat is shallow: every tonne of it presses on the
// hull, so the rivers and lakes are wading depth. Their surfaces are equipotentials of spin
// gravity, cylinders around the axis, so a lake curves up with the floor. The rivers cannot run
// downhill (the floor is level along the axis): they are pumped streams, kept moving the way a
// fountain is.
namespace StarshipSimulator
{

/// Height of the water surface and the deepest water, in metres, measured like terrain height:
/// toward the axis from the floor datum.
inline constexpr double kWaterLevelM = -0.4;
inline constexpr double kWaterDepthM = 1.1;
/// How far the flat meadows beside the water reach, on land wide enough for them.
inline constexpr double kFloodplainM = 220.0;

/// Round every lake drawn in a habitat's file runs a gravel path: its middle this far from the
/// shore (Landscape::shoreDistance), and half as wide as this. shaders/include/landscape.glsl has
/// the same.
inline constexpr double kShorePathM          = 9.0;
inline constexpr double kShorePathHalfWidthM = 0.95;

/// Where the habitat's land is: what the landscape needs from the habitat geometry. An O'Neill
/// cylinder's valleys are described by the strips; a band of land running round the axis by
/// `around`.
struct LandscapeFrame
{
    double                  radiusM         = 4000.0;
    double                  floorZMin       = -12000.0;
    double                  floorZMax       = 12000.0;
    int                     stripCount      = 3;
    double                  stripAngle      = 0.0;  // radians between window centres
    double                  windowHalfAngle = 0.0;  // radians
    std::optional<LandBand> around;
    // Where the floor rises away from the band's middle line (a sphere), water lies level and
    // stays within this far of it (arc metres); unset where the floor is level.
    std::optional<double> waterReachM;
    // A torus divided into sections of town and farmland keeps its lakes in the farmland (the odd
    // sections), clear of their middles, where the spokes come down.
    int sections = 0;
};

/// A lake: an ellipse on the land, longer along its band than across.
struct Lake
{
    int    valley      = 0;    // its band
    double z           = 0.0;  // centre
    double theta       = 0.0;  // centre (radians)
    double halfLengthM = 0.0;  // along the band (in a valley: along the axis)
    double halfWidthM  = 0.0;  // across it
    Vec2d  plan{0.0};          // its centre on the band's plan (drawn, or on a band running round)
    // A lake drawn in the habitat's file: its shape, instead of the ellipse.
    std::optional<LakeSpec> drawn;
    double                  scale = 1.0;  // how a drawn one compares with the big ones
};

/// Signed distance (m) from a point on a drawn lake's own plan to its shore, negative in the water.
[[nodiscard]] double drawnLakeDistance(const LakeSpec& lake, const Vec2d& local);

class Landscape
{
public:
    Landscape(const TerrainSpec& terrain, const LandscapeFrame& frame);

    [[nodiscard]] bool                     hasRivers() const { return riverHalfWidthM_ > 0.0; }
    [[nodiscard]] const std::vector<Lake>& lakes() const { return lakes_; }

    /// The river's centreline in valley `valley` at axial position z (radians).
    [[nodiscard]] double riverAngle(int valley, double z) const;
    /// On a band running round the axis: the river's centreline across the band (plan x) at a
    /// distance along it (plan y), and how fast it swings across (d x / d y).
    [[nodiscard]] Vec2d riverAcross(double alongM) const;
    /// The deepest the water gets, far from any shore (m).
    [[nodiscard]] double deepestM() const { return deepestM_; }
    /// How wide the flat meadows beside the water are here.
    [[nodiscard]] double floodplainM() const { return floodplainM_; }

    /// Signed distance along the floor from (z, theta) to the nearest shore, in metres: negative in
    /// the water. Large (at least `far`) away from all water; cheap to evaluate beyond that.
    [[nodiscard]] double shoreDistance(double z, double theta, double far = 1000.0) const;

    /// The same to the bank of the nearest river alone; `far` where there is none.
    [[nodiscard]] double riverBankDistance(double z, double theta, double far = 1000.0) const;

    /// How strongly the land here tends toward woods, 0..1, before the geometry rules them out
    /// (water, walkways, cliffs). About `forestCover` of the floor has a value over one half.
    [[nodiscard]] double woodland(double z, double theta) const;

    /// Terrain height near water: the bed, the banks and the flat floodplain, blended into the
    /// natural height `natural` farther away. `shore` from shoreDistance(); `level` is the water's
    /// surface there (HabitatGeometry::waterLevelAt), lower than kWaterLevelM where the floor rises
    /// away from the water.
    [[nodiscard]] static double shapeNearWater(double natural, double shore,
                                               double floodplainM = kFloodplainM,
                                               double level       = kWaterLevelM,
                                               double deepestM    = kWaterDepthM);
    /// The same, with this landscape's own floodplain.
    [[nodiscard]] double shape(double natural, double shore, double level = kWaterLevelM) const
    {
        return shapeNearWater(natural, shore, floodplainM_, level, deepestM_);
    }

private:
    [[nodiscard]] double riverDistance(int valley, double z, double theta) const;
    [[nodiscard]] double meanderAngle(int valley, double z) const;  // from the noise
    [[nodiscard]] double lakeDistance(const Lake& lake, double z, double theta) const;
    [[nodiscard]] int    valleyAt(double theta) const;
    /// The river's course in a valley: its meander, led through the lakes drawn on its way.
    [[nodiscard]] double courseAngle(int valley, double z) const;
    void                 placeLakesByChance(const TerrainSpec& terrain, int valley);
    /// A shore distance with the islands of a drawn lake standing clear of any river through it.
    [[nodiscard]] double withIslands(double shore, const Lake& lake, const Vec2d& local) const;
    // Bands running round the axis.
    void                 planAround(const TerrainSpec& terrain);
    void                 placeDrawnLakes(const TerrainSpec& terrain);
    [[nodiscard]] double drawnShore(const Lake& lake, const Vec2d& local) const;
    /// How far bays, points and nicks push a drawn shore about (m).
    [[nodiscard]] double shoreDetail(const Lake& lake, const Vec2d& local) const;
    [[nodiscard]] double aroundMeander(double alongM) const;
    [[nodiscard]] double aroundShoreDistance(double z, double theta, double far) const;

    LandscapeFrame        frame_;
    double                floodplainM_     = kFloodplainM;
    double                deepestM_        = kWaterDepthM;
    double                riverHalfWidthM_ = 0.0;
    double                meanderM_        = 0.0;  // amplitude of the river's swing
    double                riverZMin_       = 0.0;
    double                riverZMax_       = 0.0;
    double                woodsThreshold_  = 0.0;
    std::vector<Lake>     lakes_;
    std::vector<LakeSpec> drawnLakes_;  // from the habitat's file
    // The rivers' centrelines (theta) and their slant (d arc / d z), tabulated along z.
    std::vector<std::vector<Vec2d>> riverTable_;
    double                          riverTableStep_ = 1.0;
    SimplexNoise                    meander_;
    SimplexNoise                    woods_;
};

}  // namespace StarshipSimulator
