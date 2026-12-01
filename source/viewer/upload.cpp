#include "viewer/upload.h"
#include "math/vector.h"
#include "plugins/geometry/tree/lazy.h"
#include "viewer/link.h"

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

constexpr std::uint32_t askCapacity  = 1u << 16;
constexpr std::uint32_t askHeader    = 8;
constexpr std::uint32_t stepCap      = 2048;
constexpr std::size_t tileCapacity   = std::size_t(1) << 22;
constexpr std::size_t topsWords      = std::size_t(1024) * 1024 * 4 / 3 + 16;
constexpr int gridLevels             = 30;
constexpr VkBufferUsageFlags storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;

struct HostSpan {
	const void* data;
	std::size_t bytes;
};

struct PageSpan {
	std::uintptr_t base;
	std::uintptr_t end;
};

PageSpan pagesOf(const Device& device, const HostSpan& span) {
	const std::uintptr_t first = reinterpret_cast<std::uintptr_t>(span.data);
	const std::uintptr_t align = std::uintptr_t(std::max<VkDeviceSize>(device.importAlignment, 1));
	return PageSpan {
		.base = first / align * align,
		.end  = (first + span.bytes + align - 1) / align * align,
	};
}

VkBuffer createdImportBuffer(const Device& device, VkDeviceSize size) {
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

std::uint32_t hostMemoryTypes(const Device& device, std::uintptr_t base) {
	const auto properties                  = reinterpret_cast<PFN_vkGetMemoryHostPointerPropertiesEXT>(vkGetDeviceProcAddr(device.logical, "vkGetMemoryHostPointerPropertiesEXT"));
	VkMemoryHostPointerPropertiesEXT types = {
		.sType          = VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT,
		.pNext          = nullptr,
		.memoryTypeBits = 0,
	};
	checkedVulkan(properties(device.logical, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, reinterpret_cast<void*>(base), &types), "vkGetMemoryHostPointerPropertiesEXT");
	return types.memoryTypeBits;
}

VkDeviceMemory importedMemory(const Device& device, VkBuffer buffer, const PageSpan& pages) {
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

ImportedArray importedArray(const Device& device, const HostSpan& span) {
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

TreeArrays importedArrays(const Device& device, const Tree& tree) {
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

std::vector<ImportedArray> eachArray(const TreeArrays& arrays) {
	return { arrays.nodes, arrays.surfaces, arrays.solids, arrays.runs, arrays.lists, arrays.references, arrays.cuts, arrays.slots };
}

void destroyArrays(const Device& device, const TreeArrays& arrays) {
	for (const ImportedArray& array : eachArray(arrays)) {
		vkDestroyBuffer(device.logical, array.buffer, nullptr);
		vkFreeMemory(device.logical, array.memory, nullptr);
	}
}

void printImported(const TreeArrays& arrays) {
	VkDeviceSize bytes = 0;
	for (const ImportedArray& array : eachArray(arrays)) {
		bytes += array.range;
	}
	std::printf("link: the GPU maps %.0f MB of the tree's arrays\n", double(bytes) / 1048576.0);
}

Buffer zeroedHostBuffer(const Device& device, VkDeviceSize bytes, VkBufferUsageFlags usage) {
	const Buffer buffer = createdHostBuffer(device, bytes, usage);
	std::memset(buffer.mapped, 0, bytes);
	return buffer;
}

Buffer sceneLeavesBuffer(const Device& device, const std::vector<std::uint32_t>& materials) {
	const Buffer buffer = zeroedHostBuffer(device, std::max<std::size_t>(materials.size(), 1) * 4, storage);
	std::memcpy(buffer.mapped, materials.data(), materials.size() * 4);
	return buffer;
}

TreeBuffers createdTreeBuffers(const Device& device, const Tree& tree, const Scene& scene) {
	if (!device.hostImport) {
		std::fprintf(stderr, "kodanuki_view: the GPU cannot map host memory (VK_EXT_external_memory_host), which the tree needs\n");
		std::exit(1);
	}
	const std::vector<std::uint32_t> materials = sceneLeafMaterials(scene);
	const std::size_t slotCapacity             = tree.growth->slots.capacity() + 1;
	const TreeBuffers buffers                  = {
		.arrays         = importedArrays(device, tree),
		.sceneLeaves    = sceneLeavesBuffer(device, materials),
		.tileLeaves     = zeroedHostBuffer(device, tileCapacity * 4, storage),
		.slotLast       = zeroedHostBuffer(device, slotCapacity * 4, storage),
		.tops           = zeroedHostBuffer(device, topsWords * 4, storage),
		.asks           = zeroedHostBuffer(device, (askHeader + 2 * askCapacity) * 4, storage),
		.asked          = createdDeviceBuffer(device, (tree.nodes.capacity() / 32 + 1) * 4, storage | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
		.frame          = zeroedHostBuffer(device, sizeof(FrameBlock), storage),
		.sceneLeafCount = std::max<std::size_t>(materials.size(), 1),
		.tileCapacity   = tileCapacity,
		.slotCapacity   = slotCapacity,
	};
	printImported(buffers.arrays);
	return buffers;
}

void destroyTreeBuffers(const Device& device, const TreeBuffers& buffers) {
	destroyArrays(device, buffers.arrays);
	for (const Buffer& buffer : { buffers.sceneLeaves, buffers.tileLeaves, buffers.slotLast, buffers.tops, buffers.asks, buffers.asked, buffers.frame }) {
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

TreeBuffers withSceneLeaves(const Device& device, const TreeBuffers& buffers, const Scene& scene) {
	const std::vector<std::uint32_t> materials = sceneLeafMaterials(scene);
	TreeBuffers written                        = buffers;
	if (buffers.sceneLeaves.size < materials.size() * 4) {
		destroyBuffer(device, buffers.sceneLeaves);
		written.sceneLeaves = sceneLeavesBuffer(device, materials);
	}
	std::memcpy(written.sceneLeaves.mapped, materials.data(), materials.size() * 4);
	written.sceneLeafCount = std::max<std::size_t>(materials.size(), 1);
	return written;
}

void writeWords(const Buffer& buffer, const std::vector<std::uint32_t>& words, const IndexRange& range) {
	const std::size_t end = std::min(range.end, std::min(words.size(), std::size_t(buffer.size / 4)));
	if (end > range.first) {
		std::memcpy(static_cast<std::uint32_t*>(buffer.mapped) + range.first, words.data() + range.first, (end - range.first) * 4);
	}
}

void writeTileMaterials(const TreeBuffers& buffers, const Leaves& leaves, const IndexRange& range) {
	const IndexRange held = {
		.first = range.first,
		.end   = std::min(range.end, buffers.tileCapacity),
	};
	writeWords(buffers.tileLeaves, leaves.tileMaterials, held);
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

SunLight fixedSun() {
	return SunLight {
		.direction = { -0.45f, -0.35f, 0.55f },
		.power     = { 3.0f, 3.0f, 3.0f },
		.angle     = 0,
	};
}

SunLight sunOf(const Lighting& lighting) {
	for (const Light& light : lighting.lights) {
		if (light.kind == LightKind::Sun || light.kind == LightKind::Directional) {
			return SunLight {
				.direction = { float(light.direction.x), float(light.direction.y), float(light.direction.z) },
				.power     = { float(light.power.red), float(light.power.green), float(light.power.blue) },
				.angle     = light.angle,
			};
		}
	}
	return fixedSun();
}

std::array<float, 4> unitSun(const SunLight& sun) {
	const double x      = sun.direction[0];
	const double y      = sun.direction[1];
	const double z      = sun.direction[2];
	const double length = std::sqrt(x * x + y * y + z * z);
	return { float(x / length), float(y / length), float(z / length), sun.angle };
}

double placesOf(const FrameInput& input, int axis) {
	const double unit = input.place.region.size[0] / double(1 << gridLevels);
	return (math::component(input.camera.eye, axis) - input.place.region.lower[axis]) / unit;
}

std::array<std::int32_t, 4> eyePlace(const FrameInput& input) {
	return { std::int32_t(std::floor(placesOf(input, 0))), std::int32_t(std::floor(placesOf(input, 1))), std::int32_t(std::floor(placesOf(input, 2))), std::int32_t(input.place.frame) };
}

float placeFraction(const FrameInput& input, int axis) {
	const double places = placesOf(input, axis);
	return float(places - std::floor(places));
}

std::array<float, 4> eyeFraction(const FrameInput& input) {
	const double unit = input.place.region.size[0] / double(1 << gridLevels);
	return { placeFraction(input, 0), placeFraction(input, 1), placeFraction(input, 2), float(unit) };
}

std::array<float, 4> topsFrame(const FrameInput& input) {
	if (input.tops.levels == 0) {
		return { 0, 0, 0, 0 };
	}
	return { float(input.tops.lower[0] - input.camera.eye.x), float(input.tops.lower[1] - input.camera.eye.y), float(input.tops.cell), float(input.camera.eye.z) };
}

void writeFrameBlock(const TreeBuffers& buffers, const Tree& tree, const FrameInput& input) {
	const FrameBlock block = {
		.eyePlace    = eyePlace(input),
		.eyeFraction = eyeFraction(input),
		.root        = { std::uint32_t(input.place.root.kind), input.place.root.payload, std::uint32_t(tree.nodes.capacity()), std::uint32_t(tree.runs.capacity()) },
		.limits      = { std::uint32_t(tree.surfaces.capacity()), std::uint32_t(tree.solids.capacity()), std::uint32_t(tree.lists.capacity()), std::uint32_t(tree.references.capacity()) },
		.more        = { std::uint32_t(tree.cuts.capacity()), std::uint32_t(tree.growth->slots.capacity()), std::uint32_t(buffers.sceneLeafCount), std::uint32_t(buffers.tileCapacity) },
		.flags       = { askCapacity, stepCap, 0, input.materials },
		.sun         = unitSun(input.sun),
		.sunPower    = { input.sun.power[0], input.sun.power[1], input.sun.power[2], 0 },
		.topsFrame   = topsFrame(input),
		.topsSize    = { std::uint32_t(input.tops.levels > 0 ? input.tops.size : 0), std::uint32_t(input.tops.levels), 0, 0 },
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
