#pragma once

#include "plugins/geometry/tree/classify.h"
#include "plugins/geometry/tree/tree.h"

#include <array>
#include <cstdint>
#include <vector>

namespace kodanuki {

/**
 * Whether the build writes faced hits: false when the build leaves
 * this plugin out (CMake's `-DOFF`), and every hit then evaluates its
 * leaf's programs. Read once at start.
 */
extern const bool facedHitsBuilt;

/**
 * What the faced hits know of one face of a run.
 */
struct FacedFace {
	/**
	 * Whether the face is the field's own surface (a plane, a quadric of
	 * the square-root rule, a true quadric, a ring) and paints one scene
	 * leaf, so its gradient is the hit's normal.
	 */
	bool exact;
	/**
	 * The scene leaf a hit on an exact face paints, as how far it stands
	 * from the least leaf of the painter's object (slotLeastLeaf()).
	 */
	std::uint32_t leaf;
	/**
	 * The program of the leaf's list whose object the leaf is of, as its
	 * index in the list.
	 */
	std::uint32_t painter;
	/**
	 * The program of the leaf's list the face comes from alone, as its
	 * index in the list, or 0xF where no one program gives it.
	 */
	std::uint32_t owner;
};

/**
 * Return the words the faced hits write after a run's table: a word of
 * owners (four bits a face), then up to three words of exact faces (an
 * 8-bit mask, then the scene leaf they paint in 24 bits: the first
 * program of the cell's list that names the leaf, 7 bits (the top bit
 * marks paint only), and how far the leaf stands from its object's
 * least leaf, 16 bits, so that the leaf follows the object when the
 * scene lists it elsewhere). A face whose leaf does not fit is left to
 * the field. The leaf of a face is read by the field's own source rule
 * at points of the face that lie on the cell's surface; faces whose
 * leaf is not one (pieces of several leaves on one side, merged faces,
 * duplicated surfaces, ties that are not hidden contact) are left to
 * the field. Where the run carries the paint a reader that evaluates
 * no program needs (RunQuery::paintWords, off for the renderer), up to
 * three words of paint only follow, alike with the top bit set, for a
 * face that is not exact or an exact face left to the field: the
 * cell's one leaf, else the leaf most of 27 points projected onto the
 * face read where they lie on the cell's surface; else the
 * leaf of the programs whose own surface the points are on; else the
 * leaf the field reads within 5% of the cell's width. Of a face one
 * program gives alone, only that program is read in the last two. It is written
 * where it is not the last leaf of the face's owner object (of the
 * list's first program where no one program gives the face), which a
 * reader that evaluates no program (the GPU viewer) wears otherwise.
 * Where the points on the cell's surface read two leaves, one on each
 * side of another face, the face gets a paint word for each instead,
 * and a split word (no faces in its low byte; up to two splits of 10
 * bits from bit 8: the face, the other face, the place of the word
 * worn where the other face is negative, and a set bit) tells which a
 * hit wears; it is left out where the run has seven pass words
 * already. facedFace() passes paint-only and split words by, so the CPU
 * reads such a face's leaf from the field. Nothing is written where
 * nothing is known.
 *
 * @param query The run's faces, its cell and the cell's cut programs.
 */
std::vector<std::uint32_t> facedWords(const RunQuery& query);

/**
 * Return what a filled cell's sides wear for a reader that evaluates no
 * program (SolidLeaf::sides). Each side reads the field's own source
 * rule at 9 points of it, those within 5% of the cell's width of the
 * surface (none where the side's centre reads deeper than 0.76 of the
 * cell's width, which no point of the side can then be); its paint is
 * the leaf most of them read. Two of the paints
 * are kept, the one most sides wear first, each with the mask of its
 * sides; a side with no reading, or with a paint left out, has none.
 * None where the build leaves this plugin out or the cell carries no
 * paint words (RunQuery::paintWords).
 *
 * @param query The cell and its cut programs; its faces are not read.
 */
std::array<std::uint32_t, 2> solidSides(const RunQuery& query);

/**
 * Return the faced words of a run whose faces are folded to those kept:
 * masks and split faces renumbered, a word left with no face cleared,
 * and a split whose face or other face is gone dropped.
 *
 * @param words The run's faced words.
 * @param count How many there are.
 * @param kept The faces kept, face j's bit 1 << j.
 */
std::vector<std::uint32_t> foldedFacedWords(const std::uint32_t* words, std::uint32_t count, std::uint32_t kept);

/**
 * Read what the faced words of a run say of one face.
 *
 * @param run The run, from its header word.
 * @param face The face.
 */
FacedFace facedFace(const std::uint32_t* run, std::uint32_t face);

/**
 * Return whether a ray that crosses a face of a run at a sign pattern
 * passes into or out of the solid of the program the face comes from,
 * as the GPU viewer reads it for a ray inside a glass (`ownerBorder()`,
 * tree.glsl): the table read with the faces of the other programs at
 * a pattern it has outside, where every program is outside. A plane of
 * a box that runs on through a ball beside it is no border inside the
 * ball, though the ball's table stays inside across it and the plane
 * wears the box's paint. True where the face's owner is not known.
 *
 * @param run The run, from its header word.
 * @param face The face.
 * @param bits The faces' signs on either side of the crossing.
 */
bool facedBorder(const std::uint32_t* run, std::uint32_t face, std::uint32_t bits);

/**
 * Return a plane's, quadric's or ring's gradient at a point in the leaf's
 * unit coordinates.
 *
 * @param run The run, from its header word.
 * @param face The face.
 * @param unit The point.
 */
std::array<float, 3> facedGradient(const std::uint32_t* run, std::uint32_t face, const float* unit);

}
