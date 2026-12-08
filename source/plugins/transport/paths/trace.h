#pragma once

#include "core/batch.h"
#include "plugins/transport/paths/strategy.h"

#include <cstdint>
#include <vector>

namespace kodanuki {

/**
 * A path whose ray in flight stopped, updated in place (rule 46).
 */
struct Arrival {
	/**
	 * The path.
	 */
	Path& path;
	/**
	 * Where its ray stopped, or a miss.
	 */
	const Hit& hit;
};

/**
 * One light's offer to an eye walk's vertex.
 */
struct Offer {
	/**
	 * What it brings if nothing stands in the way, throughput and
	 * weight folded in. For a glance it holds the cell's guess in place
	 * of the glow the glance meets.
	 */
	Spectrum4 radiance;
	/**
	 * The line to test.
	 */
	Shadow shadow;
};

/**
 * A line and what its ray met.
 */
struct LineHit {
	/**
	 * The line.
	 */
	const Shadow& shadow;
	/**
	 * What its ray met, or a miss.
	 */
	const Hit& hit;
	/**
	 * The wavelengths of the path it lights.
	 */
	const Wavelengths& wavelengths;
	/**
	 * The registers the patterns run in.
	 */
	std::vector<double>& registers;
};

/**
 * What a line does at a hit.
 */
struct LineStep {
	/**
	 * Whether it goes on past the hit.
	 */
	bool onward;
	/**
	 * The line cast again past the hit, where it goes on.
	 */
	Shadow shadow;
	/**
	 * What it kept of the light along the stretch to the hit, per lane.
	 */
	Spectrum4 kept;
};

/**
 * A glance at a glow cell and the first surface it met.
 */
struct Glance {
	/**
	 * The path that aimed it, standing on its vertex.
	 */
	const Path& path;
	/**
	 * What the path has met that the rules read.
	 */
	const RuleState& rules;
	/**
	 * The line, its cell the cell aimed at.
	 */
	const Shadow& shadow;
	/**
	 * The first surface along it within its reach, or a miss.
	 */
	const Hit& hit;
	/**
	 * The registers the surface's patterns run in.
	 */
	std::vector<double>& registers;
	/**
	 * How the line was weighed (Lines.glow), read where there are glow
	 * balls.
	 */
	const GlowWeighing& glow;
};

/**
 * A direction from a vertex and the material's own density of it.
 */
struct OwnDensity {
	/**
	 * The unit direction.
	 */
	math::Vector incoming;
	/**
	 * bsdfDensity() from the path's outgoing direction toward incoming.
	 */
	double density;
};

/**
 * One light offered from a vertex, with the numbers every light of the
 * vertex is aimed with.
 */
struct LightAsked {
	/**
	 * The light's number.
	 */
	std::uint32_t light;
	/**
	 * The vertex's LightU and LightV numbers, drawn once for all its
	 * lights.
	 */
	math::UnitPair pair;
	/**
	 * The vertex's surface seen from the path, worked out once for all
	 * its lights.
	 */
	const ViewedBsdf& viewed;
	/**
	 * The direction aimed toward the light, once aimed; zero before.
	 */
	math::Vector incoming;
};

/**
 * A path standing on its vertex and the member plugins' state beside
 * it.
 */
struct Standing {
	/**
	 * The path.
	 */
	const Path& path;
	/**
	 * The member plugins' state beside it.
	 */
	const Companions& companions;
	/**
	 * The strategies' counts, countsOf() the tracing's strategies.
	 */
	StrategyCounts counts;
};

/**
 * A surface a ray met, to stand a walk on.
 */
struct Surfacing {
	/**
	 * Where the ray met the surface.
	 */
	const Hit& hit;
	/**
	 * The unit direction the ray travelled.
	 */
	math::Vector heading;
	/**
	 * The glass the ray travelled inside, or noMaterial.
	 */
	std::uint32_t medium;
	/**
	 * The walk's wavelengths.
	 */
	const Wavelengths& wavelengths;
	/**
	 * The registers the patterns run in.
	 */
	std::vector<double>& registers;
};

/**
 * A stretch of a ray through the glass it travels inside.
 */
struct MediumLeg {
	/**
	 * The glass, or noMaterial for the open.
	 */
	std::uint32_t medium;
	/**
	 * Where the stretch starts.
	 */
	math::Vector origin;
	/**
	 * The unit direction.
	 */
	math::Vector heading;
	/**
	 * How long it is.
	 */
	double distance;
	/**
	 * The walk's wavelengths.
	 */
	const Wavelengths& wavelengths;
	/**
	 * Whether the ray may collide: an eye walk's ray keeps its
	 * absorption alone, a light walk's ray or a line keeps the light the
	 * body turns aside too.
	 */
	MediumUse use;
	/**
	 * The number a walking ray's collision is drawn with.
	 */
	double number;
};

/**
 * A direction drawn at a vertex, whose density the other end would draw
 * the other way with.
 */
struct TurnBack {
	/**
	 * The surface, shaded for the walk that stands on it.
	 */
	const Bsdf& bsdf;
	/**
	 * The unit direction of the ray that met the vertex.
	 */
	math::Vector heading;
	/**
	 * The unit direction drawn.
	 */
	math::Vector drawn;
	/**
	 * The walk's wavelengths.
	 */
	const Wavelengths& wavelengths;
};

/**
 * One eye path and everything it needs until its next ray is answered.
 *
 * A walk is a pure function of its sample and the answers to its rays,
 * so walks may be answered in any interleaving.
 *
 * It is plain data, without a pointer or a container inside, and what
 * it keeps between two steps is in single precision (rule 5); the
 * steps compute in double.
 */
struct Walk {
	/**
	 * The path.
	 */
	Path path;
	/**
	 * The member plugins' state beside the path.
	 */
	Companions companions;
	/**
	 * Its place among the light walks beside the walks (a worker's pool
	 * of them, one place a walk), where the light walk it leads with
	 * lies. Whoever holds the walk gives the place; starting the walk
	 * over keeps it.
	 */
	std::uint32_t lead;
	/**
	 * The ray it waits on while it is flying.
	 */
	Ray ray;
	/**
	 * Its vertex's lines while it is lighting.
	 */
	Lines lines;
	/**
	 * The next line to test.
	 */
	std::uint32_t line;
	/**
	 * Where it is.
	 */
	WalkPhase phase;
};

/**
 * The ray a walk waits on.
 */
struct Wanted {
	/**
	 * What it asks.
	 */
	RayKind kind;
	/**
	 * The ray. A line's ray starts at the line's origin and reaches its
	 * reach.
	 */
	Ray ray;
};

/**
 * The answer to a walk's ray.
 */
struct Answer {
	/**
	 * The ray's hit. For a Shadow ray only its kind is read.
	 */
	const Hit& hit;
	/**
	 * The registers the patterns run in.
	 */
	std::vector<double>& registers;
	/**
	 * The light walks beside the walks, read at each walk's place
	 * (Walk.lead).
	 */
	LightWalk* leads;
};

/**
 * Start a sample's walk in place at its camera ray, with the guide its
 * pixel starts with (rule 46).
 *
 * The walk flies at once.
 *
 * Only what the walk reads is written: the vertex's lines are emptied
 * by their count, so a walk whose storage is reused is started without
 * clearing it.
 *
 * @param tracing What the transport reads.
 * @param sample The pixel and the sample.
 * @param walk The walk, any earlier state, which is started over.
 */
void walkRestarted(const Tracing& tracing, const PixelSample& sample, Walk& walk);

/**
 * Start the light pass's path of an index in a walk's place (rule 46):
 * the walk leads with passWalkStarted() and nothing follows its lead,
 * so it is Leading until its lead is done and Done from then on, at
 * once where the lead is done at once. Its lead's landing holds what
 * the path brought.
 *
 * @param tracing What the transport reads.
 * @param index The path's index across the whole pass.
 * @param walk The walk, any earlier state, which is started over.
 * @param leads The light walks beside the walks.
 */
void lightPathRestarted(const Tracing& tracing, std::uint32_t index, Walk& walk, LightWalk* leads);

/**
 * Return the ray a walk waits on.
 *
 * A leading walk waits on its lead's ray, lightRayWanted(). A lighting
 * walk waits on its next line, lineWanted(). A flying walk waits on its
 * ray: Camera at depth 0, Inside where the ray starts inside a solid,
 * Scatter otherwise.
 *
 * @param tracing What the transport reads.
 * @param walk The walk, not done.
 * @param leads The light walks beside the walks.
 */
Wanted wantedRay(const Tracing& tracing, const Walk& walk, const LightWalk* leads);

/**
 * Return the ray a line waits on: a Shadow ray, whose hit is read only
 * for its kind, where the line must only be clear and no line passes a
 * shape; a Scatter ray, whose hit is read in full, for a glance and
 * wherever a line may pass a shape.
 *
 * @param tracing What the transport reads.
 * @param shadow The line.
 */
Wanted lineWanted(const Tracing& tracing, const Shadow& shadow);

/**
 * Return what a line does at the shape it hit, and what it kept of the
 * light along the stretch to it.
 *
 * A line that met nothing ends there. One that has passed fewer than
 * mostCrossings shapes goes on past a shape its way passes (a hidden
 * one toward the lens, a shadowless one toward a light), and past a
 * crossable() surface, into or out of its body. Any other hit blocks
 * it. Inside a body it keeps the light that the body neither absorbs
 * nor turns aside.
 *
 * @param tracing What the transport reads.
 * @param met The line, its hit, the wavelengths and the registers.
 */
LineStep lineStepped(const Tracing& tracing, const LineHit& met);

/**
 * Arrive: take the answer to the ray a Flying walk goes on along, in
 * place (rule 46).
 *
 * The strategies act at arrival. A ray that met nothing ends the walk
 * there. Otherwise the path stands on the hit and takes the guide it
 * keeps there, the strategies act at the vertex, and the walk is
 * Lighting, with the lines they asked for, or Scattering with none. A
 * path that crosses a surface that bends nothing flies on.
 *
 * Under the rules a camera ray passes hidden shapes. A scattered ray in
 * the open that meets a shadowless shape first looks past it: it is
 * cast on past every shadowless shape, meeting the glows of the
 * surfaces it reaches there, up to the first other surface or the sky;
 * then it is cast again as drawn, or from where it last crossed a body
 * that bends nothing, meets the lights up to that reach, and stands on
 * the shadowless shape.
 *
 * A Leading walk, a path of the light pass (lightPathRestarted()),
 * hands the answer to its lead (lightWalkAnswered()) and is done with
 * its lead.
 *
 * @param tracing What the transport reads.
 * @param walk The walk, Flying or Leading.
 * @param answer The ray's hit and the registers.
 */
void walkArrived(const Tracing& tracing, Walk& walk, const Answer& answer);

/**
 * Connect: take the answer to the line a Lighting walk waits on, in
 * place (rule 46).
 *
 * A line that met nothing adds its radiance, and a glance its radiance
 * times the glow the glance counts. A line passes the shapes its way
 * says (lineStepped()) and then waits on its next stretch. Otherwise
 * the walk waits on its next line, or is Scattering after the last.
 *
 * @param tracing What the transport reads.
 * @param walk The walk, Lighting.
 * @param answer The line's hit and the registers.
 */
void lineAnswered(const Tracing& tracing, Walk& walk, const Answer& answer);

/**
 * Send one sample of a group on its way from the first vertex the
 * group shares, in place (rule 46).
 *
 * The first sample of a group walks alone to that vertex, lights it and
 * waits there (WalkPhase::Branching). Every sample of the group, the
 * first included, then leaves it by a direction of its own: it takes
 * the waiting walk's path and companions and draws by its own index.
 * The first sample keeps what the shared stretch gathered, once for
 * each sample of the group, and the others start with nothing, so the
 * mean over the group is the mean of as many samples alone. The
 * weighing counts the first vertex's aims once a group (sharedAim()).
 *
 * @param tracing What the transport reads.
 * @param stem The group's first sample, waiting on the shared vertex.
 * @param index The sample's place in the pixel's whole run.
 * @param branch The sample's walk, which may be the stem itself for
 * the group's first sample.
 */
void branchedFrom(const Tracing& tracing, const Walk& stem, std::uint32_t index, Walk& branch);

/**
 * Return what a walk that ended brought, as a colour.
 *
 * The first sample of a group that ended before its first vertex, or on
 * it, brings what it gathered once for each sample of the group; the
 * group's other samples then bring nothing.
 *
 * @param walk The walk, done.
 */
Colour walkColour(const Walk& walk);

/**
 * Return the colour of what a group's samples share: what its first
 * sample gathered up to the first vertex, once for each sample of the
 * group. The stopper reads its spread apart from the rest.
 *
 * @param walk The group's first sample: waiting on the shared vertex,
 * or done without having branched.
 */
Colour sharedColour(const Walk& walk);

/**
 * Meet the lights along the ray in flight, weighed against the other
 * strategies.
 *
 * A camera ray that met a surface meets nothing, and one that left the
 * scene meets the sky alone. Any other ray meets every light within the
 * hit that the rules let end the path from the vertex that drew the
 * ray, each weighed by meetDensities() as if it were the only light,
 * and kept along the medium it travels in. What it meets is added to
 * the path's radiance in place.
 *
 * @param tracing What the transport reads.
 * @param arrival The path and the hit.
 * @param rules What the path has met that the rules read.
 */
void metAlong(const Tracing& tracing, const Arrival& arrival, const RuleState& rules);

/**
 * Meet the glow of the surface the path stands on, weighed against the
 * other strategies, adding it to the path's radiance in place, where
 * the rules let it end the path from the vertex that drew the ray.
 *
 * @param tracing What the transport reads.
 * @param path The path on its vertex.
 * @param rules What the path has met that the rules read.
 */
void metGlow(const Tracing& tracing, Path& path, const RuleState& rules);

/**
 * Return whether a ray crosses the surface it met as if it were not
 * there: a glass of index 1, smooth or rough, without dispersion, a
 * film or a glow, whose indices on its two sides are the same at every
 * lane, such as the boundary of a fog body. A film stays a vertex,
 * since it reflects. A path's weighing, its vertex and what the rules read pass over
 * such a crossing unchanged; only the medium changes.
 *
 * @param tracing What the transport reads.
 * @param vertex The surface met, shaded.
 */
bool crossable(const Tracing& tracing, const Vertex& vertex);

/**
 * Return the portals of a world: where each leads, and the leaves of
 * the scene painted with one.
 *
 * @param scene The world's geometry.
 * @param looks The world's looks.
 * @param leads The world each portal of the looks leads to.
 */
Portals portalsOf(const Scene& scene, const Looks& looks, const std::vector<std::uint32_t>& leads);

/**
 * Return the portal painted on the leaf a ray met, as an index into
 * Looks::portals, or -1 where the leaf has none, the ray met no leaf or
 * the portal leads nowhere the tracing knows.
 *
 * @param tracing What the transport reads.
 * @param hit The ray's hit.
 */
std::int32_t portalAt(const Tracing& tracing, const Hit& hit);

/**
 * Set a walk's ray in flight right after it came out of a portal
 * (Path::portals grew): where it starts inside a leaf painted with a
 * portal, as the other side of a pair, the ray travels from inside that
 * leaf and leaves it where it ends.
 *
 * @param tracing What the transport reads of the world the walk came
 *        out in.
 * @param walk The walk, Flying.
 * @param registers The registers a leaf's program runs in.
 */
void walkEmerged(const Tracing& tracing, Walk& walk, std::vector<double>& registers);

/**
 * Return the vertex a walk stands on where its ray met a surface.
 *
 * The surface is shaded, the features are worn and the indices on its
 * two sides are set. Its geometric normal faces the ray, and it is lifted
 * by the bias plus twice the hit's loosened tolerance.
 *
 * @param tracing What the transport reads.
 * @param surfacing The hit, the ray and the registers.
 */
Vertex vertexAt(const Tracing& tracing, const Surfacing& surfacing);

/**
 * Return what the glass a ray travels inside keeps of the light along a
 * stretch, per lane: one in the open.
 *
 * @param tracing What the transport reads.
 * @param leg The glass and the stretch.
 */
Spectrum4 keptOnLeg(const Tracing& tracing, const MediumLeg& leg);

/**
 * Return the density the bare material draws a drawn direction's
 * reverse with: for light arriving along the drawn direction, back
 * toward the ray that met the vertex. A direction through the surface is
 * asked of the surface seen from its other side.
 *
 * @param materials The finishes.
 * @param turn The surface, the ray met and the direction drawn.
 */
double densityBack(const Materials& materials, const TurnBack& turn);

/**
 * Return whether a drawn direction leaves on the wrong side of the
 * vertex's geometric surface: below it for a reflection, above it for a
 * passage.
 *
 * @param vertex The vertex.
 * @param drawn The direction drawn.
 */
bool below(const Vertex& vertex, const Scatter& drawn);

/**
 * Return whether light passing between two sides bends: their indices
 * differ at the hero.
 *
 * @param sides The two sides.
 */
bool bending(const Sides& sides);

/**
 * Aim at the lights from the path's vertex, weighed, and add the lines
 * to test to the vertex's lines in place.
 *
 * Only a vertex in the open, or on the inside of the glass the path
 * travels in, aims, and only toward its open side. Every light is
 * offered in order. A light with its own line comes first, in light
 * order, where its offer brings anything, and the selection is told how
 * many own lines came before. A shared light is kept in a
 * one-sample reservoir by the lane mean of its offer, and the light
 * kept comes last, scaled back by its chance.
 *
 * @param tracing What the transport reads.
 * @param standing The path on its vertex and its companions.
 * @param lines The vertex's lines.
 */
void aimedFrom(const Tracing& tracing, const Standing& standing, Lines& lines);

/**
 * Scatter: take a Scattering walk's next step, in place: Flying on
 * along a drawn ray, Branching on the first vertex of a group, or
 * done.
 *
 * It draws a direction by the direction member with the walk's guide,
 * carries the throughput, keeps the hero alone
 * past a parting bend, plays roulette from the minimum depth with a
 * survival of the largest lane held under 0.95, carries the weighing,
 * and enters or leaves glass. A path at its maximum depth or whose draw
 * finds nothing on the right side of the surface ends. The weighing
 * reads the density the direction was drawn with; past the first vertex,
 * where join counts, it reads the bare material's density instead, which
 * the walks from the lights compute too, so both ends weigh a path
 * alike.
 *
 * @param tracing What the transport reads.
 * @param walk The walk, its path on its vertex.
 */
void scatteredFrom(const Tracing& tracing, Walk& walk);

}
