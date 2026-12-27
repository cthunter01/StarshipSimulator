#include "StarshipSimulator/core/procgen/tree_models.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <thread>
#include <utility>
#include <vector>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/habitat/tree_species.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/leaf_atlas.h"
#include "StarshipSimulator/core/procgen/tree_kit.h"

namespace StarshipSimulator
{

namespace
{

// Trees are grown in metres at their species' usual height, then scaled to one unit.

/// How a broadleaf (or a pine) of a species grows.
struct Habit
{
    double heightM  = 18.0;
    double trunkM   = 0.40;  // radius at the foot
    double leaderTo = 0.4;   // the trunk runs this far up before it divides (1: to the top)
    double lean     = 0.03;  // how far it bends on the way, as a share of the height
    int    stems    = 1;
    // The crown: from `base` to the top, `radius` at its widest, which is at `widest` of its way
    // up.
    double base   = 0.18;
    double radius = 0.43;
    double widest = 0.42;
    double full   = 0.6;  // the outline's power: small values are blunt, 1 pointed
    // Its clumps of foliage, and the sprays in them.
    int       clumps = 25;
    double    clumpM = 2.25;  // radius
    double    flat   = 0.75;  // a clump's height for its width
    int       sprays = 520;   // places a bough ends
    double    cardM  = 1.25;  // size of a card
    int       cards  = 2;     // at each place
    double    hang   = 0.0;   // 0 the sprays reach out and up, 1 they hang
    double    rise   = 0.25;  // how much the boughs turn upward as they grow
    double    acute  = 0.6;   // how far below what it reaches for a bough leaves the trunk
    LeafSpray spray  = LeafSpray::OAK;
};

Habit habitOf(TreeSpecies species)
{
    switch (species)
    {
        case TreeSpecies::BROADLEAF:
            return {};
        case TreeSpecies::POPLAR:
            return {.heightM  = 24.0,
                    .trunkM   = 0.36,
                    .leaderTo = 0.96,
                    .lean     = 0.012,
                    .base     = 0.08,
                    .radius   = 0.095,
                    .widest   = 0.40,
                    .full     = 0.55,
                    .clumps   = 34,
                    .clumpM   = 1.25,
                    .flat     = 1.9,
                    .sprays   = 420,
                    .cardM    = 1.15,
                    .cards    = 2,
                    .hang     = 0.0,
                    .rise     = 0.75,
                    .acute    = 2.6,
                    .spray    = LeafSpray::POPLAR};
        case TreeSpecies::BIRCH:
            return {.heightM  = 16.0,
                    .trunkM   = 0.17,
                    .leaderTo = 0.93,
                    .lean     = 0.035,
                    .base     = 0.26,
                    .radius   = 0.185,
                    .widest   = 0.38,
                    .full     = 0.75,
                    .clumps   = 22,
                    .clumpM   = 1.25,
                    .flat     = 1.0,
                    .sprays   = 330,
                    .cardM    = 1.20,
                    .cards    = 2,
                    .hang     = 0.75,
                    .rise     = 0.45,
                    .acute    = 1.3,
                    .spray    = LeafSpray::BIRCH};
        case TreeSpecies::WILLOW:
            return {.heightM  = 11.0,
                    .trunkM   = 0.38,
                    .leaderTo = 0.26,
                    .lean     = 0.06,
                    .stems    = 2,
                    .base     = 0.20,
                    .radius   = 0.46,
                    .widest   = 0.55,
                    .full     = 0.5,
                    .clumps   = 20,
                    .clumpM   = 1.7,
                    .flat     = 0.8,
                    .sprays   = 400,
                    .cardM    = 1.55,
                    .cards    = 2,
                    .hang     = 0.92,
                    .rise     = 0.35,
                    .acute    = 0.7,
                    .spray    = LeafSpray::WILLOW};
        case TreeSpecies::ALDER:
            return {.heightM  = 14.0,
                    .trunkM   = 0.20,
                    .leaderTo = 0.90,
                    .lean     = 0.03,
                    .stems    = 2,
                    .base     = 0.16,
                    .radius   = 0.225,
                    .widest   = 0.36,
                    .full     = 0.7,
                    .clumps   = 24,
                    .clumpM   = 1.35,
                    .flat     = 0.8,
                    .sprays   = 360,
                    .cardM    = 1.15,
                    .cards    = 2,
                    .hang     = 0.1,
                    .rise     = 0.3,
                    .acute    = 1.0,
                    .spray    = LeafSpray::ALDER};
        case TreeSpecies::PINE:
            return {.heightM  = 19.0,
                    .trunkM   = 0.27,
                    .leaderTo = 0.88,
                    .lean     = 0.045,
                    .base     = 0.52,
                    .radius   = 0.20,
                    .widest   = 0.55,
                    .full     = 0.5,
                    .clumps   = 15,
                    .clumpM   = 1.45,
                    .flat     = 0.5,
                    .sprays   = 290,
                    .cardM    = 0.80,
                    .cards    = 4,
                    .hang     = 0.0,
                    .rise     = 0.3,
                    .acute    = 0.5,
                    .spray    = LeafSpray::PINE};
        case TreeSpecies::BUSH:
            return {.heightM  = 2.8,
                    .trunkM   = 0.035,
                    .leaderTo = 0.2,
                    .lean     = 0.08,
                    .stems    = 5,
                    .base     = 0.02,
                    .radius   = 0.62,
                    .widest   = 0.45,
                    .full     = 0.45,
                    .clumps   = 13,
                    .clumpM   = 0.55,
                    .flat     = 0.85,
                    .sprays   = 130,
                    .cardM    = 0.78,
                    .cards    = 2,
                    .hang     = 0.05,
                    .rise     = 0.4,
                    .acute    = 0.4,
                    .spray    = LeafSpray::BUSH};
        case TreeSpecies::CONIFER:
            return {.heightM  = 24.0,
                    .trunkM   = 0.30,
                    .leaderTo = 1.0,
                    .lean     = 0.008,
                    .radius   = 0.165,
                    .cardM    = 1.6,
                    .spray    = LeafSpray::SPRUCE};
    }
    return {};
}

/// A joint of the tree: where a length of bough ends that began at its parent.
struct Joint
{
    Vec3d       at{0.0};
    std::size_t parent = 0;  // its own index at the foot of a stem
    double      radius = 0.0;
};

/// A card of leaves to be.
struct Card
{
    Vec3d  middle{0.0};
    Vec3d  halfAcross{0.0};
    Vec3d  halfAlong{0.0};
    Vec3d  outward{0.0};   // which way the clump it belongs to faces here
    double flex    = 0.0;  // how far out along the boughs it hangs, 0..1
    double phase   = 0.0;
    double open    = 1.0;  // to the sky
    int    drawing = 0;
};

struct Clump
{
    Vec3d  middle{0.0};
    double radius = 1.0;
};

double lengthOr(const Vec3d& v, double least)
{
    return std::max(glm::length(v), least);
}

Vec3d unit(const Vec3d& v)
{
    return v / lengthOr(v, 1e-9);
}

/// A random vector inside the unit ball.
Vec3d inBall(SplitMix64& random)
{
    Vec3d p(2.0);
    while (glm::dot(p, p) > 1.0)
    {
        const double x = random.uniform(-1.0, 1.0);
        const double y = random.uniform(-1.0, 1.0);
        const double z = random.uniform(-1.0, 1.0);
        p              = Vec3d(x, y, z);
    }
    return p;
}

/// The crown's radius (m) at a share t of the way up it.
double crownRadius(const Habit& habit, double t)
{
    if (t <= 0.0 || t >= 1.0)
    {
        return 0.0;
    }
    // Bent so that the sine's top comes at `widest`.
    const double bend = std::log(0.5) / std::log(habit.widest);
    return habit.radius * habit.heightM * std::pow(std::sin(kPi * std::pow(t, bend)), habit.full);
}

class TreeGrower
{
public:
    TreeGrower(TreeSpecies species, std::size_t variant)
      : species_(species),
        habit_(habitOf(species)),
        random_(hashSeed(0x7EE0, (static_cast<std::uint64_t>(species) * 16) + variant))
    {
    }

    TreeModel grow()
    {
        if (species_ == TreeSpecies::CONIFER)
        {
            growSpruce();
        }
        else
        {
            growCrown();
        }
        thicken();
        shadeCards();
        rankCards();
        TreeModel model;
        addWood(model);
        addCards(model);
        model.crown = measureCrown();
        return model;
    }

private:
    // ---- Growing -------------------------------------------------------------------------------

    std::size_t addJoint(const Vec3d& at, std::size_t parent)
    {
        joints_.push_back({.at = at, .parent = parent});
        return joints_.size() - 1;
    }

    /// A stem from the ground, bending gently, `to` metres up. Returns its last joint.
    std::size_t addStem(double to, double lean, double turn, double foot)
    {
        const Vec3d  way(std::cos(turn), 0.0, std::sin(turn));
        const Vec3d  aside(-way.z, 0.0, way.x);
        const double wiggle = random_.uniform(0.6, 1.4) * habit_.lean * 0.5;
        const double phase  = random_.uniform(0.0, 2.0 * kPi);
        const double step   = std::min(kStepM, 0.12 * habit_.heightM);
        const int    count  = std::max(2, static_cast<int>(std::ceil(to / step)));
        std::size_t  last   = joints_.size();
        for (int i = 0; i <= count; ++i)
        {
            const double t      = static_cast<double>(i) / count;
            const double height = t * to;
            const double share  = height / habit_.heightM;
            const Vec3d  at =
                (way * (foot + (lean * share * std::sqrt(share)))) +
                (aside * wiggle * habit_.heightM * std::sin((share * 5.0) + phase) * share) +
                Vec3d(0.0, height, 0.0);
            last = i == 0 ? addJoint(at, joints_.size()) : addJoint(at, last);
        }
        return last;
    }

    void growCrown()
    {
        const double height = habit_.heightM;
        const double turn   = random_.uniform(0.0, 2.0 * kPi);
        for (int s = 0; s < habit_.stems; ++s)
        {
            const double angle = turn + (2.0 * kPi * s / habit_.stems) + random_.uniform(-0.5, 0.5);
            const double lean =
                habit_.lean * height * random_.uniform(0.5, 1.5) * (habit_.stems > 1 ? 3.0 : 1.0);
            const double to   = habit_.leaderTo * height * random_.uniform(0.90, 1.0);
            const double foot = habit_.stems > 1 ? 1.2 * habit_.trunkM : 0.0;
            addStem(to, lean, angle, foot);
        }
        placeClumps();
        std::vector<Vec3d>       targets;
        std::vector<std::size_t> clumpOf;
        targets.reserve(static_cast<std::size_t>(habit_.sprays));
        double total = 0.0;
        for (const Clump& clump : clumps_)
        {
            total += clump.radius * clump.radius;
        }
        for (std::size_t c = 0; c < clumps_.size(); ++c)
        {
            const Clump& clump = clumps_[c];
            const int    count = std::max(
                3,
                static_cast<int>(std::lround(habit_.sprays * clump.radius * clump.radius / total)));
            for (int i = 0; i < count; ++i)
            {
                // Mostly in the clump's outer half, and more on top of it than under it.
                Vec3d        p    = inBall(random_);
                const double far  = lengthOr(p, 1e-6);
                const double want = random_.uniform(0.55, 1.0);
                p *= want / far;
                p.y            = p.y < -0.3 ? -0.3 - (0.4 * (p.y + 0.3)) : p.y;
                const Vec3d at = clump.middle + (p * clump.radius * Vec3d(1.0, habit_.flat, 1.0));
                targets.emplace_back(at.x, std::max(at.y, 0.05 * height), at.z);
                clumpOf.push_back(c);
            }
        }
        const std::vector<std::size_t> ends = reachFor(targets);
        for (std::size_t i = 0; i < targets.size(); ++i)
        {
            dress(targets[i], ends[i], clumps_[clumpOf[i]]);
        }
    }

    void placeClumps()
    {
        const double height = habit_.heightM;
        const double bottom = habit_.base * height;
        const double turn   = random_.uniform(0.0, 2.0 * kPi);
        for (int i = 0; i < habit_.clumps; ++i)
        {
            // Evenly up the crown, a golden angle apart round it, every one a little out of place.
            const double lift   = (i + random_.uniform(0.1, 0.9)) / habit_.clumps;
            const double t      = 0.06 + (0.90 * lift);
            const double angle  = turn + (i * 2.39996) + random_.uniform(-0.45, 0.45);
            const double radius = habit_.clumpM * random_.uniform(0.62, 1.38) *
                                  (1.0 - (0.35 * std::max(0.0, (t - 0.7) / 0.3)));
            const double edge   = std::max(0.0, crownRadius(habit_, t) - (0.75 * radius));
            const double out    = edge * std::sqrt(random_.uniform(0.35, 1.0));
            const double y =
                std::min(bottom + (t * (height - bottom)), height - (0.95 * radius * habit_.flat));
            const Vec3d axis = stemAt(y);
            clumps_.push_back({.middle = Vec3d(axis.x + (out * std::cos(angle)), y,
                                               axis.z + (out * std::sin(angle))),
                               .radius = radius});
        }
    }

    /// Where the (first) stem is at a height, or straight above where it ended.
    [[nodiscard]] Vec3d stemAt(double y) const
    {
        Vec3d at = joints_.front().at;
        for (std::size_t i = 1; i < joints_.size() && joints_[i].parent == i - 1; ++i)
        {
            at = joints_[i].at;
            if (at.y >= y)
            {
                break;
            }
        }
        return at;
    }

    /// How much a bough at `from` would rather not be the one that grows to `to`: distance, plus a
    /// penalty for reaching level or down, so boughs leave the trunk below what they reach for --
    /// but not so far below that they would spring from its clear foot.
    [[nodiscard]] double reluctance(const Vec3d& from, const Vec3d& to) const
    {
        const Vec3d  d     = to - from;
        const double flat  = std::hypot(d.x, d.z);
        const double want  = 0.5 * habit_.acute * flat;  // how far below it should start
        const double clear = 0.95 * habit_.base * habit_.heightM;
        return glm::length(d) + (0.7 * habit_.acute * std::max(0.0, want - d.y)) +
               (5.0 * std::max(0.0, clear - from.y));
    }

    /// How far growing toward some targets has come: the joint nearest to each, how reluctantly a
    /// bough would grow on from there, and whether it is there (or given up).
    struct Reaching
    {
        explicit Reaching(std::size_t targets)
          : nearest(targets, 0), cost(targets, std::numeric_limits<double>::max()), done(targets)
        {
        }
        std::vector<std::size_t> nearest;
        std::vector<double>      cost;
        std::vector<bool>        done;
    };

    /// Takes the joints from `first` on into account.
    void consider(const std::vector<Vec3d>& targets, Reaching& reaching, std::size_t first,
                  double reachedM) const
    {
        for (std::size_t t = 0; t < targets.size(); ++t)
        {
            if (reaching.done[t])
            {
                continue;
            }
            for (std::size_t j = first; j < joints_.size(); ++j)
            {
                const double c = reluctance(joints_[j].at, targets[t]);
                if (c < reaching.cost[t])
                {
                    reaching.cost[t]    = c;
                    reaching.nearest[t] = j;
                }
            }
            reaching.done[t] =
                glm::distance(joints_[reaching.nearest[t]].at, targets[t]) < reachedM;
        }
    }

    /// What pulls on each joint, in the order the joints were first pulled on.
    [[nodiscard]] std::vector<std::pair<std::size_t, Vec3d>> pullsOf(
        const std::vector<Vec3d>& targets, const Reaching& reaching) const
    {
        std::vector<std::pair<std::size_t, Vec3d>> pulls;
        std::vector<std::size_t>                   slot(joints_.size(), pulls.max_size());
        for (std::size_t t = 0; t < targets.size(); ++t)
        {
            if (reaching.done[t])
            {
                continue;
            }
            const std::size_t j = reaching.nearest[t];
            if (slot[j] == pulls.max_size())
            {
                slot[j] = pulls.size();
                pulls.emplace_back(j, Vec3d(0.0));
            }
            pulls[slot[j]].second += unit(targets[t] - joints_[j].at);
        }
        return pulls;
    }

    /// Grows boughs until each target is reached; returns the joint that reached each. (The space
    /// colonisation of Runions and others: every target pulls on the bough nearest to it, and a
    /// bough grows the way it is pulled.)
    std::vector<std::size_t> reachFor(const std::vector<Vec3d>& targets)
    {
        const double step = std::min(kStepM, 0.10 * habit_.heightM);
        Reaching     reaching(targets.size());
        consider(targets, reaching, 0, 1.6 * step);
        for (int round = 0; round < 90; ++round)
        {
            const auto pulls = pullsOf(targets, reaching);
            if (pulls.empty())
            {
                break;
            }
            const std::size_t first = joints_.size();
            for (const auto& [j, pull] : pulls)
            {
                const Vec3d from   = joints_[j].at;
                const Vec3d before = joints_[joints_[j].parent].at;
                const Vec3d jitter = inBall(random_);
                const Vec3d way    = unit(unit(pull) + (0.35 * unit(from - before)) +
                                          Vec3d(0.0, 0.35 * habit_.rise, 0.0) + (0.28 * jitter));
                addJoint(from + (way * step * random_.uniform(0.8, 1.15)), j);
            }
            consider(targets, reaching, first, 1.6 * step);
            // A joint between two equal pulls would grow the same bough for ever: let go of what
            // did not come any nearer.
            for (std::size_t t = 0; t < targets.size(); ++t)
            {
                if (reaching.nearest[t] < first && round > 60)
                {
                    reaching.done[t] = true;
                }
            }
        }
        return reaching.nearest;
    }

    /// Hangs cards of leaves where a bough has reached its target.
    void dress(const Vec3d& target, std::size_t joint, const Clump& clump)
    {
        const Vec3d from    = joints_[joint].at;
        const Vec3d outward = unit((target - clump.middle) / Vec3d(1.0, habit_.flat, 1.0));
        const Vec3d axis(stemAt(target.y));
        const Vec3d away = unit(Vec3d(target.x - axis.x, 0.0, target.z - axis.z));
        for (int i = 0; i < habit_.cards; ++i)
        {
            const Vec3d jitter = inBall(random_);
            const Vec3d reach  = unit((0.8 * outward) + (0.5 * away) + (0.6 * unit(target - from)) +
                                      Vec3d(0.0, habit_.rise, 0.0) + (0.9 * jitter));
            const Vec3d droop(0.10 * jitter.x, -1.0, 0.10 * jitter.z);
            const Vec3d along = unit(glm::mix(reach, unit(droop), habit_.hang));
            const Vec3d tip   = inBall(random_);
            // Leaves turn their faces up and out; a curtain's cards face away from the tree.
            const Vec3d face =
                unit(glm::mix((0.55 * outward) + Vec3d(0.0, 0.55, 0.0), away, habit_.hang) +
                     (0.75 * tip));
            const double size = habit_.cardM * random_.uniform(0.80, 1.20);
            addCard(target - (0.25 * size * along * (1.0 - habit_.hang)) +
                        (0.45 * size * along * (i % 2 == 0 ? 1.0 : 0.55)),
                    along, face, size, size, outward);
        }
    }

    void addCard(const Vec3d& middle, const Vec3d& along, const Vec3d& face, double width,
                 double length, const Vec3d& outward)
    {
        const Vec3d  across = unit(glm::cross(along, face));
        const double mirror = random_.uniform() < 0.5 ? -1.0 : 1.0;
        Card&        card   = cards_.emplace_back();
        card.middle         = middle;
        card.halfAcross     = across * (0.5 * width * mirror);
        card.halfAlong      = along * (0.5 * length);
        card.outward        = outward;
        card.phase          = random_.uniform();
        card.drawing        = random_.uniform() < 0.5 ? 0 : 1;
    }

    // ---- Spruce --------------------------------------------------------------------------------

    /// A spruce: whorls of boughs down a straight stem, rising at the top, level in the middle and
    /// hanging at the foot, each with sprays either side like the two slopes of a roof.
    void growSpruce()
    {
        const double height = habit_.heightM;
        const double turn   = random_.uniform(0.0, 2.0 * kPi);
        addStem(height * 0.99, habit_.lean * height, turn, 0.0);
        const std::size_t stemEnd = joints_.size();
        const double      lowest  = random_.uniform(0.035, 0.08);
        double            t       = lowest;
        while (t < 0.985)
        {
            const double up    = (t - lowest) / (1.0 - lowest);
            const double reach = habit_.radius * height * std::pow(1.0 - up, 0.82);
            const int    count = up > 0.94 ? 4 : 5 + static_cast<int>(random_.uniform(0.0, 2.0));
            const double start = random_.uniform(0.0, 2.0 * kPi);
            for (int i = 0; i < count; ++i)
            {
                const double angle  = start + (2.0 * kPi * i / count) + random_.uniform(-0.4, 0.4);
                const double length = std::max(0.35, reach * random_.uniform(0.68, 1.16));
                const double lift =
                    glm::mix(-0.38, 0.75, std::pow(up, 1.3)) + random_.uniform(-0.12, 0.12);
                const double y = height * (t + (random_.uniform(-0.4, 0.4) * kWhorl));
                spruceBough(stemEnd, y, angle, length, lift);
            }
            t += kWhorl * glm::mix(1.15, 0.62, up);
        }
        // The leader: a few shoots standing up at the very top.
        for (int i = 0; i < 4; ++i)
        {
            const double angle = (kPi * 0.5 * i) + random_.uniform(-0.3, 0.3);
            const Vec3d  way(std::cos(angle), 0.0, std::sin(angle));
            addCard(Vec3d(0.0, height * 0.965, 0.0) + joints_[stemEnd - 1].at -
                        Vec3d(0.0, height * 0.99, 0.0),
                    unit(Vec3d(0.0, 1.0, 0.0) + (0.15 * way)), way, 0.45, 1.1, way);
        }
    }

    void spruceBough(std::size_t stemEnd, double y, double angle, double length, double lift)
    {
        std::size_t foot = 0;
        while (foot + 1 < stemEnd && joints_[foot + 1].at.y < y)
        {
            ++foot;
        }
        const Vec3d   way(std::cos(angle), 0.0, std::sin(angle));
        const Vec3d   up(0.0, 1.0, 0.0);
        constexpr int kPieces = 3;
        std::size_t   last    = foot;
        Vec3d         at      = joints_[foot].at;
        at.y                  = std::max(at.y, y);
        std::array<Vec3d, kPieces + 1> line{};
        line[0] = at;
        for (int i = 1; i <= kPieces; ++i)
        {
            // A long low bough hangs under its own weight and turns up at the tip.
            const double s   = static_cast<double>(i) / kPieces;
            const double sag = (lift * s) - (0.16 * std::sin(kPi * s)) + (0.14 * s * s);
            line.at(static_cast<std::size_t>(i)) =
                at + (way * (length * s)) + (up * (length * sag));
            last = addJoint(line.at(static_cast<std::size_t>(i)), last);
        }
        // Side shoots either side of the bough, shorter toward its tip and hanging, more so the
        // lower it is; then the tip itself.
        const Vec3d side(-way.z, 0.0, way.x);
        const auto  along = [&](double s) {
            const double piece = std::clamp(s, 0.0, 1.0) * kPieces;
            const auto   k = std::min(static_cast<std::size_t>(piece), std::size_t{kPieces - 1});
            return glm::mix(line.at(k), line.at(k + 1), piece - static_cast<double>(k));
        };
        const int    pairs = std::clamp(static_cast<int>(std::lround(length / 0.95)), 1, 4);
        const double hang  = glm::clamp(0.55 - (0.9 * lift), 0.15, 0.85);
        for (int i = 0; i < pairs; ++i)
        {
            const double s = 0.22 + (0.60 * (i + random_.uniform(0.2, 0.8)) / pairs);
            for (const double hand : {1.0, -1.0})
            {
                const double shoot =
                    std::clamp((0.62 - (0.38 * s)) * length * random_.uniform(0.8, 1.2), 0.62, 1.7);
                const double droop = hang * random_.uniform(0.5, 1.2);
                const Vec3d  out =
                    unit((way * random_.uniform(0.55, 0.95)) + (side * hand) - (up * droop));
                const Vec3d face = unit(up + (side * (hand * random_.uniform(0.1, 0.7))) +
                                        (way * random_.uniform(-0.2, 0.5)));
                addCard(along(s) + (out * (0.42 * shoot)), out, face,
                        shoot * random_.uniform(0.72, 0.95), shoot, unit(way + (0.6 * up)));
            }
        }
        const double tip  = std::clamp(0.60 * length, 0.60, 1.5);
        const Vec3d  out  = unit(line[kPieces] - line[kPieces - 1]);
        const Vec3d  face = unit(up + (side * random_.uniform(-0.5, 0.5)));
        addCard(line[kPieces] - (out * (0.30 * tip)), out, face, tip * 0.75, tip,
                unit(way + (0.6 * up)));
    }

    // ---- Boughs --------------------------------------------------------------------------------

    /// Gives every joint its thickness from what it carries: the area of a bough is about that of
    /// the boughs it divides into, and the foot is as thick as the species'.
    void thicken()
    {
        constexpr double    kPower = 2.35;
        std::vector<double> carried(joints_.size(), 0.0);
        double              most = 0.0;
        for (std::size_t i = joints_.size(); i-- > 0;)
        {
            const double own  = std::max(carried[i], 1.0);
            joints_[i].radius = std::pow(own, 1.0 / kPower);
            most              = std::max(most, joints_[i].radius);
            if (joints_[i].parent != i)
            {
                carried[joints_[i].parent] += own;
            }
        }
        const double twig  = std::min(kTwigM, 0.25 * habit_.trunkM);
        const double power = std::log(habit_.trunkM / twig) / std::log(std::max(most, 1.5));
        for (Joint& joint : joints_)
        {
            joint.radius = twig * std::pow(joint.radius, power);
            if (species_ == TreeSpecies::CONIFER && joint.parent + 1 != index(joint))
            {
                joint.radius = std::min(joint.radius, 0.045);
            }
        }
        if (habit_.stems == 1 && species_ != TreeSpecies::CONIFER)
        {
            // The trunk goes on up through the crown, however many boughs have left it.
            const double top = habit_.leaderTo * habit_.heightM;
            for (std::size_t i = 0; i < joints_.size() && onStem(i) && joints_[i].at.y <= top; ++i)
            {
                const double up = joints_[i].at.y / top;
                joints_[i].radius =
                    std::max(joints_[i].radius, habit_.trunkM * (1.0 - (0.62 * up)));
            }
        }
        if (species_ == TreeSpecies::CONIFER)
        {
            // A spruce's stem tapers evenly, whatever it carries.
            for (std::size_t i = 0; i < joints_.size(); ++i)
            {
                if (i == 0 || (joints_[i].parent == i - 1 && onStem(i)))
                {
                    joints_[i].radius =
                        habit_.trunkM * std::max(0.05, 1.0 - (joints_[i].at.y / habit_.heightM));
                }
            }
        }
    }

    [[nodiscard]] std::size_t index(const Joint& joint) const
    {
        return static_cast<std::size_t>(&joint - joints_.data());
    }

    [[nodiscard]] bool onStem(std::size_t i) const
    {
        while (i > 0)
        {
            if (joints_[i].parent != i - 1)
            {
                return false;
            }
            --i;
        }
        return true;
    }

    struct Ring
    {
        Vec3d  at{0.0};
        Vec3d  along{0.0, 1.0, 0.0};
        double radius = 0.0;
        double run    = 0.0;  // metres along the bough
        double flex   = 0.0;
    };

    /// The boughs as tapering tubes, thickest first.
    void addWood(TreeModel& model)
    {
        // Follow the thickest child from each joint; the others start boughs of their own.
        std::vector<std::vector<std::size_t>> children(joints_.size());
        std::vector<std::size_t>              starts;
        for (std::size_t i = 0; i < joints_.size(); ++i)
        {
            if (joints_[i].parent == i)
            {
                starts.push_back(i);
            }
            else
            {
                children[joints_[i].parent].push_back(i);
            }
        }
        std::vector<std::vector<Ring>> boughs;
        for (const std::size_t start : starts)
        {
            follow(children, start, boughs);
        }
        std::vector<std::size_t> order(boughs.size());
        std::ranges::iota(order, std::size_t{0});
        std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) {
            return boughs[a].front().radius > boughs[b].front().radius;
        });
        std::size_t rings = 0;
        for (const std::vector<Ring>& bough : boughs)
        {
            rings += bough.size();
        }
        std::size_t before = 0;
        for (const std::size_t i : order)
        {
            // A bough's rank is where it ends in the list, so that one that shows is all there. The
            // stem always is.
            const bool stem = i == order.front();
            before += boughs[i].size();
            addTube(model, boughs[i],
                    stem ? 0.0 : static_cast<double>(before) / static_cast<double>(rings));
            if (stem)
            {
                model.stem = model.wood.size();
            }
        }
    }

    /// How many sides a bough's tube has.
    [[nodiscard]] static int sidesOf(double thick)
    {
        if (thick > 0.12)
        {
            return 11;
        }
        if (thick > 0.05)
        {
            return 6;
        }
        return thick > 0.02 ? 4 : 3;
    }

    /// The thickest of some joints; the first of them, if two are alike.
    [[nodiscard]] std::size_t thickestOf(const std::vector<std::size_t>& some) const
    {
        return *std::ranges::max_element(some, [&](std::size_t a, std::size_t b) {
            return joints_[a].radius < joints_[b].radius ||
                   (joints_[a].radius == joints_[b].radius && a > b);
        });
    }

    /// The rings of a whole bough, from those at its joints: which way each faces, and how far
    /// along.
    [[nodiscard]] static std::vector<Ring> asBough(const std::vector<Ring>& rings)
    {
        // Thin twigs need fewer rings than they have joints.
        std::vector<Ring> kept;
        for (std::size_t i = 0; i < rings.size(); ++i)
        {
            const bool every = rings[i].radius > 0.05 || i % 2 == 0 || i + 1 == rings.size();
            if (every)
            {
                kept.push_back(rings[i]);
            }
        }
        for (std::size_t i = 0; i < kept.size(); ++i)
        {
            const Vec3d a = kept[i == 0 ? 0 : i - 1].at;
            const Vec3d b = kept[std::min(i + 1, kept.size() - 1)].at;
            kept[i].along = unit(b - a);
            kept[i].run =
                i == 0 ? 0.0 : kept[i - 1].run + glm::distance(kept[i].at, kept[i - 1].at);
        }
        kept.back().radius *= 0.35;
        return kept;
    }

    void follow(const std::vector<std::vector<std::size_t>>& children, std::size_t start,
                std::vector<std::vector<Ring>>& boughs)
    {
        std::vector<std::pair<std::size_t, std::size_t>> waiting{{start, start}};  // from, to
        while (!waiting.empty())
        {
            const auto [from, to] = waiting.back();
            waiting.pop_back();
            std::vector<Ring> rings;
            const double      thin = joints_[to].radius;
            const double      flex = std::min(1.0, 1.2 * (1.0 - (thin / habit_.trunkM)));
            if (from != to)
            {
                rings.push_back(
                    {.at = joints_[from].at, .radius = thin * 1.05, .flex = flex * 0.6});
            }
            std::size_t at = to;
            for (;;)
            {
                const std::vector<std::size_t>& next = children[at];
                rings.push_back(
                    {.at     = joints_[at].at,
                     .radius = joints_[at].radius,
                     .flex   = std::min(1.0, 1.2 * (1.0 - (joints_[at].radius / habit_.trunkM)))});
                if (next.empty())
                {
                    break;
                }
                const std::size_t main = thickestOf(next);
                for (const std::size_t child : next)
                {
                    if (child != main)
                    {
                        waiting.emplace_back(at, child);
                    }
                }
                at = main;
            }
            if (rings.size() < 2)
            {
                continue;
            }
            boughs.push_back(asBough(rings));
        }
    }

    void addTube(TreeModel& model, const std::vector<Ring>& rings, double rank)
    {
        const double thick  = rings.front().radius;
        const int    sides  = sidesOf(thick);
        const auto   base   = static_cast<std::uint32_t>(model.vertices.size());
        const auto   ring   = static_cast<std::uint32_t>(sides);
        Vec3d        across = unit(glm::cross(rings.front().along, Vec3d(0.31, 0.17, 0.93)));
        const double phase  = random_.uniform();
        const double roots  = random_.uniform(0.0, 2.0 * kPi);
        for (const Ring& r : rings)
        {
            across         = unit(across - (r.along * glm::dot(across, r.along)));
            const Vec3d up = glm::cross(across, r.along);
            // A trunk spreads into its roots at the foot.
            const bool   foot  = thick > 0.6 * habit_.trunkM;
            const double flare = foot ? std::exp(-r.at.y / (1.6 * habit_.trunkM)) : 0.0;
            for (int s = 0; s < sides; ++s)
            {
                const double a       = 2.0 * kPi * s / sides;
                const Vec3d  outward = (across * std::cos(a)) + (up * std::sin(a));
                const double ridge   = 0.5 + (0.5 * std::cos((5.0 * a) + roots));
                const double lumps =
                    foot ? 1.0 + (0.05 * std::sin((3.0 * a) + (r.run * 1.9))) : 1.0;
                const double radius = r.radius * lumps * (1.0 + (flare * (0.25 + (0.75 * ridge))));
                pushVertex(model, r.at + (outward * radius), r.at,
                           unit(outward + (r.along * (0.6 * flare))), across, r.along,
                           Vec2d(r.radius, r.run), {rank, r.at.y / habit_.heightM, phase, r.flex},
                           false);
            }
        }
        for (std::uint32_t i = 0; i + 1 < rings.size(); ++i)
        {
            for (std::uint32_t s = 0; s < ring; ++s)
            {
                const std::uint32_t a = base + (i * ring) + s;
                const std::uint32_t b = base + (i * ring) + ((s + 1) % ring);
                for (const std::uint32_t k : {a, b, a + ring, a + ring, b, b + ring})
                {
                    model.wood.push_back(k);
                }
            }
        }
    }

    // ---- Leaves --------------------------------------------------------------------------------

    /// How much of the sky each card sees past the others.
    void shadeCards()
    {
        for (Card& card : cards_)
        {
            double hidden = 0.0;
            for (const Card& other : cards_)
            {
                const Vec3d  d    = other.middle - card.middle;
                const double far2 = glm::dot(d, d);
                const double area = glm::length(other.halfAcross) * glm::length(other.halfAlong);
                if (far2 > 1e-6)
                {
                    const double up = 0.35 + (0.65 * std::max(0.0, d.y / std::sqrt(far2)));
                    hidden += up * area / (far2 + (2.0 * area));
                }
            }
            card.open = std::exp(-0.085 * hidden);
        }
        // Spread over the whole range: what matters is which cards are buried and which are not.
        double least = 1.0;
        double most  = 0.0;
        for (const Card& card : cards_)
        {
            least = std::min(least, card.open);
            most  = std::max(most, card.open);
        }
        for (Card& card : cards_)
        {
            card.open = (card.open - least) / std::max(most - least, 1e-6);
            card.flex = std::clamp(
                glm::length(Vec2d(card.middle.x, card.middle.z)) / (habit_.radius * habit_.heightM),
                0.2, 1.0);
        }
    }

    /// Puts the cards in order so that the first few of any number are spread evenly over the
    /// crown, the open ones first.
    void rankCards()
    {
        std::vector<double> gap(cards_.size(), std::numeric_limits<double>::max());
        std::vector<Card>   order;
        order.reserve(cards_.size());
        std::vector<bool> taken(cards_.size(), false);
        std::size_t       next = 0;
        for (std::size_t i = 0; i < cards_.size(); ++i)
        {
            taken[next] = true;
            order.push_back(cards_[next]);
            double      best  = -1.0;
            std::size_t after = 0;
            for (std::size_t j = 0; j < cards_.size(); ++j)
            {
                if (taken[j])
                {
                    continue;
                }
                gap[j] = std::min(gap[j], glm::distance(cards_[j].middle, order.back().middle));
                const double worth = gap[j] * (0.55 + (0.45 * cards_[j].open));
                if (worth > best)
                {
                    best  = worth;
                    after = j;
                }
            }
            next = after;
        }
        cards_ = std::move(order);
    }

    void addCards(TreeModel& model)
    {
        const TreeCrown crown = measureCrown();
        const Vec3d     heart(0.0, crown.middle * habit_.heightM, 0.0);
        for (std::size_t i = 0; i < cards_.size(); ++i)
        {
            const Card&    card = cards_[i];
            const LeafTile tile = leafTile(habit_.spray, static_cast<std::size_t>(card.drawing));
            const double   rank = static_cast<double>(i) / static_cast<double>(cards_.size());
            const Vec3d    round =
                (card.middle - heart) /
                (habit_.heightM * Vec3d(crown.radius, crown.halfHeight, crown.radius));
            const Vec3d soft = unit((0.60 * card.outward) + (0.55 * round) + Vec3d(0.0, 0.12, 0.0));
            const auto  base = static_cast<std::uint32_t>(model.vertices.size());
            for (const Vec2d& corner :
                 {Vec2d(-1.0, -1.0), Vec2d(1.0, -1.0), Vec2d(-1.0, 1.0), Vec2d(1.0, 1.0)})
            {
                const Vec3d off = (card.halfAcross * corner.x) + (card.halfAlong * corner.y);
                const Vec2d uv  = tile.corner + (tile.side * Vec2d(0.5 + (0.5 * corner.x),
                                                                   0.5 - (0.5 * corner.y)));
                pushVertex(model, card.middle + off, card.middle, unit(soft + (0.45 * unit(off))),
                           card.halfAcross, card.halfAlong, uv,
                           {rank, card.open, card.phase, card.flex}, true);
            }
            for (const std::uint32_t k : {0U, 1U, 2U, 2U, 1U, 3U})
            {
                model.leaves.push_back(base + k);
            }
        }
    }

    [[nodiscard]] TreeCrown measureCrown() const
    {
        std::vector<double> heights;
        std::vector<double> widths;
        for (const Card& card : cards_)
        {
            heights.push_back(card.middle.y);
            widths.push_back(std::hypot(card.middle.x, card.middle.z));
        }
        std::ranges::sort(heights);
        std::ranges::sort(widths);
        const auto at = [](const std::vector<double>& sorted, double share) {
            return sorted[static_cast<std::size_t>(share * static_cast<double>(sorted.size() - 1))];
        };
        const double half = 0.40 * habit_.cardM;
        const double low  = std::max(0.0, at(heights, 0.02) - half);
        const double high = at(heights, 0.99) + half;
        TreeCrown    crown;
        crown.middle     = 0.5 * (low + high) / habit_.heightM;
        crown.halfHeight = 0.5 * (high - low) / habit_.heightM;
        crown.radius     = (at(widths, 0.90) + half) / habit_.heightM;
        crown.taper      = species_ == TreeSpecies::CONIFER ? 1.0 : 0.0;
        return crown;
    }

    // ---- Vertices ------------------------------------------------------------------------------

    static std::array<std::int8_t, 4> packed(const Vec3d& v)
    {
        const Vec3d n    = glm::clamp(unit(v), Vec3d(-1.0), Vec3d(1.0)) * 127.0;
        const auto  byte = [](double x) { return static_cast<std::int8_t>(std::lround(x)); };
        return {byte(n.x), byte(n.y), byte(n.z), 0};
    }

    void pushVertex(TreeModel& model, const Vec3d& position, const Vec3d& anchor,
                    const Vec3d& normal, const Vec3d& across, const Vec3d& along, const Vec2d& uv,
                    const std::array<double, 4>& traits, bool leaves) const
    {
        TreeVertex vertex;
        vertex.position  = Vec3f(position / habit_.heightM);
        vertex.anchor    = Vec3f(anchor / habit_.heightM);
        vertex.normal    = packed(normal);
        vertex.normal[3] = leaves ? 127 : 0;
        vertex.across    = packed(across);
        vertex.along     = packed(along);
        vertex.uv        = Vec2f(uv);
        for (std::size_t i = 0; i < traits.size(); ++i)
        {
            vertex.traits.at(i) =
                static_cast<std::uint8_t>(std::lround(std::clamp(traits.at(i), 0.0, 1.0) * 255.0));
        }
        model.vertices.push_back(vertex);
    }

    static constexpr double kStepM = 0.42;    // a length of bough
    static constexpr double kTwigM = 0.011;   // the thinnest, radius
    static constexpr double kWhorl = 0.0205;  // between a spruce's whorls, of its height

    TreeSpecies        species_;
    Habit              habit_;
    SplitMix64         random_;
    std::vector<Joint> joints_;
    std::vector<Clump> clumps_;
    std::vector<Card>  cards_;
};

}  // namespace

TreeModel growTree(TreeSpecies species, std::size_t variant)
{
    return TreeGrower(species, variant).grow();
}

std::size_t treeVariant(std::uint32_t packed)
{
    return SplitMix64(packed).next() % kTreeVariants;
}

float treeRank(std::uint32_t packed)
{
    const std::uint32_t mixed = (((packed >> 12U) & 0xFFU) * 73U) + ((packed >> 24U) * 151U);
    return (static_cast<float>(mixed & 0xFFU) + 0.5F) / 256.0F;
}

double treesKept(double seenM, double allToM)
{
    const double near = allToM / std::max(seenM, 1.0);
    return std::clamp(1.25 * near * near, 0.03, 1.25);
}

double treeCardShare(double distanceM)
{
    constexpr double kAllWithinM = 80.0;
    constexpr double kPower      = 1.35;
    constexpr double kLeast      = 0.05;
    return std::clamp(std::pow(kAllWithinM / std::max(distanceM, 1.0), kPower), kLeast, 1.0);
}

double treeWoodShare(double distanceM)
{
    constexpr double kAllWithinM = 40.0;
    constexpr double kPower      = 1.2;
    constexpr double kLeast      = 0.02;
    return std::clamp(std::pow(kAllWithinM / std::max(distanceM, 1.0), kPower), kLeast, 1.0);
}

const TreeKit& treeKit()
{
    static const TreeKit kKit = [] {
        TreeKit                  kit;
        std::atomic<std::size_t> next{0};
        const auto               work = [&] {
            for (std::size_t i = next++; i < kTreeSpeciesCount * kTreeVariants; i = next++)
            {
                kit.models.at(i / kTreeVariants).at(i % kTreeVariants) =
                    growTree(static_cast<TreeSpecies>(i / kTreeVariants), i % kTreeVariants);
            }
        };
        std::vector<std::jthread> workers;
        for (unsigned t = 0; t < std::clamp(std::thread::hardware_concurrency(), 1U, 8U); ++t)
        {
            workers.emplace_back(work);
        }
        kit.leaves = makeLeafAtlas();
        return kit;
    }();
    return kKit;
}

}  // namespace StarshipSimulator
