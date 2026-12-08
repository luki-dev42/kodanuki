#include "viewer/upload.h"
#include "math/vector.h"
#include "plugins/geometry/tree/lazy.h"
#include "viewer/link.h"
#include "viewer/places.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace kodanuki::viewer {

static_assert(sizeof(PackedNode) == 32, "the GPU reads a node as two uvec4");
static_assert(sizeof(SurfaceLeaf) == 12, "the GPU reads a surface leaf as three words");
static_assert(sizeof(SolidLeaf) == 12, "the GPU reads a solid leaf as three words");
static_assert(sizeof(ProgramList) == 8, "the GPU reads a program list as a uvec2");
static_assert(sizeof(ProgramReference) == 8, "the GPU reads a program reference as a uvec2");
static_assert(sizeof(ProgramCut) == 16, "the GPU reads a program cut as a uvec4");
static_assert(sizeof(ObjectSlot) == 32, "the GPU reads an object slot as eight words");
static_assert(sizeof(LampRecord) == 64, "the GPU reads a lamp as four vec4");
static_assert(sizeof(PlacementRecord) == 64, "the GPU reads a placement as four vec4");

constexpr std::uint32_t askCapacity  = 1u << 16;
constexpr std::uint32_t askHeader    = 8;
constexpr std::uint32_t stepCap      = 2048;
constexpr std::size_t tileCapacity   = std::size_t(1) << 22;
constexpr std::size_t topsWords      = std::size_t(1024) * 1024 * 4 / 3 + 16;
constexpr VkBufferUsageFlags storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;

struct HostSpan {
	const void* data;
	std::size_t bytes;
};

struct PageSpan {
	std::uintptr_t base;
	std::uintptr_t end;
};

static PageSpan pagesOf(const Device& device, const HostSpan& span) {
	const std::uintptr_t first = reinterpret_cast<std::uintptr_t>(span.data);
	const std::uintptr_t align = std::uintptr_t(std::max<VkDeviceSize>(device.importAlignment, 1));
	return PageSpan {
		.base = first / align * align,
		.end  = (first + span.bytes + align - 1) / align * align,
	};
}

static VkBuffer createdImportBuffer(const Device& device, VkDeviceSize size) {
	const VkExternalMemoryBufferCreateInfo external = {
		.sType       = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
		.pNext       = nullptr,
		.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT,
	};
	const VkBufferCreateInfo info = {
		.sType                 = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
		.pNext                 = &external,
		.flags                 = 0,
		.size                  = size,
		.usage                 = storage,
		.sharingMode           = VK_SHARING_MODE_EXCLUSIVE,
		.queueFamilyIndexCount = 0,
		.pQueueFamilyIndices   = nullptr,
	};
	VkBuffer buffer = VK_NULL_HANDLE;
	checkedVulkan(vkCreateBuffer(device.logical, &info, nullptr, &buffer), "vkCreateBuffer");
	return buffer;
}

static std::uint32_t hostMemoryTypes(const Device& device, std::uintptr_t base) {
	const auto properties                  = reinterpret_cast<PFN_vkGetMemoryHostPointerPropertiesEXT>(vkGetDeviceProcAddr(device.logical, "vkGetMemoryHostPointerPropertiesEXT"));
	VkMemoryHostPointerPropertiesEXT types = {
		.sType          = VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT,
		.pNext          = nullptr,
		.memoryTypeBits = 0,
	};
	checkedVulkan(properties(device.logical, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, reinterpret_cast<void*>(base), &types), "vkGetMemoryHostPointerPropertiesEXT");
	return types.memoryTypeBits;
}

static VkDeviceMemory importedMemory(const Device& device, VkBuffer buffer, const PageSpan& pages) {
	VkMemoryRequirements needs;
	vkGetBufferMemoryRequirements(device.logical, buffer, &needs);
	const std::uint32_t allowed = needs.memoryTypeBits & hostMemoryTypes(device, pages.base);
	if (allowed == 0) {
		std::fprintf(stderr, "kodanuki_view: the GPU has no memory type that maps the tree's arrays\n");
		std::exit(1);
	}
	const VkImportMemoryHostPointerInfoEXT import = {
		.sType        = VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT,
		.pNext        = nullptr,
		.handleType   = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT,
		.pHostPointer = reinterpret_cast<void*>(pages.base),
	};
	const VkMemoryAllocateInfo info = {
		.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.pNext           = &import,
		.allocationSize  = pages.end - pages.base,
		.memoryTypeIndex = std::uint32_t(__builtin_ctz(allowed)),
	};
	VkDeviceMemory memory = VK_NULL_HANDLE;
	checkedVulkan(vkAllocateMemory(device.logical, &info, nullptr, &memory), "vkAllocateMemory (a tree array)");
	return memory;
}

static ImportedArray importedArray(const Device& device, const HostSpan& span) {
	const PageSpan pages        = pagesOf(device, span);
	const VkBuffer buffer       = createdImportBuffer(device, pages.end - pages.base);
	const VkDeviceMemory memory = importedMemory(device, buffer, pages);
	checkedVulkan(vkBindBufferMemory(device.logical, buffer, memory, 0), "vkBindBufferMemory");
	return ImportedArray {
		.buffer = buffer,
		.memory = memory,
		.offset = reinterpret_cast<std::uintptr_t>(span.data) - pages.base,
		.range  = span.bytes,
	};
}

template <typename T>
HostSpan reservedOf(const std::vector<T>& held) {
	return HostSpan {
		.data  = held.data(),
		.bytes = held.capacity() * sizeof(T),
	};
}

static TreeArrays importedArrays(const Device& device, const Tree& tree) {
	return TreeArrays {
		.nodes      = importedArray(device, reservedOf(tree.nodes)),
		.surfaces   = importedArray(device, reservedOf(tree.surfaces)),
		.solids     = importedArray(device, reservedOf(tree.solids)),
		.runs       = importedArray(device, reservedOf(tree.runs)),
		.lists      = importedArray(device, reservedOf(tree.lists)),
		.references = importedArray(device, reservedOf(tree.references)),
		.cuts       = importedArray(device, reservedOf(tree.cuts)),
		.slots      = importedArray(device, reservedOf(tree.growth->slots)),
	};
}

static std::vector<ImportedArray> eachArray(const TreeArrays& arrays) {
	return { arrays.nodes, arrays.surfaces, arrays.solids, arrays.runs, arrays.lists, arrays.references, arrays.cuts, arrays.slots };
}

static void destroyArrays(const Device& device, const TreeArrays& arrays) {
	for (const ImportedArray& array : eachArray(arrays)) {
		vkDestroyBuffer(device.logical, array.buffer, nullptr);
		vkFreeMemory(device.logical, array.memory, nullptr);
	}
}

static void printImported(const TreeArrays& arrays) {
	VkDeviceSize bytes = 0;
	for (const ImportedArray& array : eachArray(arrays)) {
		bytes += array.range;
	}
	std::printf("link: the GPU maps %.0f MB of the tree's arrays\n", double(bytes) / 1048576.0);
}

static Buffer zeroedHostBuffer(const Device& device, VkDeviceSize bytes, VkBufferUsageFlags usage) {
	const Buffer buffer = createdHostBuffer(device, bytes, usage);
	std::memset(buffer.mapped, 0, bytes);
	return buffer;
}

static Buffer sceneLeavesBuffer(const Device& device, const std::vector<std::uint32_t>& words) {
	const Buffer buffer = zeroedHostBuffer(device, std::max<std::size_t>(words.size(), 1) * 4, storage);
	std::memcpy(buffer.mapped, words.data(), words.size() * 4);
	return buffer;
}

static std::size_t placementCount(const Scene& scene, const Leaves& leaves) {
	return std::max<std::size_t>(leaves.tilePlacements.size() + scene.leaves.size(), 1);
}

static void writeScenePlacements(const Buffer& buffer, const Scene& scene, const Leaves& leaves) {
	const std::vector<PlacementRecord> placements = scenePlacements(scene);
	std::memcpy(static_cast<PlacementRecord*>(buffer.mapped) + leaves.tilePlacements.size(), placements.data(), placements.size() * sizeof(PlacementRecord));
}

static Buffer placementsBuffer(const Device& device, const Scene& scene, const Leaves& leaves) {
	const Buffer buffer = zeroedHostBuffer(device, placementCount(scene, leaves) * sizeof(PlacementRecord), storage);
	std::memcpy(buffer.mapped, leaves.tilePlacements.data(), leaves.tilePlacements.size() * sizeof(PlacementRecord));
	writeScenePlacements(buffer, scene, leaves);
	return buffer;
}

TreeBuffers createdTreeBuffers(const Device& device, const Tree& tree, const Scene& scene, const Leaves& leaves) {
	if (!device.hostImport) {
		std::fprintf(stderr, "kodanuki_view: the GPU cannot map host memory (VK_EXT_external_memory_host), which the tree needs\n");
		std::exit(1);
	}
	const std::vector<std::uint32_t> words = sceneLeafWords(scene, leaves);
	const std::size_t slotCapacity         = tree.growth->slots.capacity() + 1;
	const TreeBuffers buffers              = {
		.arrays         = importedArrays(device, tree),
		.sceneLeaves    = sceneLeavesBuffer(device, words),
		.tileLeaves     = zeroedHostBuffer(device, tileCapacity * 4, storage),
		.placements     = placementsBuffer(device, scene, leaves),
		.slotLast       = zeroedHostBuffer(device, slotCapacity * 4, storage),
		.tops           = zeroedHostBuffer(device, topsWords * 4, storage),
		.asks           = zeroedHostBuffer(device, (askHeader + 2 * askCapacity) * 4, storage),
		.asked          = createdDeviceBuffer(device, (tree.nodes.capacity() / 32 + 1) * 4, storage | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
		.frame          = zeroedHostBuffer(device, sizeof(FrameBlock), storage),
		.sceneLeafCount = std::max<std::size_t>(words.size(), 1),
		.tileCapacity   = tileCapacity,
		.slotCapacity   = slotCapacity,
	};
	printImported(buffers.arrays);
	return buffers;
}

void destroyTreeBuffers(const Device& device, const TreeBuffers& buffers) {
	destroyArrays(device, buffers.arrays);
	for (const Buffer& buffer : { buffers.sceneLeaves, buffers.tileLeaves, buffers.placements, buffers.slotLast, buffers.tops, buffers.asks, buffers.asked, buffers.frame }) {
		destroyBuffer(device, buffer);
	}
}

TreeBuffers remappedTree(const Device& device, const TreeBuffers& buffers, const Tree& tree) {
	destroyArrays(device, buffers.arrays);
	destroyBuffer(device, buffers.asked);
	destroyBuffer(device, buffers.slotLast);
	TreeBuffers remapped  = buffers;
	remapped.arrays       = importedArrays(device, tree);
	remapped.slotCapacity = tree.growth->slots.capacity() + 1;
	remapped.slotLast     = zeroedHostBuffer(device, remapped.slotCapacity * 4, storage);
	remapped.asked        = createdDeviceBuffer(device, (tree.nodes.capacity() / 32 + 1) * 4, storage | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
	std::memset(remapped.tileLeaves.mapped, 0, remapped.tileCapacity * 4);
	printImported(remapped.arrays);
	return remapped;
}

TreeBuffers withSceneLeaves(const Device& device, const TreeBuffers& buffers, const Scene& scene, const Leaves& leaves) {
	const std::vector<std::uint32_t> words = sceneLeafWords(scene, leaves);
	TreeBuffers written                    = buffers;
	if (buffers.sceneLeaves.size < words.size() * 4) {
		destroyBuffer(device, buffers.sceneLeaves);
		written.sceneLeaves = sceneLeavesBuffer(device, words);
	}
	std::memcpy(written.sceneLeaves.mapped, words.data(), words.size() * 4);
	written.sceneLeafCount = std::max<std::size_t>(words.size(), 1);
	if (buffers.placements.size < placementCount(scene, leaves) * sizeof(PlacementRecord)) {
		destroyBuffer(device, buffers.placements);
		written.placements = placementsBuffer(device, scene, leaves);
	}
	writeScenePlacements(written.placements, scene, leaves);
	return written;
}

static void writeWords(const Buffer& buffer, const std::vector<std::uint32_t>& words, const IndexRange& range) {
	const std::size_t end = std::min(range.end, std::min(words.size(), std::size_t(buffer.size / 4)));
	if (end > range.first) {
		std::memcpy(static_cast<std::uint32_t*>(buffer.mapped) + range.first, words.data() + range.first, (end - range.first) * 4);
	}
}

void writeTileWords(const TreeBuffers& buffers, const Leaves& leaves, const IndexRange& range) {
	const IndexRange held = {
		.first = range.first,
		.end   = std::min(range.end, buffers.tileCapacity),
	};
	writeWords(buffers.tileLeaves, leaves.tileWords, held);
	const std::size_t room = std::min<std::size_t>(leaves.tilePlacements.size(), buffers.placements.size / sizeof(PlacementRecord));
	for (std::size_t k = held.first; k < std::min(held.end, leaves.tileWords.size()); ++k) {
		const std::uint32_t placement = leaves.tileWords[k] & ~placedLeaf;
		if ((leaves.tileWords[k] & placedLeaf) != 0 && placement < room) {
			static_cast<PlacementRecord*>(buffers.placements.mapped)[placement] = leaves.tilePlacements[placement];
		}
	}
}

void writeSlotLast(const TreeBuffers& buffers, const Leaves& leaves, const IndexRange& range) {
	const IndexRange held = {
		.first = range.first,
		.end   = std::min(range.end, buffers.slotCapacity),
	};
	writeWords(buffers.slotLast, leaves.slotLast, held);
}

void writeTops(const TreeBuffers& buffers, const Tops& tops) {
	std::memcpy(buffers.tops.mapped, tops.pyramid.data(), std::min(tops.pyramid.size() * 4, std::size_t(buffers.tops.size)));
}

TreePlace treePlace(const Tree& tree) {
	return TreePlace {
		.region = tree.region,
		.root   = tree.root,
		.frame  = tree.frame,
	};
}

static SunLight noSun() {
	return SunLight {
		.direction = { 0, 0, 1 },
		.power     = { 0, 0, 0 },
		.angle     = 0,
		.disc      = 0,
	};
}

static float discRadiance(const Light& light) {
	const double half = 0.5 * double(light.angle);
	return light.kind == LightKind::Sun && half > 0 ? float(1 / (math::pi * std::sin(half) * std::sin(half))) : 0;
}

static bool isSun(const Light& light) {
	return light.kind == LightKind::Sun || light.kind == LightKind::Directional;
}

SunLight sunOf(const Lighting& lighting) {
	for (const Light& light : lighting.lights) {
		if (isSun(light)) {
			return SunLight {
				.direction = { float(light.direction.x), float(light.direction.y), float(light.direction.z) },
				.power     = { float(light.power.red), float(light.power.green), float(light.power.blue) },
				.angle     = light.kind == LightKind::Sun ? 0.5f * light.angle : 0,
				.disc      = discRadiance(light),
			};
		}
	}
	return noSun();
}

static std::uint32_t lampKind(LightKind kind) {
	switch (kind) {
		case LightKind::Point: return pointLamp;
		case LightKind::Sphere: return sphereLamp;
		case LightKind::Quad: return quadLamp;
		case LightKind::Directional:
		case LightKind::Sun:
		case LightKind::Moon: break;
	}
	return directionalLamp;
}

static LampRecord lampRecord(const Light& light) {
	const std::uint32_t kind  = lampKind(light.kind);
	const math::Vector toward = math::normalized(light.direction);
	const math::Vector along  = kind == directionalLamp ? toward : light.along;
	return LampRecord {
		.at     = { float(light.at.x), float(light.at.y), float(light.at.z), light.radius },
		.along  = { float(along.x), float(along.y), float(along.z), 0 },
		.across = { float(light.across.x), float(light.across.y), float(light.across.z), 0 },
		.power  = { float(light.power.red), float(light.power.green), float(light.power.blue), float(kind) },
	};
}

std::vector<LampRecord> lampsOf(const Lighting& lighting) {
	std::vector<LampRecord> lamps;
	bool sunTaken = false;
	for (const Light& light : lighting.lights) {
		if (!sunTaken && isSun(light)) {
			sunTaken = true;
			continue;
		}
		if (lamps.size() < maxLamps) {
			lamps.push_back(lampRecord(light));
		}
	}
	return lamps;
}

static std::array<LampRecord, maxLamps> lampArray(const std::vector<LampRecord>& lamps) {
	std::array<LampRecord, maxLamps> held = {};
	std::copy(lamps.begin(), lamps.end(), held.begin());
	return held;
}

static std::array<float, 4> unitSun(const SunLight& sun) {
	const double x      = sun.direction[0];
	const double y      = sun.direction[1];
	const double z      = sun.direction[2];
	const double length = std::sqrt(x * x + y * y + z * z);
	return { float(x / length), float(y / length), float(z / length), sun.angle };
}

static std::array<float, 4> topsFrame(const FrameInput& input) {
	if (input.tops.levels == 0) {
		return { 0, 0, 0, 0 };
	}
	return { float(input.tops.lower[0] - input.camera.eye.x), float(input.tops.lower[1] - input.camera.eye.y), float(input.tops.cell), float(input.camera.eye.z) };
}

void writeFrameBlock(const TreeBuffers& buffers, const Tree& tree, const FrameInput& input) {
	const EyePlace eye     = eyePlaceOf(input.place.region, input.camera.eye);
	const FrameBlock block = {
		.eyePlace    = { eye.place[0], eye.place[1], eye.place[2], std::int32_t(input.place.frame) },
		.eyeFraction = { eye.fraction[0], eye.fraction[1], eye.fraction[2], eye.unit },
		.root        = { std::uint32_t(input.place.root.kind), input.place.root.payload, std::uint32_t(tree.nodes.capacity()), std::uint32_t(tree.runs.capacity()) },
		.limits      = { std::uint32_t(tree.surfaces.capacity()), std::uint32_t(tree.solids.capacity()), std::uint32_t(tree.lists.capacity()), std::uint32_t(tree.references.capacity()) },
		.more        = { std::uint32_t(tree.cuts.capacity()), std::uint32_t(tree.growth->slots.capacity()), std::uint32_t(buffers.sceneLeafCount), std::uint32_t(buffers.tileCapacity) },
		.flags       = { askCapacity, stepCap, 0, input.materials },
		.sun         = unitSun(input.sun),
		.sunPower    = { input.sun.power[0], input.sun.power[1], input.sun.power[2], input.sun.disc },
		.topsFrame   = topsFrame(input),
		.topsSize    = { std::uint32_t(input.tops.levels > 0 ? input.tops.size : 0), std::uint32_t(input.tops.levels), 0, 0 },
		.grade       = { input.grade.exposure, input.grade.curve == Curve::Filmic ? 1.0f : 0.0f, 0, 0 },
		.lighting    = { std::uint32_t(input.lamps.size()), input.frame, input.still, input.shadowRays },
		.lamps       = lampArray(input.lamps),
	};
	std::memcpy(buffers.frame.mapped, &block, sizeof(block));
}

AskedNodes readAsks(const TreeBuffers& buffers, double near) {
	const std::uint32_t* words = static_cast<const std::uint32_t*>(buffers.asks.mapped);
	const std::uint32_t kept   = std::min(words[0], askCapacity);
	std::vector<std::pair<float, std::uint32_t>> met(kept);
	for (std::uint32_t k = 0; k < kept; ++k) {
		float t = 0;
		std::memcpy(&t, &words[askHeader + 2 * k + 1], 4);
		met[k] = { t, words[askHeader + 2 * k] };
	}
	std::sort(met.begin(), met.end());
	const std::pair<float, std::uint32_t> nearest = { float(near), 0u };
	AskedNodes asked                              = {
		.count    = words[0],
		.standIns = words[2],
		.nodes    = {},
		.near     = std::size_t(std::lower_bound(met.begin(), met.end(), nearest) - met.begin()),
	};
	for (const auto& [t, node] : met) {
		asked.nodes.push_back(node);
	}
	return asked;
}

void clearAsks(const TreeBuffers& buffers) {
	std::memset(buffers.asks.mapped, 0, askHeader * 4);
}

CameraBlock cameraBlock(const Camera& camera, VkExtent2D size, const FrameShown& shown) {
	const math::Vector forward = math::normalized(camera.target - camera.eye);
	const math::Vector right   = math::normalized(math::cross(forward, camera.up));
	const math::Vector up      = math::cross(right, forward);
	const double reach         = std::tan(double(camera.fov) / 2);
	const double aspect        = double(size.width) / size.height;
	return CameraBlock {
		.eye         = { float(camera.eye.x), float(camera.eye.y), float(camera.eye.z), 0 },
		.forward     = { float(forward.x), float(forward.y), float(forward.z), 0 },
		.right       = { float(right.x * reach * aspect), float(right.y * reach * aspect), float(right.z * reach * aspect), 0 },
		.up          = { float(up.x * reach), float(up.y * reach), float(up.z * reach), 0 },
		.width       = size.width,
		.height      = size.height,
		.view        = std::uint32_t(shown.view),
		.flags       = shown.flags,
		.lastEye     = { 0, 0, 0, 0 },
		.lastForward = { 0, 0, 0, 0 },
		.lastRight   = { 0, 0, 0, 0 },
		.lastUp      = { 0, 0, 0, 0 },
		.shownWidth  = size.width,
		.shownHeight = size.height,
		.lastWidth   = 0,
		.lastHeight  = 0,
	};
}

}
