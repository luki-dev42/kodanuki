#include "viewer/leaves.h"

#include "check.h"
#include "core/options.h"

#include <cstdint>
#include <vector>

namespace kodanuki {

static void checkLeafWords() {
	const SceneFile file = sceneOrExit(writeScene("placed_patterns", R"(
		surface sphere(r) {
			return length(p) - r;
		}

		surface stripes(k) {
			return 0.5 + 0.5 * sin(p.z * k);
		}

		paint(matte(ramp(stripes(4), [0, 0, 0], [1, 1, 1]))) at([1, 2, 3]) sphere(1);
		paint(matte(world(ramp(stripes(4), [0, 0, 0], [1, 1, 1])))) sphere(1);
		paint(matte([0.5, 0.5, 0.5])) sphere(1);
	)"));

	const viewer::Leaves leaves                    = viewer::emptyLeaves(file.scene, file.looks);
	const std::vector<std::uint32_t> words         = viewer::sceneLeafWords(file.scene, leaves);
	const std::vector<viewer::PlacementRecord> all = viewer::scenePlacements(file.scene);
	check(leaves.tilePlacements.empty() && leaves.freePlacements.empty(), "a scene without tiles keeps no room for the tile leaves' placements");
	check(words.size() == 3 && all.size() == 3, "a word and a placement each scene leaf");
	int placed = 0;
	for (std::size_t k = 0; k < words.size() && k < all.size(); ++k) {
		const std::uint32_t material = file.scene.leaves[k].material;
		const bool own               = leaves.ownSpace[material];
		check(words[k] == (own ? (viewer::placedLeaf | std::uint32_t(k)) : material), "a leaf read in its own space names its placement, the others their material");
		check(all[k].material[0] == material, "a placement holds its leaf's material");
		placed += own ? 1 : 0;
		if (own) {
			check(all[k].x[3] == 1 && all[k].y[3] == 2 && all[k].z[3] == 3, "a placement holds the leaf's origin in the rows' w");
			check(all[k].x[0] == 1 && all[k].y[1] == 1 && all[k].z[2] == 1 && all[k].x[1] == 0, "a placement holds the leaf's linear part by rows");
		}
	}
	check(placed == 1, "only the pattern not read in the world is read in its leaf's own space");
}

void checkLeaves() {
	checkLeafWords();
}

}
