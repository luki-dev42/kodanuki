/**
 * The tree walked on the GPU: its arrays as `geometry/tree` packs them
 * (PackedNode, SurfaceLeaf, SolidLeaf, the face runs), a ray located
 * cell by cell in integer places from the root, each surface leaf's
 * faces solved along the ray as `leaf.cpp` solves them. A node not built
 * yet is asked for (the asks buffer) and passed meanwhile: a ray that
 * misses after passing one is marked as passed, one that hits as a
 * stand-in.
 */
#extension GL_EXT_shader_8bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_int8 : require
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"

/**
 * How often the region is halved to the integer places: a cell's
 * corner is an integer on a grid of 2^30 a side.
 */
const int gridLevels = 30;

layout(std430, binding = nodesBinding) readonly buffer Nodes {
	uvec4 nodeQuads[];
};

layout(std430, binding = surfacesBinding) readonly buffer Surfaces {
	uint surfaceWords[];
};

layout(std430, binding = solidsBinding) readonly buffer Solids {
	uint solidWords[];
};

layout(std430, binding = runsBinding) readonly buffer Runs {
	uint runWords[];
};

layout(std430, binding = listsBinding) readonly buffer Lists {
	uvec2 listWords[];
};

layout(std430, binding = referencesBinding) readonly buffer References {
	uvec2 referenceWords[];
};

layout(std430, binding = cutsBinding) readonly buffer Cuts {
	uvec4 cutWords[];
};

layout(std430, binding = slotsBinding) readonly buffer Slots {
	uint slotWords[];
};

layout(std430, binding = sceneLeavesBinding) readonly buffer SceneLeaves {
	uint sceneLeafWords[];
};

layout(std430, binding = tileLeavesBinding) readonly buffer TileLeaves {
	uint tileLeafWords[];
};

layout(std430, binding = asksBinding) buffer Asks {
	uint askCount;
	uint askDropped;
	uint standInPixels;
	uint askSpare[5];
	uint asks[];
};

layout(std430, binding = askedBinding) buffer Asked {
	uint askedBits[];
};

layout(std430, binding = nodeBytesBinding) buffer NodeBytes {
	uint8_t nodeBytes[];
};

layout(std430, binding = topsBinding) readonly buffer Tops {
	float tops[];
};

layout(std430, binding = slotLastBinding) readonly buffer SlotLast {
	uint slotLastLeaf[];
};

/**
 * Return where a level of the tops pyramid starts.
 *
 * @param level The level, 0 the finest.
 */
uint topsOffset(int level) {
	const uint size = treeFrame.topsSize.x;
	const uint n    = size >> uint(level);
	return (4u * (size * size - n * n)) / 3u;
}

/**
 * A stretch of a ray: where it starts and its direction, both from the
 * eye.
 */
struct RayLine {
	/**
	 * Where the ray starts, from the eye.
	 */
	vec3 start;
	/**
	 * Its direction.
	 */
	vec3 direction;
};

/**
 * A stretch of a ray's parameter.
 */
struct Window {
	/**
	 * Where it begins.
	 */
	float lower;
	/**
	 * Where it ends.
	 */
	float upper;
};

/**
 * Return the first t of a stretch at which the ray may lie under the
 * tops: the air over the columns crossed above everything is skipped,
 * walking the max pyramid up and down from its finest level, where a
 * ray that starts under the tops (most do: from a surface, or past an
 * empty cell) stops at once.
 *
 * @param ray The ray.
 * @param window From t to the end of the stretch.
 */
float skippedAir(RayLine ray, Window window) {
	int level        = 0;
	float t          = window.lower;
	const float tEnd = window.upper;
	const vec3 start = ray.start;
	const vec3 d     = ray.direction;
	if (treeFrame.topsSize.x == 0u) {
		return t;
	}
	const vec2 corner  = treeFrame.topsFrame.xy;
	const float side   = treeFrame.topsFrame.z;
	const int levels   = int(treeFrame.topsSize.y);
	const vec2 inverse = 1.0 / d.xy;
	const vec2 ahead   = step(0.0, d.xy);
	for (int i = 0; i < 128; ++i) {
		if (t >= tEnd) {
			t = tEnd;
			break;
		}
		const float cell = side * float(1 << level);
		const vec3 p     = start + d * t;
		const int n      = int(treeFrame.topsSize.x) >> level;
		const ivec2 c    = ivec2(floor((p.xy - corner) / cell + (ahead * 2.0 - 1.0) * 1e-4));
		if (any(lessThan(c, ivec2(0))) || any(greaterThanEqual(c, ivec2(n)))) {
			break;
		}
		const vec2 edge   = corner + (vec2(c) + ahead) * cell - start.xy;
		const vec2 te     = mix(edge * inverse, vec2(noEnd), equal(d.xy, vec2(0.0)));
		const float tExit = min(min(te.x, te.y), tEnd);
		const float top   = tops[topsOffset(level) + uint(c.y * n + c.x)] - treeFrame.topsFrame.w + 0.05 + 1e-4 * t;
		const float z0    = start.z + d.z * t;
		const float z1    = start.z + d.z * tExit;
		if (min(z0, z1) > top) {
			t     = max(tExit, t * (1.0 + 1e-6));
			level = min(level + 1, levels - 1);
			continue;
		}
		if (level == 0) {
			t = z0 > top && d.z < 0.0 ? max(t, (top - start.z) / d.z) : t;
			break;
		}
		level -= 1;
	}
	return t;
}

/**
 * A cell's kind as a ray finds it: the tree's four (`CellKind`, in its
 * order: empty, filled, surface leaf, branch to a child node), and a
 * stand-in for a node not built yet, which the ray passes.
 */
const uint kindEmpty   = 0u;
const uint kindFilled  = 1u;
const uint kindSurface = 2u;
const uint kindBranch  = 3u;
const uint kindStandIn = 4u;

/**
 * The node states the walk tells apart, as the tree writes a node's
 * state byte (`NodeState`, in its order): unbuilt, being built, built
 * loose; the later ones are built fine enough.
 */
const uint stateUnbuilt = 0u;
const uint stateOpening = 1u;
const uint stateLoose   = 2u;

/**
 * Return a slot's bit of a 64-bit mask.
 *
 * @param mask The mask, low word first.
 * @param slot The slot.
 */
uint slotBit(uvec2 mask, uint slot) {
	return slot < 32u ? (mask.x >> slot) & 1u : (mask.y >> (slot - 32u)) & 1u;
}

/**
 * Return how many bits of a 64-bit mask are set below a slot.
 *
 * @param mask The mask, low word first.
 * @param slot The slot.
 */
uint belowCount(uvec2 mask, uint slot) {
	if (slot < 32u) {
		return bitCount(mask.x & ((1u << slot) - 1u));
	}
	return bitCount(mask.x) + bitCount(mask.y & ((1u << (slot - 32u)) - 1u));
}

/**
 * Return a slot's kind and payload (`slotKind()`, `slotPayload()`),
 * from a node's two quads.
 *
 * @param kinds The node's first quad: the kind masks.
 * @param bases The node's second quad: the payload bases.
 * @param slot The slot.
 */
uvec2 slotEntry(uvec4 kinds, uvec4 bases, uint slot) {
	const uvec2 lower = kinds.xy;
	const uvec2 upper = kinds.zw;
	const uint kind   = slotBit(lower, slot) | (slotBit(upper, slot) << 1);
	if (kind == kindEmpty) {
		return uvec2(kindEmpty, 0u);
	}
	const uvec2 mask = kind == kindFilled ? lower & ~upper : (kind == kindSurface ? upper & ~lower : lower & upper);
	const uint base  = kind == kindBranch ? bases.x : (kind == kindSurface ? bases.y : bases.z);
	return uvec2(kind, base + belowCount(mask, slot));
}

/**
 * The bit of an ask's node word that marks a sharp ray's ask.
 */
const uint sharpAsk = 0x80000000u;

/**
 * Ask for a node once a frame: the node, with bit 31 set for a sharp
 * ray, and the ray's t where it met it (the builders take the nearest
 * first). Past the asks' capacity the ask is only counted as dropped.
 *
 * @param node The node.
 * @param sharp Whether the ray is sharp.
 * @param t Where the ray met it.
 */
void askNode(uint node, bool sharp, float t) {
	const uint bit = 1u << (node & 31u);
	const uint was = atomicOr(askedBits[node >> 5], bit);
	if ((was & bit) != 0u) {
		return;
	}
	const uint at = atomicAdd(askCount, 1u);
	if (at < treeFrame.flags.x) {
		asks[2u * at]      = node | (sharp ? sharpAsk : 0u);
		asks[2u * at + 1u] = floatBitsToUint(t);
		return;
	}
	atomicAdd(askDropped, 1u);
}

/**
 * A cell located from the root.
 */
struct Located {
	/**
	 * Its kind, one of the `kind` constants.
	 */
	uint kind;
	/**
	 * The leaf's index (surface or solid), or the node's for a branch.
	 */
	uint payload;
	/**
	 * The cell's level: the region halved that often.
	 */
	int level;
	/**
	 * Its place at that level.
	 */
	ivec3 cell;
};

/**
 * Return the octant of the cell at a level that holds a place, as the
 * tree indexes it.
 *
 * @param place The place on the grid.
 * @param level The level.
 */
uint octantAt(ivec3 place, int level) {
	const int shift = gridLevels - level;
	return uint((place.x >> shift) & 1) | (uint((place.y >> shift) & 1) << 1) | (uint((place.z >> shift) & 1) << 2);
}

/**
 * How many nodes of the way down a lane keeps.
 */
const int keptDepth = 16;

/**
 * The nodes on each lane's way to the last cell it located: the next
 * place is located from the deepest of them that holds it (a face
 * neighbour is mostly a sibling), not from the root.
 */
shared uint keptNodes[64 * keptDepth];

/**
 * What a ray locates a place for.
 */
struct Locating {
	/**
	 * The place on the grid.
	 */
	ivec3 place;
	/**
	 * The place's bits that changed since the lane last located one.
	 */
	int changed;
	/**
	 * Whether the ray walks as a sharp one (it asks for loose nodes to be
	 * built finer).
	 */
	bool sharp;
	/**
	 * Where the ray is, which an ask carries.
	 */
	float t;
};

/**
 * Return the cell that holds a place: from the deepest kept node that
 * holds it, down the nodes, asking for each node not built yet (and,
 * for a sharp ray, each loose one), stamping each it enters with the
 * frame.
 *
 * @param locating The place and the ray.
 * @param kept How many of the lane's kept nodes stand on the way to the
 * last place; set to those on the way to this one.
 */
Located located(Locating locating, inout int kept) {
	Located found;
	found.kind      = treeFrame.root.x;
	found.payload   = treeFrame.root.y;
	found.level     = 0;
	int depth       = 0;
	const uint lane = gl_LocalInvocationIndex * keptDepth;
	if (kept > 0) {
		const int bits        = locating.changed;
		const int commonLevel = bits == 0 ? gridLevels : gridLevels - 1 - findMSB(bits);
		depth                 = min(kept - 1, commonLevel / 2);
		found.kind            = kindBranch;
		found.payload         = keptNodes[lane + uint(depth)];
		found.level           = 2 * depth;
	}
	for (; depth < keptDepth && found.kind == kindBranch; ++depth) {
		const uint node   = min(found.payload, treeFrame.root.z - 1u);
		const uvec4 kinds = nodeQuads[node * 2u];
		const uvec4 bases = nodeQuads[node * 2u + 1u];
		const uint last   = bases.w;
		const uint state  = (last >> 16) & 0xFFu;
		if (state == stateUnbuilt || (state == stateOpening && ((last >> 8) & 0xFFu) == 0u)) {
			askNode(node, locating.sharp, locating.t);
			found.kind = kindStandIn;
			kept       = depth;
			break;
		}
		if (state == stateLoose && locating.sharp) {
			askNode(node, true, locating.t);
		}
		if ((last >> 24) != uint(treeFrame.eyePlace.w)) {
			nodeBytes[node * 32u + 31u] = uint8_t(treeFrame.eyePlace.w);
		}
		keptNodes[lane + uint(depth)] = node;
		kept                          = depth + 1;
		const uint coarse             = octantAt(locating.place, found.level + 1);
		if (((last >> 8) & (1u << coarse)) == 0u) {
			found.kind = kindEmpty;
			found.level += 1;
			break;
		}
		if ((last & (1u << coarse)) != 0u) {
			const uvec2 entry = slotEntry(kinds, bases, coarse * 8u);
			found.kind        = entry.x;
			found.payload     = entry.y;
			found.level += 1;
			break;
		}
		const uint fine   = octantAt(locating.place, found.level + 2);
		const uvec2 entry = slotEntry(kinds, bases, coarse * 8u + fine);
		found.kind        = entry.x;
		found.payload     = entry.y;
		found.level += 2;
	}
	found.cell = locating.place >> (gridLevels - found.level);
	return found;
}

/**
 * A polynomial of degree four or less in a leg's parameter.
 */
struct Quartic {
	/**
	 * The coefficient of s^4.
	 */
	float fourth;
	/**
	 * The coefficient of s^3.
	 */
	float cube;
	/**
	 * The coefficient of s^2.
	 */
	float square;
	/**
	 * The coefficient of s.
	 */
	float linear;
	/**
	 * The constant.
	 */
	float constant;
};

/**
 * How far past a leg's ends a root still counts.
 */
const float rootSlack = 1e-4;

/**
 * The share of a quartic's coefficients its sign test allows for
 * rounding.
 */
const float signSlack = 1e-5;

/**
 * How many crossings a leaf keeps, the first ones (8 faces of 4 roots
 * could make 32; 4 keeps the march's registers low).
 */
const int mostCrossings = 4;

/**
 * How many Newton steps a quartic's root takes at most.
 */
const int newtonSteps = 40;

/**
 * Return a linear polynomial.
 *
 * @param b The coefficient of s.
 * @param c The constant.
 */
Quartic linearQuartic(float b, float c) {
	return Quartic(0.0, 0.0, 0.0, b, c);
}

/**
 * Return a run word as a float.
 *
 * @param at The word's index.
 */
float runFloat(uint at) {
	return uintBitsToFloat(runWords[at]);
}

/**
 * Return how many words a truth table of a count of faces takes.
 *
 * @param count The faces.
 */
uint tableWords(uint count) {
	return count <= 1u ? 0u : max(1u, (1u << count) / 32u);
}

/**
 * A face's kind (`faceKind()`): a plane, a quadric, a patch or a ring.
 */
const uint planeFace   = 0u;
const uint quadricFace = 1u;
const uint patchFace   = 2u;
const uint ringFace    = 3u;

/**
 * How many words a plane takes: its normal and offset.
 */
const uint planeWords = 4u;

/**
 * How many words a quadric takes: its ten coefficients.
 */
const uint quadricWords = 10u;

/**
 * How many words a ring takes: its affine map's twelve, its major and
 * its minor radius.
 */
const uint ringWords = 14u;

/**
 * How many words a flat patch takes, its step's word included; a bent
 * one takes `bentPatchWords`.
 */
const uint flatPatchWords = 5u;

/**
 * How many words a bent patch takes, its step's word included.
 */
const uint bentPatchWords = 11u;

/**
 * How many words a face's slab takes after it, where the run is slabbed
 * (`slabWordCount`).
 */
const uint slabWords = 3u;

/**
 * Return how many faces a run holds, from its header (`RunHeader`).
 *
 * @param header The run's header word.
 */
uint faceCount(uint header) {
	return header & 0xFu;
}

/**
 * Return how many words a Build pass member wrote after a run's table
 * (`RunHeader::passWords`).
 *
 * @param header The run's header word.
 */
uint passWordCount(uint header) {
	return (header >> 5) & 7u;
}

/**
 * Return the faces every inside entry of a run's table has inside
 * (`RunHeader::needed`), face k's bit 1 << k.
 *
 * @param header The run's header word.
 */
uint neededFaces(uint header) {
	return (header >> 24) & 0xFFu;
}

/**
 * Return whether a run's faces that are not planes are followed by
 * their slabs (`RunHeader::slabbed`).
 *
 * @param header The run's header word.
 */
bool isSlabbed(uint header) {
	return ((header >> 4) & 1u) != 0u;
}

/**
 * Return a run's first pass word, after its header and table.
 *
 * @param run The run's first word.
 * @param header The run's header word.
 */
uint firstPassWord(uint run, uint header) {
	return run + 1u + tableWords(faceCount(header));
}

/**
 * Return a run's first face's first word, after its pass words.
 *
 * @param run The run's first word.
 * @param header The run's header word.
 */
uint firstFaceWord(uint run, uint header) {
	return firstPassWord(run, header) + passWordCount(header);
}

/**
 * Return a face's kind from its run's header: `planeFace`,
 * `quadricFace`, `patchFace` or `ringFace`.
 *
 * @param header The run's header word.
 * @param face The face.
 */
uint faceKind(uint header, uint face) {
	const bool patched = ((header >> (8u + face)) & 1u) != 0u;
	const bool plane   = ((header >> (16u + face)) & 1u) != 0u;
	return patched ? (plane ? ringFace : patchFace) : (plane ? planeFace : quadricFace);
}

/**
 * Return how many words a face takes in its run, its slab's three
 * included.
 *
 * @param header The run's header word.
 * @param face The face.
 * @param at The face's first word.
 */
uint faceWords(uint header, uint face, uint at) {
	const uint kind    = faceKind(header, face);
	const uint bare    = kind == planeFace ? planeWords : (kind == quadricFace ? quadricWords : (kind == ringFace ? ringWords : (runFloat(at) < 0.0 || (runWords[at] >> 31) != 0u ? bentPatchWords : flatPatchWords)));
	const bool slabbed = isSlabbed(header) && kind != planeFace;
	return bare + (slabbed ? slabWords : 0u);
}

/**
 * Return whether a sign pattern of the faces is inside, by the run's
 * truth table.
 *
 * @param run The run's first word.
 * @param count The faces.
 * @param bits The sign pattern, bit k set where face k is negative.
 */
bool runInside(uint run, uint count, uint bits) {
	if (count == 1u) {
		return bits == 1u;
	}
	return ((runWords[run + 1u + bits / 32u] >> (bits % 32u)) & 1u) != 0u;
}

/**
 * Return a patch's weight: a 16-bit step count times the patch's step.
 *
 * @param at The patch's first word.
 * @param k The weight's index.
 * @param step The patch's step.
 */
float patchWeight(uint at, uint k, float step) {
	const uint word = runWords[at + 1u + k / 2u];
	const int steps = (k % 2u) == 0u ? int(word << 16) >> 16 : int(word) >> 16;
	return float(steps) * step;
}

/**
 * Return a quadric face along a leg.
 *
 * @param at The face's first word.
 * @param p Where the leg starts, in the cell's unit coordinates.
 * @param d The leg's rate.
 */
Quartic quadricAlong(uint at, vec3 p, vec3 d) {
	const float f0 = runFloat(at);
	const float f1 = runFloat(at + 1u);
	const float f2 = runFloat(at + 2u);
	const float f3 = runFloat(at + 3u);
	const float f4 = runFloat(at + 4u);
	const float f5 = runFloat(at + 5u);
	const float f6 = runFloat(at + 6u);
	const float f7 = runFloat(at + 7u);
	const float f8 = runFloat(at + 8u);
	const float f9 = runFloat(at + 9u);
	const float a  = f0 * d.x * d.x + f1 * d.y * d.y + f2 * d.z * d.z + f3 * d.x * d.y + f4 * d.x * d.z + f5 * d.y * d.z;
	const float b  = 2.0 * (f0 * p.x * d.x + f1 * p.y * d.y + f2 * p.z * d.z) + f3 * (p.x * d.y + p.y * d.x) + f4 * (p.x * d.z + p.z * d.x) + f5 * (p.y * d.z + p.z * d.y) + f6 * d.x + f7 * d.y + f8 * d.z;
	const float c  = f0 * p.x * p.x + f1 * p.y * p.y + f2 * p.z * p.z + f3 * p.x * p.y + f4 * p.x * p.z + f5 * p.y * p.z + f6 * p.x + f7 * p.y + f8 * p.z + f9;
	return Quartic(0.0, 0.0, a, b, c);
}

/**
 * Four weights of a bilinear term.
 */
struct Bilinear {
	/**
	 * The constant weight.
	 */
	float w0;
	/**
	 * The weight of the first coordinate.
	 */
	float w1;
	/**
	 * The weight of the second coordinate.
	 */
	float w2;
	/**
	 * The weight of their product.
	 */
	float w3;
};

/**
 * Return a bilinear term along a leg as a quadratic's (a, b, c).
 *
 * @param w The weights.
 * @param first The first coordinate along the leg: start, rate.
 * @param second The second coordinate along the leg.
 */
vec3 bilinearAlong(Bilinear w, vec2 first, vec2 second) {
	return vec3(w.w3 * first.y * second.y, (w.w1 * first.y + w.w2 * second.y) + w.w3 * (first.x * second.y + second.x * first.y), (w.w0 + w.w1 * first.x + w.w2 * second.x) + w.w3 * first.x * second.x);
}

/**
 * Add the product of two quadratics, each as (a, b, c), to a quartic.
 *
 * @param into The quartic.
 * @param l The first quadratic.
 * @param r The second quadratic.
 */
void addProduct(inout Quartic into, vec3 l, vec3 r) {
	into.fourth += l.x * r.x;
	into.cube += l.x * r.y + l.y * r.x;
	into.square += (l.x * r.z + l.z * r.x) + l.y * r.y;
	into.linear += l.y * r.z + l.z * r.y;
	into.constant += l.z * r.z;
}

/**
 * Return four of a patch's bent weights.
 *
 * @param at The patch's first word.
 * @param first The index of the first of the four.
 * @param step The patch's step.
 */
Bilinear bentWeights(uint at, uint first, float step) {
	return Bilinear(patchWeight(at, first, step), patchWeight(at, first + 1u, step), patchWeight(at, first + 2u, step), patchWeight(at, first + 3u, step));
}

/**
 * Return a patch face along a leg.
 *
 * @param at The face's first word.
 * @param u Where the leg starts, in the cell's unit coordinates.
 * @param d The leg's rate.
 */
Quartic patchAlong(uint at, vec3 u, vec3 d) {
	const float signedStep = runFloat(at);
	const float weightStep = abs(signedStep);
	const bool bent        = (runWords[at] >> 31) != 0u;
	float c[8];
	for (uint k = 0u; k < 8u; ++k) {
		c[k] = patchWeight(at, k, weightStep);
	}
	const float p0      = c[0] + c[1] * u.x;
	const float p1      = c[1] * d.x;
	const float r0      = c[4] + c[5] * u.x;
	const float r1      = c[5] * d.x;
	const float q0      = c[2] + c[3] * u.x;
	const float q1      = c[3] * d.x;
	const float s0      = c[6] + c[7] * u.x;
	const float s1      = c[7] * d.x;
	const float first0  = p0 + q0 * u.y;
	const float first1  = (p1 + q0 * d.y) + q1 * u.y;
	const float first2  = q1 * d.y;
	const float second0 = r0 + s0 * u.y;
	const float second1 = (r1 + s0 * d.y) + s1 * u.y;
	const float second2 = s1 * d.y;
	Quartic q           = Quartic(0.0, second2 * d.z, (first2 + second1 * d.z) + second2 * u.z, (first1 + second0 * d.z) + second1 * u.z, first0 + second0 * u.z);
	if (!bent) {
		return q;
	}
	const vec2 x = vec2(u.x, d.x);
	const vec2 y = vec2(u.y, d.y);
	const vec2 z = vec2(u.z, d.z);
	addProduct(q, vec3(d.x * d.x, 2.0 * u.x * d.x, u.x * u.x), bilinearAlong(bentWeights(at, 8u, weightStep), y, z));
	addProduct(q, vec3(d.y * d.y, 2.0 * u.y * d.y, u.y * u.y), bilinearAlong(bentWeights(at, 12u, weightStep), x, z));
	addProduct(q, vec3(d.z * d.z, 2.0 * u.z * d.z, u.z * u.z), bilinearAlong(bentWeights(at, 16u, weightStep), x, y));
	return q;
}

/**
 * Return a ring face (a torus under an affine map) along a leg.
 *
 * @param at The face's first word.
 * @param base Where the leg starts, in the cell's unit coordinates.
 * @param rate The leg's rate.
 */
Quartic ringAlong(uint at, vec3 base, vec3 rate) {
	vec3 p;
	vec3 d;
	for (uint k = 0u; k < 3u; ++k) {
		p[k] = runFloat(at + k) + runFloat(at + 3u + k) * base.x + runFloat(at + 6u + k) * base.y + runFloat(at + 9u + k) * base.z;
		d[k] = runFloat(at + 3u + k) * rate.x + runFloat(at + 6u + k) * rate.y + runFloat(at + 9u + k) * rate.z;
	}
	const float major = runFloat(at + 12u);
	const float minor = runFloat(at + 13u);
	const float dd    = dot(d, d);
	const float pd    = 2.0 * dot(p, d);
	const float pp    = dot(p, p);
	const float q2    = dd;
	const float q1    = pd;
	const float q0    = pp + major * major - minor * minor;
	const float r2    = dd - d.z * d.z;
	const float r1    = pd - 2.0 * p.z * d.z;
	const float r0    = pp - p.z * p.z;
	const float m     = 4.0 * major * major;
	const Quartic q   = Quartic(q2 * q2, 2.0 * q2 * q1, q1 * q1 + 2.0 * q2 * q0 - m * r2, 2.0 * q1 * q0 - m * r1, q0 * q0 - m * r0);
	return minor < 0.0 ? Quartic(-q.fourth, -q.cube, -q.square, -q.linear, -q.constant) : q;
}

/**
 * Return a quartic's value.
 *
 * @param q The quartic.
 * @param s Where.
 */
float quarticValue(Quartic q, float s) {
	return (((q.fourth * s + q.cube) * s + q.square) * s + q.linear) * s + q.constant;
}

/**
 * Return a quartic's slope.
 *
 * @param q The quartic.
 * @param s Where.
 */
float quarticSlope(Quartic q, float s) {
	return ((4.0 * q.fourth * s + 3.0 * q.cube) * s + 2.0 * q.square) * s + q.linear;
}

/**
 * Return the value of a quartic's cubic part (its fourth ignored).
 *
 * @param q The quartic.
 * @param s Where.
 */
float cubicValue(Quartic q, float s) {
	return ((q.cube * s + q.square) * s + q.linear) * s + q.constant;
}

/**
 * Return the slope of a quartic's cubic part.
 *
 * @param q The quartic.
 * @param s Where.
 */
float cubicSlope(Quartic q, float s) {
	return (3.0 * q.cube * s + 2.0 * q.square) * s + q.linear;
}

/**
 * Up to four roots, rising.
 */
struct Roots {
	/**
	 * The roots.
	 */
	vec4 at;
	/**
	 * How many.
	 */
	int count;
};

/**
 * Add a root where it lies in a window and there is room.
 *
 * @param roots The roots.
 * @param root The root.
 * @param window Where roots count.
 */
void addRoot(inout Roots roots, float root, Window window) {
	if (root >= window.lower && root <= window.upper && roots.count < 4) {
		roots.at[roots.count] = root;
		roots.count += 1;
	}
}

/**
 * Return the roots of a quadratic (a s^2 + b s + c) in a window,
 * rising; a linear one where a is 0.
 *
 * @param abc The coefficients a, b, c.
 * @param window Where roots count.
 */
Roots quadraticRoots(vec3 abc, Window window) {
	const float a = abc.x;
	const float b = abc.y;
	const float c = abc.z;
	Roots roots   = Roots(vec4(0.0), 0);
	if (a == 0.0) {
		if (b != 0.0) {
			addRoot(roots, -c / b, window);
		}
		return roots;
	}
	const float discriminant = b * b - 4.0 * a * c;
	if (discriminant < 0.0) {
		return roots;
	}
	const float root   = sqrt(discriminant);
	const float q      = -0.5 * (b + (b >= 0.0 ? root : -root));
	const float first  = q / a;
	const float second = q != 0.0 ? c / q : first;
	addRoot(roots, min(first, second), window);
	addRoot(roots, max(first, second), window);
	return roots;
}

/**
 * Return the linear root strictly inside a window, where b is not
 * nearly 0.
 *
 * @param b The coefficient of s.
 * @param c The constant.
 * @param window Where roots count, ends excluded.
 */
Roots openLinearRoots(float b, float c, Window window) {
	Roots roots = Roots(vec4(0.0), 0);
	if (abs(b) > 1e-12) {
		const float r = -c / b;
		if (r > window.lower && r < window.upper) {
			roots.at[0] = r;
			roots.count = 1;
		}
	}
	return roots;
}

/**
 * Return the roots of a quadratic strictly inside a window, rising.
 *
 * @param abc The coefficients a, b, c.
 * @param window Where roots count, ends excluded.
 */
Roots openQuadraticRoots(vec3 abc, Window window) {
	const float a = abc.x;
	const float b = abc.y;
	const float c = abc.z;
	if (abs(a) <= 1e-12) {
		return openLinearRoots(b, c, window);
	}
	Roots roots              = Roots(vec4(0.0), 0);
	const float discriminant = b * b - 4.0 * a * c;
	if (discriminant <= 0.0) {
		return roots;
	}
	const float q      = -0.5 * (b + (b >= 0.0 ? sqrt(discriminant) : -sqrt(discriminant)));
	const float first  = q / a;
	const float second = q != 0.0 ? c / q : first;
	const float low    = min(first, second);
	const float high   = max(first, second);
	if (low > window.lower && low < window.upper) {
		roots.at[roots.count] = low;
		roots.count += 1;
	}
	if (high > window.lower && high < window.upper) {
		roots.at[roots.count] = high;
		roots.count += 1;
	}
	return roots;
}

/**
 * Return a Newton step where it stays inside its bracket, else the
 * bracket's middle.
 *
 * @param next The Newton step.
 * @param bracket The bracket.
 */
float bracketed(float next, Window bracket) {
	return next > bracket.lower && next < bracket.upper ? next : 0.5 * (bracket.lower + bracket.upper);
}

/**
 * A root's bracket, with the sign at its lower end.
 */
struct Bracket {
	/**
	 * The bracket.
	 */
	Window window;
	/**
	 * The polynomial's value at its lower end.
	 */
	float atLower;
};

/**
 * Return the root of a quartic's cubic part in a bracket, by Newton
 * steps kept inside the shrinking bracket.
 *
 * @param slope The cubic (in a quartic, its fourth ignored).
 * @param bracket The bracket and the sign at its lower end.
 */
float settledCubic(Quartic slope, Bracket bracket) {
	float lower = bracket.window.lower;
	float upper = bracket.window.upper;
	float s     = 0.5 * (lower + upper);
	for (int iteration = 0; iteration < 12; ++iteration) {
		const float here = cubicValue(slope, s);
		if (here == 0.0) {
			break;
		}
		const bool same        = (here < 0.0) == (bracket.atLower < 0.0);
		lower                  = same ? s : lower;
		upper                  = same ? upper : s;
		const float derivative = cubicSlope(slope, s);
		const float next       = bracketed(derivative != 0.0 ? s - here / derivative : 0.5 * (lower + upper), Window(lower, upper));
		const bool settled     = abs(next - s) <= 1e-6 * max(1.0, abs(s));
		s                      = next;
		if (settled) {
			break;
		}
	}
	return s;
}

/**
 * Return the roots of a quartic's cubic part strictly inside a window,
 * rising: one in each stretch between its turns where its sign changes.
 *
 * @param slope The cubic.
 * @param window Where roots count.
 */
Roots cubicRoots(Quartic slope, Window window) {
	if (abs(slope.cube) <= 1e-12) {
		return openQuadraticRoots(vec3(slope.square, slope.linear, slope.constant), window);
	}
	const Roots inner       = openQuadraticRoots(vec3(3.0 * slope.cube, 2.0 * slope.square, slope.linear), window);
	float breaks[4]         = float[4](window.lower, inner.at.x, inner.at.y, window.upper);
	breaks[inner.count + 1] = window.upper;
	Roots roots             = Roots(vec4(0.0), 0);
	for (int k = 0; k <= inner.count; ++k) {
		const float here  = cubicValue(slope, breaks[k]);
		const float there = cubicValue(slope, breaks[k + 1]);
		if (here == 0.0) {
			roots.at[roots.count] = breaks[k];
			roots.count += 1;
			continue;
		}
		if ((here < 0.0) != (there < 0.0)) {
			roots.at[roots.count] = settledCubic(slope, Bracket(Window(breaks[k], breaks[k + 1]), here));
			roots.count += 1;
		}
	}
	return roots;
}

/**
 * Return the root of a quartic in a bracket, by Newton steps kept
 * inside the shrinking bracket.
 *
 * @param q The quartic.
 * @param bracket The bracket and the sign at its lower end.
 */
float settledQuartic(Quartic q, Bracket bracket) {
	float lower = bracket.window.lower;
	float upper = bracket.window.upper;
	float s     = 0.5 * (lower + upper);
	for (int iteration = 0; iteration < newtonSteps; ++iteration) {
		const float here = quarticValue(q, s);
		if (here == 0.0) {
			break;
		}
		const bool same        = (here < 0.0) == (bracket.atLower < 0.0);
		lower                  = same ? s : lower;
		upper                  = same ? upper : s;
		const float derivative = quarticSlope(q, s);
		const float next       = bracketed(derivative != 0.0 ? s - here / derivative : 0.5 * (lower + upper), Window(lower, upper));
		const bool settled     = abs(next - s) <= 1e-6 * max(1.0, abs(s));
		s                      = next;
		if (settled) {
			break;
		}
	}
	return s;
}

/**
 * Return whether a quartic keeps one sign over a window, proven by its
 * Bernstein coefficients (`shiftedQuartic()`, `stretchedQuartic()`)
 * clearing a slack.
 *
 * @param q The quartic.
 * @param window The window.
 */
bool keepsOneSign(Quartic q, Window window) {
	const float l     = window.lower;
	const float w     = window.upper - window.lower;
	const Quartic t   = Quartic(q.fourth, q.cube + 4.0 * q.fourth * l, q.square + (3.0 * q.cube + 6.0 * q.fourth * l) * l, q.linear + (2.0 * q.square + (3.0 * q.cube + 4.0 * q.fourth * l) * l) * l, quarticValue(q, l));
	const float w2    = w * w;
	const Quartic s   = Quartic(t.fourth * w2 * w2, t.cube * w2 * w, t.square * w2, t.linear * w, t.constant);
	const float b0    = s.constant;
	const float b1    = s.constant + 0.25 * s.linear;
	const float b2    = s.constant + 0.5 * s.linear + s.square / 6.0;
	const float b3    = s.constant + 0.75 * s.linear + 0.5 * s.square + 0.25 * s.cube;
	const float b4    = s.constant + s.linear + s.square + s.cube + s.fourth;
	const float slack = signSlack * ((abs(q.fourth) + abs(q.cube)) + (abs(q.square) + abs(q.linear)) + abs(q.constant));
	const bool above  = b0 > slack && b1 > slack && b2 > slack && b3 > slack && b4 > slack;
	const bool below  = b0 < -slack && b1 < -slack && b2 < -slack && b3 < -slack && b4 < -slack;
	return above || below;
}

/**
 * Return the roots of a quartic in a window, rising: one in each
 * stretch between its turns where its sign changes.
 *
 * @param q The quartic.
 * @param window Where roots count.
 */
Roots quarticRoots(Quartic q, Window window) {
	Roots roots = Roots(vec4(0.0), 0);
	if (keepsOneSign(q, window)) {
		return roots;
	}
	const Quartic slope = Quartic(0.0, 4.0 * q.fourth, 3.0 * q.cube, 2.0 * q.square, q.linear);
	const Roots turns   = cubicRoots(slope, window);
	float breaks[5]     = float[5](window.lower, 0.0, 0.0, 0.0, 0.0);
	int total           = 1;
	for (int k = 0; k < turns.count; ++k) {
		breaks[total] = turns.at[k];
		total += 1;
	}
	breaks[total] = window.upper;
	for (int k = 0; k < total; ++k) {
		const float here  = quarticValue(q, breaks[k]);
		const float there = quarticValue(q, breaks[k + 1]);
		if (here != 0.0 && (here < 0.0) != (there < 0.0)) {
			addRoot(roots, settledQuartic(q, Bracket(Window(breaks[k], breaks[k + 1]), here)), window);
		}
	}
	return roots;
}

/**
 * Where a ray lands in a surface leaf.
 */
struct Landing {
	/**
	 * Whether it lands.
	 */
	bool found;
	/**
	 * Where along the leg: 0 at its entry, 1 at its exit.
	 */
	float at;
	/**
	 * The face it crosses.
	 */
	uint face;
	/**
	 * The face's first word.
	 */
	uint word;
	/**
	 * Whether the leg starts inside: it lands on the cell's side it
	 * enters, and the face is the one that puts its start inside.
	 */
	bool entered;
	/**
	 * The faces' signs where it lands, bit k set where face k is
	 * negative.
	 */
	uint bits;
};

/**
 * A leg of a ray through a cell, in the cell's unit coordinates.
 */
struct Leg {
	/**
	 * Where it enters.
	 */
	vec3 base;
	/**
	 * Its rate: where it leaves less where it enters.
	 */
	vec3 rate;
	/**
	 * The lower end of its root window: -rootSlack, or 0 where the leg
	 * starts at the ray's origin, so that no crossing behind the origin
	 * counts.
	 */
	float lower;
};

/**
 * Return a face of a run along a leg, as a polynomial in the leg's
 * parameter.
 *
 * @param kind The face's kind.
 * @param at The face's first word.
 * @param leg The leg.
 */
Quartic faceAlong(uint kind, uint at, Leg leg) {
	if (kind == planeFace) {
		const vec4 f = vec4(runFloat(at), runFloat(at + 1u), runFloat(at + 2u), runFloat(at + 3u));
		return linearQuartic(dot(f.xyz, leg.rate), dot(f.xyz, leg.base) + f.w);
	}
	if (kind == quadricFace) {
		return quadricAlong(at, leg.base, leg.rate);
	}
	if (kind == patchFace) {
		return patchAlong(at, leg.base, leg.rate);
	}
	return ringAlong(at, leg.base, leg.rate);
}

/**
 * The material a ray from outside every body travels in: none.
 */
const uint noWithin = 0xFFFFFFFFu;

/**
 * Return the material a face of a surface leaf wears (defined below,
 * with the materials).
 *
 * @param surface The leaf's index.
 * @param run The run's first word.
 * @param face The face.
 * @param bits The faces' signs at the hit, bit k set where face k is
 * negative.
 */
uint surfaceMaterial(uint surface, uint run, uint face, uint bits);

/**
 * A surface leaf a ray crosses, and what it travels in.
 */
struct LeafCrossing {
	/**
	 * The leaf's run's first word.
	 */
	uint run;
	/**
	 * The leaf's index.
	 */
	uint surface;
	/**
	 * `noWithin`, or the material of the glass the ray travels in.
	 */
	uint within;
};

/**
 * The crossings a leaf keeps: the first `mostCrossings`, rising, their
 * faces packed four bits each.
 */
struct Crossings {
	/**
	 * Where each crossing lies along the leg.
	 */
	float at[mostCrossings];
	/**
	 * Crossing i's face in bits 4i to 4i + 3.
	 */
	uint faces;
	/**
	 * How many are kept.
	 */
	int count;
	/**
	 * Whether some were dropped past the kept ones.
	 */
	bool overflow;
};

/**
 * Keep a root among a leaf's crossings, in order; past
 * `mostCrossings`, only one before the last kept, which it drops.
 *
 * @param crossings The crossings.
 * @param root Where the face crosses.
 * @param face The face.
 */
void keptCrossing(inout Crossings crossings, float root, uint face) {
	if (crossings.count == mostCrossings) {
		crossings.overflow = true;
		if (!(root < crossings.at[mostCrossings - 1])) {
			return;
		}
		crossings.count -= 1;
	}
	int i = crossings.count;
	for (; i > 0 && crossings.at[i - 1] > root; --i) {
		crossings.at[i] = crossings.at[i - 1];
	}
	crossings.at[i] = root;
	const uint low  = crossings.faces & ((1u << (4 * i)) - 1u);
	const uint high = i < 8 ? (crossings.faces >> (4 * i)) : 0u;
	crossings.faces = low | (face << (4 * i)) | (i < 7 ? high << (4 * i + 4) : 0u);
	crossings.count += 1;
}

/**
 * Return the word at which a run's face starts.
 *
 * @param header The run's header word.
 * @param first The first face's first word.
 * @param face The face.
 */
uint faceWord(uint header, uint first, uint face) {
	uint word = first;
	for (uint k = 0u; k < face; ++k) {
		word += faceWords(header, k, word);
	}
	return word;
}

/**
 * Return the sign pattern of a leaf's faces before its first crossing:
 * read in the widest gap between crossings and unwound
 * (`startingBits()`).
 *
 * @param crossing The leaf.
 * @param leg The leg.
 * @param crossings Its kept crossings.
 */
uint startingBits(LeafCrossing crossing, Leg leg, Crossings crossings) {
	const uint header = runWords[crossing.run];
	const uint count  = faceCount(header);
	int widest        = 0;
	float widestWidth = -1.0;
	const int lastGap = crossings.overflow ? crossings.count - 1 : crossings.count;
	for (int gap = 0; gap <= lastGap; ++gap) {
		const float low  = gap == 0 ? 0.0 : crossings.at[gap - 1];
		const float high = gap == crossings.count ? 1.0 : crossings.at[gap];
		if (high - low > widestWidth) {
			widestWidth = high - low;
			widest      = gap;
		}
	}
	const float middle = (widest == 0 ? 0.0 : crossings.at[widest - 1]) + 0.5 * widestWidth;
	uint bits          = 0u;
	uint at            = firstFaceWord(crossing.run, header);
	for (uint face = 0u; face < count; ++face) {
		const bool inside = quarticValue(faceAlong(faceKind(header, face), at, leg), middle) < 0.0;
		bits |= inside ? 1u << face : 0u;
		at += faceWords(header, face, at);
	}
	for (int i = 0; i < widest; ++i) {
		bits ^= 1u << ((crossings.faces >> (4 * i)) & 0xFu);
	}
	return bits;
}

/**
 * Return a leaf's crossings along a leg, or none at all where a face
 * the inside needs keeps outside over the whole leg (a ray from
 * outside only).
 *
 * @param crossing The leaf and what the ray travels in.
 * @param leg The leg.
 * @param missed Set where a needed face keeps outside.
 */
Crossings leafCrossings(LeafCrossing crossing, Leg leg, out bool missed) {
	const bool leaving  = crossing.within != noWithin;
	const uint header   = runWords[crossing.run];
	const uint count    = faceCount(header);
	const uint needed   = neededFaces(header);
	const Window window = Window(leg.lower, 1.0 + rootSlack);
	Crossings crossings;
	crossings.faces    = 0u;
	crossings.count    = 0;
	crossings.overflow = false;
	missed             = false;
	uint at            = firstFaceWord(crossing.run, header);
	for (uint face = 0u; face < count; ++face) {
		const uint kind   = faceKind(header, face);
		const uint words  = faceWords(header, face, at);
		const Quartic q   = faceAlong(kind, at, leg);
		const Roots roots = kind < patchFace ? quadraticRoots(vec3(q.square, q.linear, q.constant), window) : quarticRoots(q, window);
		if (!leaving && ((needed >> face) & 1u) != 0u && roots.count == 0 && !(quarticValue(q, 0.5) < 0.0)) {
			missed = true;
			break;
		}
		for (int k = 0; k < roots.count; ++k) {
			keptCrossing(crossings, roots.at[k], face);
		}
		at += words;
	}
	return crossings;
}

/**
 * Return the face that puts a leg's start inside a run (outside where
 * the ray leaves): the first whose sign alone turns it, else face 0.
 * Its paint is the paint of the side the leg enters.
 *
 * @param run The run's first word.
 * @param count The faces.
 * @param bits The start's sign pattern.
 * @param leaving Whether the ray leaves the inside.
 */
uint enteringFace(uint run, uint count, uint bits, bool leaving) {
	uint face = 0u;
	for (; face < count; ++face) {
		if (runInside(run, count, bits ^ (1u << face)) == leaving) {
			break;
		}
	}
	return face < count ? face : 0u;
}

/**
 * Return whether crossing a face at a sign pattern takes a point into
 * or out of the solid of the program the face comes from
 * (`facedBorder()`): the table read with the other programs' faces at
 * a pattern the table has outside, where every program is outside. A
 * plane of a box that runs on through a ball beside it is no border
 * inside the ball. True where the face's program is not known.
 *
 * @param run The run's first word.
 * @param face The face.
 * @param bits The faces' signs on either side of the crossing.
 */
bool ownerBorder(uint run, uint face, uint bits) {
	const uint header = runWords[run];
	const uint count  = faceCount(header);
	const uint owners = runWords[firstPassWord(run, header)];
	const uint owner  = (owners >> (4u * face)) & 0xFu;
	if (passWordCount(header) == 0u || owner == 0xFu) {
		return true;
	}
	uint own     = 0u;
	uint outside = 0u;
	for (uint k = 0u; k < count; ++k) {
		own |= ((owners >> (4u * k)) & 0xFu) == owner ? 1u << k : 0u;
	}
	for (uint w = tableWords(count); w > 0u; --w) {
		const uint zeros = ~runWords[run + w] & (count < 5u ? (1u << (1u << count)) - 1u : 0xFFFFFFFFu);
		outside          = zeros != 0u ? (w - 1u) * 32u + uint(findLSB(zeros)) : outside;
	}
	const uint at = (bits & own) | (outside & ~own);
	return runInside(run, count, at) != runInside(run, count, at ^ (1u << face));
}

/**
 * Return where a ray meets a surface leaf over its leg (`landLeaf()`):
 * a ray from outside at the first crossing where the table turns
 * inside; a ray inside a glass at the first where it turns outside, or
 * where it stays inside but passes into or out of another solid
 * (`ownerBorder()`) whose face is of another material (a glass resting
 * on a floor: the floor). Ties go to the first crossing;
 * at most `mostCrossings` are kept, and where more were dropped the last
 * kept one stands in for them.
 *
 * @param crossing The leaf and what the ray travels in.
 * @param leg The leg.
 */
Landing landedLeaf(LeafCrossing crossing, Leg leg) {
	const Landing none        = Landing(false, 0.0, 0u, 0u, false, 0u);
	bool missed               = false;
	const Crossings crossings = leafCrossings(crossing, leg, missed);
	if (missed) {
		return none;
	}
	const bool leaving = crossing.within != noWithin;
	const uint header  = runWords[crossing.run];
	const uint count   = faceCount(header);
	const uint first   = firstFaceWord(crossing.run, header);
	uint bits          = startingBits(crossing, leg, crossings);
	if (runInside(crossing.run, count, bits) != leaving) {
		const uint face = enteringFace(crossing.run, count, bits, leaving);
		return Landing(true, 0.0, face, faceWord(header, first, face), true, bits);
	}
	int i = 0;
	for (; i < crossings.count; ++i) {
		const uint face = (crossings.faces >> (4 * i)) & 0xFu;
		bits ^= 1u << face;
		const bool turned = runInside(crossing.run, count, bits) != leaving;
		if (turned || (leaving && ownerBorder(crossing.run, face, bits) && surfaceMaterial(crossing.surface, crossing.run, face, bits) != crossing.within)) {
			break;
		}
	}
	const bool crossed = i < crossings.count;
	if (!crossed && !(crossings.overflow && crossings.count > 0)) {
		return none;
	}
	const int kept  = crossed ? i : crossings.count - 1;
	const uint face = (crossings.faces >> (4 * kept)) & 0xFu;
	return Landing(true, max(crossings.at[kept], 0.0), face, faceWord(header, first, face), false, bits);
}

/**
 * Return a quadric face's gradient at a point of its cell.
 *
 * @param at The face's first word.
 * @param u The point, in the cell's unit coordinates.
 */
vec3 quadricGradient(uint at, vec3 u) {
	const float f0 = runFloat(at);
	const float f1 = runFloat(at + 1u);
	const float f2 = runFloat(at + 2u);
	const float f3 = runFloat(at + 3u);
	const float f4 = runFloat(at + 4u);
	const float f5 = runFloat(at + 5u);
	const float f6 = runFloat(at + 6u);
	const float f7 = runFloat(at + 7u);
	const float f8 = runFloat(at + 8u);
	return vec3(2.0 * f0 * u.x + f3 * u.y + f4 * u.z + f6, 2.0 * f1 * u.y + f3 * u.x + f5 * u.z + f7, 2.0 * f2 * u.z + f4 * u.x + f5 * u.y + f8);
}

/**
 * Return a ring face's gradient at a point of its cell.
 *
 * @param at The face's first word.
 * @param u The point, in the cell's unit coordinates.
 */
vec3 ringGradient(uint at, vec3 u) {
	vec3 v;
	for (uint k = 0u; k < 3u; ++k) {
		v[k] = runFloat(at + k) + runFloat(at + 3u + k) * u.x + runFloat(at + 6u + k) * u.y + runFloat(at + 9u + k) * u.z;
	}
	const float major = runFloat(at + 12u);
	const float minor = runFloat(at + 13u);
	const float q     = dot(v, v) + major * major - minor * minor;
	const float m     = 8.0 * major * major;
	const vec3 dv     = vec3(4.0 * q * v.x - m * v.x, 4.0 * q * v.y - m * v.y, 4.0 * q * v.z);
	const float side  = minor < 0.0 ? -1.0 : 1.0;
	vec3 g;
	for (uint j = 0u; j < 3u; ++j) {
		g[j] = side * (dv.x * runFloat(at + 3u + 3u * j) + dv.y * runFloat(at + 4u + 3u * j) + dv.z * runFloat(at + 5u + 3u * j));
	}
	return g;
}

/**
 * Return a patch face's gradient at a point of its cell, worked out
 * from its terms.
 *
 * @param at The face's first word.
 * @param u The point, in the cell's unit coordinates.
 */
vec3 patchGradient(uint at, vec3 u) {
	const float weightStep = abs(runFloat(at));
	const bool bent        = (runWords[at] >> 31) != 0u;
	float c[8];
	for (uint k = 0u; k < 8u; ++k) {
		c[k] = patchWeight(at, k, weightStep);
	}
	vec3 g = vec3(c[1] + c[3] * u.y + c[5] * u.z + c[7] * u.y * u.z, c[2] + c[3] * u.x + c[6] * u.z + c[7] * u.x * u.z, c[4] + c[5] * u.x + c[6] * u.y + c[7] * u.x * u.y);
	if (!bent) {
		return g;
	}
	const Bilinear a = bentWeights(at, 8u, weightStep);
	const Bilinear b = bentWeights(at, 12u, weightStep);
	const Bilinear e = bentWeights(at, 16u, weightStep);
	const float A    = a.w0 + a.w1 * u.y + a.w2 * u.z + a.w3 * u.y * u.z;
	const float B    = b.w0 + b.w1 * u.x + b.w2 * u.z + b.w3 * u.x * u.z;
	const float C    = e.w0 + e.w1 * u.x + e.w2 * u.y + e.w3 * u.x * u.y;
	g.x += 2.0 * u.x * A + u.y * u.y * (b.w1 + b.w3 * u.z) + u.z * u.z * (e.w1 + e.w3 * u.y);
	g.y += 2.0 * u.y * B + u.x * u.x * (a.w1 + a.w3 * u.z) + u.z * u.z * (e.w2 + e.w3 * u.x);
	g.z += 2.0 * u.z * C + u.x * u.x * (a.w2 + a.w3 * u.y) + u.y * u.y * (b.w2 + b.w3 * u.x);
	return g;
}

/**
 * Return a face's gradient at a point of its cell, in the cell's unit
 * coordinates (`facedGradient()`).
 *
 * @param kind The face's kind.
 * @param at The face's first word.
 * @param u The point, in the cell's unit coordinates.
 */
vec3 faceGradient(uint kind, uint at, vec3 u) {
	if (kind == planeFace) {
		return vec3(runFloat(at), runFloat(at + 1u), runFloat(at + 2u));
	}
	if (kind == quadricFace) {
		return quadricGradient(at, u);
	}
	if (kind == ringFace) {
		return ringGradient(at, u);
	}
	return patchGradient(at, u);
}

/**
 * Return the object slot a program reference names: its own index, or
 * its cut's; only the reference's source byte is read, not the padding
 * the CPU leaves unset.
 *
 * @param reference The reference's index.
 */
uint slotOfReference(uint reference) {
	const uvec2 r = referenceWords[min(reference, treeFrame.limits.w - 1u)];
	return (r.y & 0xFFu) == 0u ? r.x : cutWords[min(r.x, treeFrame.more.x - 1u)].x;
}

/**
 * The first tile leaf's index: a leaf below it is the scene's own.
 */
const uint tileLeafBase = 0x80000000u;

/**
 * Return a leaf's word: a scene leaf's, or a tile leaf's
 * (`tileLeafBase` and up).
 *
 * @param leaf The leaf.
 */
uint wordOfLeaf(uint leaf) {
	if (leaf < tileLeafBase) {
		return sceneLeafWords[min(leaf, treeFrame.more.z - 1u)];
	}
	const uint tile = leaf - tileLeafBase;
	return tile < treeFrame.more.w ? tileLeafWords[tile] : 0u;
}

/**
 * Return the placement a leaf's word names, or `noPlacement`.
 *
 * @param word The leaf's word.
 */
uint placementOfWord(uint word) {
	return (word & placedLeaf) != 0u ? min(word & ~placedLeaf, uint(placements.length()) - 1u) : noPlacement;
}

/**
 * Return the material a leaf's word names.
 *
 * @param word The leaf's word.
 */
uint materialOfWord(uint word) {
	return (word & placedLeaf) != 0u ? placements[placementOfWord(word)].material.x : word;
}

/**
 * Who paints a face: a program of a cell's list and, where its word is
 * exact, how far its leaf stands from the object's least leaf.
 */
struct Painter {
	/**
	 * The program's place in the list.
	 */
	uint program;
	/**
	 * The leaf's offset from the object's least leaf.
	 */
	uint offset;
	/**
	 * Whether the offset is exact; else the object's last leaf is worn.
	 */
	bool exact;
};

/**
 * Return the word of the leaf a painter of a list gives.
 *
 * @param list The list's index.
 * @param painter The painter.
 */
uint listWord(uint list, Painter painter) {
	const uvec2 l   = listWords[min(list, treeFrame.limits.z - 1u)];
	const uint slot = min(slotOfReference(l.x + min(painter.program, l.y - 1u)), treeFrame.more.y - 1u);
	const uint leaf = painter.exact ? slotWords[slot * 8u + 3u] + painter.offset : slotLastLeaf[slot];
	return wordOfLeaf(leaf);
}

/**
 * What `wordSplit()` gives where a word holds no split of the face.
 */
const uint noSplit = 16u;

/**
 * Return a face's split in a split word at a hit: the place of the
 * split's word, plus 8 where the split's other face is negative there
 * (the hit wears that word, else the face's other word), and `noSplit`
 * where the word holds no split of the face. A split word has no faces in
 * its low byte; each of its two splits is 10 bits from bit 8: the face,
 * the other face, the word's place and a set bit.
 *
 * @param word The split word.
 * @param face The face.
 * @param bits The faces' signs at the hit.
 */
uint wordSplit(uint word, uint face, uint bits) {
	for (uint j = 0u; j < 2u; ++j) {
		const uint split = (word >> (8u + 10u * j)) & 0x3FFu;
		if ((split >> 9) != 0u && (split & 7u) == face) {
			return ((split >> 6) & 7u) | (((bits >> ((split >> 3) & 7u)) & 1u) << 3);
		}
	}
	return noSplit;
}

/**
 * Return the word of the leaf whose paint a face of a surface leaf
 * wears: `build/faced_hits`' words where the run has them, else the list's
 * first program's object's last leaf. A face with a split (its split
 * word comes last) wears the word its split names where the other face
 * is negative, and its other word elsewhere.
 *
 * @param surface The leaf's index.
 * @param run The run's first word.
 * @param face The face.
 * @param bits The faces' signs at the hit.
 */
uint surfaceWord(uint surface, uint run, uint face, uint bits) {
	const uint header    = runWords[run];
	const uint passWords = passWordCount(header);
	const uint list      = surfaceWords[surface * 3u + 1u];
	Painter painter      = Painter(0u, 0u, false);
	if (passWords > 0u) {
		const uint at    = firstPassWord(run, header);
		const uint owner = (runWords[at] >> (4u * face)) & 0xFu;
		painter.program  = owner != 0xFu ? owner : 0u;
		uint chosen      = 0u;
		uint other       = 0u;
		for (uint k = 1u; k < passWords; ++k) {
			const uint word  = runWords[at + k];
			const uint split = (word & 0xFFu) == 0u ? wordSplit(word, face, bits) : noSplit;
			const bool named = (((word & 0xFFu) >> face) & 1u) != 0u;
			other            = named ? chosen : other;
			chosen           = named ? k : chosen;
			chosen           = split != noSplit && ((split & 7u) == chosen) != ((split & 8u) != 0u) ? other : chosen;
			chosen           = split != noSplit && (split & 8u) != 0u ? split & 7u : chosen;
		}
		const uint paint = runWords[at + max(chosen, 1u)] >> 8;
		painter.offset   = chosen != 0u ? paint & 0xFFFFu : 0u;
		painter.program  = chosen != 0u ? (paint >> 16) & 0x7Fu : painter.program;
		painter.exact    = chosen != 0u;
	}
	return listWord(list, painter);
}

uint surfaceMaterial(uint surface, uint run, uint face, uint bits) {
	return materialOfWord(surfaceWord(surface, run, face, bits));
}

/**
 * A solid leaf's side paint where it has none (`SolidLeaf::sides`).
 */
const uint noSidePaint = 0xFFFFFFFFu;

/**
 * Return the word of the leaf whose paint a filled leaf's side wears:
 * its side paint (SolidLeaf::sides) where one covers the side, else the
 * first paint, else the list's first program's least leaf.
 *
 * @param solid The leaf's index.
 * @param normal The entered side's normal.
 */
uint solidSideWord(uint solid, vec3 normal) {
	const uint list  = solidWords[solid * 3u];
	const uint axis  = abs(normal.x) > 0.5 ? 0u : (abs(normal.y) > 0.5 ? 1u : 2u);
	const uint upper = normal[axis] > 0.0 ? 1u : 0u;
	const uint bit   = 1u << (24u + 2u * axis + upper);
	const uint first = solidWords[solid * 3u + 1u];
	const uint other = solidWords[solid * 3u + 2u];
	const uint word  = (other & bit) != 0u && other != noSidePaint ? other : first;
	if (word == noSidePaint) {
		return listWord(list, Painter(0u, 0u, true));
	}
	return listWord(list, Painter((word >> 16) & 0x7Fu, word & 0xFFFFu, true));
}

/**
 * The material of a solid leaf's hit before the walk reads it.
 */
const uint solidMaterial = 0xFFFFFFFDu;

/**
 * A ray to walk through the tree.
 */
struct TreeRay {
	/**
	 * Where it starts, from the eye: its origin is the eye's place plus
	 * this, so every cell's corner is an exact integer difference from
	 * the eye before it turns to floats.
	 */
	vec3 start;
	/**
	 * Its direction, unit.
	 */
	vec3 direction;
	/**
	 * Where it ends.
	 */
	float far;
	/**
	 * Whether it walks and asks as a sharp ray all the way.
	 */
	bool sharp;
	/**
	 * Whether it only asks whether it is blocked: no normal or material
	 * is worked out, and it stops at a stand-in, its hit's t negative
	 * (`unknownHit()`): -1 less the t it entered, below 0 also where it
	 * started inside.
	 */
	bool shadow;
	/**
	 * Up to which t it walks and asks as a sharp ray where it is not
	 * one; beyond, as a loose one.
	 */
	float sharpUntil;
	/**
	 * `noWithin`, or the glass it travels in: filled cells are passed.
	 */
	uint within;
};

/**
 * Return a ray that walks and asks as a sharp one to no end and works
 * out its hit's normal and material: a camera ray, or a mirrored or
 * refracted one.
 *
 * @param line Where it starts, from the eye, and its direction, unit.
 * @param within `noWithin`, or the glass it travels in.
 */
TreeRay sharpRay(RayLine line, uint within) {
	return TreeRay(line.start, line.direction, noEnd, true, false, 0.0, within);
}

/**
 * Return a shadow ray from outside every body: it only asks whether it
 * is blocked.
 *
 * @param line Where it starts, from the eye, and its direction, unit.
 * @param far Where it ends.
 * @param sharpUntil Up to which t it walks and asks as a sharp ray.
 */
TreeRay shadowRay(RayLine line, float far, float sharpUntil) {
	return TreeRay(line.start, line.direction, far, false, true, sharpUntil, noWithin);
}

/**
 * What a ray met in the tree.
 */
struct TreeHit {
	/**
	 * Whether it hit.
	 */
	bool hit;
	/**
	 * Where.
	 */
	float t;
	/**
	 * The normal, unit, facing the ray.
	 */
	vec3 normal;
	/**
	 * The material, or `standInMaterial`, `passedMaterial`.
	 */
	uint material;
	/**
	 * The placement its pattern is read through, or `noPlacement`.
	 */
	uint placement;
	/**
	 * The cells it walked.
	 */
	uint steps;
	/**
	 * How far the leaf's surface may stray (SurfaceLeaf::loosened): a
	 * ray leaving it starts twice that off.
	 */
	float loosened;
};

/**
 * What the walk needs of the face it landed on, worked out once the
 * walk is done and its registers are free.
 */
struct Face {
	/**
	 * Whether a face was landed on.
	 */
	bool landed;
	/**
	 * The leaf's index (or the solid leaf's for a filled hit).
	 */
	uint payload;
	/**
	 * The leaf's run's first word.
	 */
	uint run;
	/**
	 * The face.
	 */
	uint index;
	/**
	 * The face's first word.
	 */
	uint word;
	/**
	 * The hit in the cell's unit coordinates.
	 */
	vec3 unit;
	/**
	 * The faces' signs at the hit, bit k set where face k is negative.
	 */
	uint bits;
};

/**
 * Return whether a shadow ray stopped at a node not built yet rather
 * than at a surface: what lies there is not known.
 *
 * @param hit The shadow ray's hit.
 */
bool unknownHit(TreeHit hit) {
	return hit.hit && hit.t < 0.0;
}

/**
 * Return a hit with its normal, material and placement worked out from
 * the face it landed on.
 *
 * @param result The hit so far.
 * @param face The face.
 * @param direction The ray's direction.
 */
TreeHit facedHit(TreeHit result, Face face, vec3 direction) {
	const uint header = runWords[face.run];
	vec3 g            = faceGradient(faceKind(header, face.index), face.word, face.unit);
	g                 = dot(g, g) > 0.0 ? normalize(g) : -direction;
	result.normal     = dot(g, direction) > 0.0 ? -g : g;
	const uint word   = surfaceWord(face.payload, face.run, face.index, face.bits);
	result.material   = materialOfWord(word);
	result.placement  = placementOfWord(word);
	result.loosened   = uintBitsToFloat((surfaceWords[face.payload * 3u + 2u] & 0xFFFFu) << 16);
	return result;
}

/**
 * Return the axis of the side a ray enters a cell by: the one whose
 * near side it crosses last.
 *
 * @param nearT Where the ray crosses each axis's near side.
 */
uint enteredAxis(vec3 nearT) {
	if (nearT.x >= nearT.y && nearT.x >= nearT.z) {
		return 0u;
	}
	return nearT.y >= nearT.z ? 1u : 2u;
}

/**
 * Return the normal of the side a ray enters a cell by, from its axis.
 *
 * @param axis The axis (`enteredAxis()`).
 * @param direction The ray's direction.
 */
vec3 axisSide(uint axis, vec3 direction) {
	vec3 n  = vec3(0.0);
	n[axis] = -sign(direction[axis]);
	return n;
}

/**
 * Return the stretch of a ray that lies in the region, from its origin
 * on to its end.
 *
 * @param origin The ray's origin, in places from the eye's place.
 * @param direction The ray's direction, unit.
 * @param far Where the ray ends.
 */
Window regionSpan(vec3 origin, vec3 direction, float far) {
	const float unit      = treeFrame.eyeFraction.w;
	const vec3 inverse    = 1.0 / direction;
	const vec3 regionLow  = (vec3(-treeFrame.eyePlace.xyz) - origin) * unit;
	const vec3 regionHigh = (vec3((1 << gridLevels) - treeFrame.eyePlace.xyz) - origin) * unit;
	const vec3 t0         = regionLow * inverse;
	const vec3 t1         = regionHigh * inverse;
	const float tIn       = max(max(max(min(t0.x, t1.x), min(t0.y, t1.y)), min(t0.z, t1.z)), 0.0);
	return Window(tIn, min(min(min(max(t0.x, t1.x), max(t0.y, t1.y)), max(t0.z, t1.z)), far));
}

/**
 * Return the place on the grid that holds a point, held within the
 * grid.
 *
 * @param at The point, in places from the eye's place.
 */
ivec3 gridPlace(vec3 at) {
	return clamp(treeFrame.eyePlace.xyz + ivec3(floor(at)), ivec3(0), ivec3((1 << gridLevels) - 1));
}

/**
 * Return the bits in which two places differ, every axis's or'ed.
 *
 * @param from The one place.
 * @param to The other.
 */
int changedBits(ivec3 from, ivec3 to) {
	const ivec3 difference = to ^ from;
	return difference.x | difference.y | difference.z;
}

/**
 * Return what a ray meets in the tree, walking it cell by cell from
 * the region's entry: lanes that reach a surface leaf wait for the
 * others, so a wave solves its leaves together (Aila and Laine's
 * while-while), rather than walking and solving in turns. A node not
 * built yet is asked for and passed; empty cells over the tops skip
 * the air above. The loops carry only what the walk needs next (the
 * hit is made up after them), and what they call leaves its loops by
 * a break rather than a return: a value that rides a loop holds a
 * register through the whole walk, and the registers bound how many
 * waves a SIMD runs.
 *
 * @param ray The ray.
 */
TreeHit walkedTree(TreeRay ray) {
	const vec3 start     = ray.start;
	const vec3 direction = ray.direction;
	const bool shadow    = ray.shadow;
	TreeHit result       = TreeHit(false, ray.far, vec3(0.0, 0.0, 1.0), 0u, noPlacement, 0u, 0.0);
	const float unit     = treeFrame.eyeFraction.w;
	const vec3 origin    = treeFrame.eyeFraction.xyz + start / unit;
	const int top        = 1 << gridLevels;
	const Window region  = regionSpan(origin, direction, ray.far);
	float tIn            = region.lower;
	const float tOut     = region.upper;
	if (!(tIn < tOut)) {
		return result;
	}
	const RayLine line = RayLine(start, direction);
	tIn                = skippedAir(line, Window(tIn, tOut));
	if (!(tIn < tOut)) {
		return result;
	}
	const vec3 entry = origin + direction * (tIn / unit);
	ivec3 place      = gridPlace(entry);
	float t          = tIn;
	const uint cap   = treeFrame.flags.y;
	int kept         = 0;
	int changed      = 0;
	uint iteration   = 0u;
	bool done        = false;
	bool passed      = false;
	bool filled      = false;
	uint leafPayload = 0u;
	uint leafSide    = 3u;
	Face face        = Face(false, 0u, 0u, 0u, 0u, vec3(0.0), 0u);
	vec3 enteredAt   = vec3(0.0);
	while (!done) {
		bool leaf     = false;
		float leafIn  = 0.0;
		float leafOut = 0.0;
		Leg leafLeg   = Leg(vec3(0.0), vec3(0.0), -rootSlack);
		leafPayload   = 0u;
		leafSide      = 3u;
		while (!done && !leaf) {
			if (iteration >= cap) {
				done = true;
				break;
			}
			iteration += 1u;
			const Locating locating = Locating(place, changed, ray.sharp || t < ray.sharpUntil, t);
			const Located cell      = located(locating, kept);
			const int shift         = gridLevels - cell.level;
			const ivec3 lowPlace    = cell.cell << shift;
			const float size        = float(1 << shift) * unit;
			const vec3 low          = (vec3(lowPlace - treeFrame.eyePlace.xyz) - origin) * unit;
			const vec3 ahead        = step(vec3(0.0), direction);
			vec3 nearT              = (low + (1.0 - ahead) * size) / direction;
			vec3 farT               = (low + ahead * size) / direction;
			nearT                   = mix(vec3(-noEnd), nearT, notEqual(direction, vec3(0.0)));
			farT                    = mix(vec3(noEnd), farT, notEqual(direction, vec3(0.0)));
			const float cellIn      = max(max(max(nearT.x, nearT.y), nearT.z), t);
			const float cellOut     = min(min(farT.x, farT.y), farT.z);
			const bool standIn      = cell.kind == kindStandIn;
			if (cell.kind == kindSurface && cellIn < cellOut) {
				leaf        = true;
				leafPayload = cell.payload;
				leafIn      = cellIn;
				leafOut     = cellOut;
				leafLeg     = Leg((direction * cellIn - low) / size, direction * ((cellOut - cellIn) / size), cellIn > 0.0 ? -rootSlack : 0.0);
				leafSide    = max(max(nearT.x, nearT.y), nearT.z) >= t ? enteredAxis(nearT) : 3u;
			}
			passed = passed || (!leaf && standIn && !shadow);
			if (!leaf && (cell.kind == kindFilled || (shadow && standIn)) && ray.within == noWithin) {
				filled      = true;
				t           = standIn ? -1.0 - cellIn : cellIn;
				leafPayload = cell.payload;
				leafSide    = enteredAxis(nearT);
				done        = true;
				break;
			}
			if (cellOut >= tOut) {
				done = !leaf;
				if (leaf) {
					t = tOut;
				}
				break;
			}
			if (cell.kind == kindEmpty) {
				const float skipped = skippedAir(line, Window(cellOut, tOut));
				if (skipped >= tOut) {
					done = true;
					break;
				}
				if (skipped > cellOut * (1.0 + 1e-5)) {
					t                     = skipped;
					const vec3 at         = origin + direction * (skipped / unit);
					const ivec3 skippedTo = gridPlace(at);
					changed               = changedBits(place, skippedTo);
					place                 = skippedTo;
					continue;
				}
			}
			t                = cellOut;
			const vec3 leave = origin + direction * (cellOut / unit);
			ivec3 next       = treeFrame.eyePlace.xyz + ivec3(floor(leave));
			next             = clamp(next, lowPlace, lowPlace + ivec3((1 << shift) - 1));
			const bool xExit = farT.x <= farT.y && farT.x <= farT.z;
			const bool yExit = !xExit && farT.y <= farT.z;
			const bool zExit = !xExit && !yExit;
			next.x           = xExit ? (direction.x >= 0.0 ? lowPlace.x + (1 << shift) : lowPlace.x - 1) : next.x;
			next.y           = yExit ? (direction.y >= 0.0 ? lowPlace.y + (1 << shift) : lowPlace.y - 1) : next.y;
			next.z           = zExit ? (direction.z >= 0.0 ? lowPlace.z + (1 << shift) : lowPlace.z - 1) : next.z;
			if (any(lessThan(next, ivec3(0))) || any(greaterThanEqual(next, ivec3(top)))) {
				done = !leaf;
				t    = tOut;
				break;
			}
			changed = changedBits(place, next);
			place   = next;
		}
		if (!leaf) {
			break;
		}
		const uint run        = surfaceWords[leafPayload * 3u];
		const Landing landing = landedLeaf(LeafCrossing(run, leafPayload, ray.within), leafLeg);
		if (landing.found) {
			result.hit = true;
			result.t   = leafIn + landing.at * (leafOut - leafIn);
			face       = Face(true, leafPayload, run, landing.face, landing.word, leafLeg.base + landing.at * leafLeg.rate, landing.bits);
			enteredAt  = landing.entered && leafSide < 3u ? axisSide(leafSide, direction) : vec3(0.0);
			break;
		}
		if (t >= tOut) {
			break;
		}
	}
	result.steps    = iteration;
	result.material = passed ? passedMaterial : result.material;
	if (filled) {
		result.hit      = true;
		result.t        = t;
		result.normal   = axisSide(leafSide, direction);
		result.material = solidMaterial;
		face.payload    = leafPayload;
	}
	if (!shadow && result.hit && result.material == solidMaterial) {
		const uint word  = solidSideWord(min(face.payload, treeFrame.limits.y - 1u), result.normal);
		result.material  = materialOfWord(word);
		result.placement = placementOfWord(word);
	}
	if (face.landed && !shadow) {
		result        = facedHit(result, face, direction);
		result.normal = dot(enteredAt, enteredAt) > 0.0 ? enteredAt : result.normal;
	}
	result.material = passed && result.hit ? standInMaterial : result.material;
	return result;
}
