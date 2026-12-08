#include "viewer/present.h"

#include <cstdint>

namespace kodanuki::viewer {

constexpr std::uint32_t plainFlag  = 1;
constexpr std::uint32_t filmicFlag = 2;

Present createdPresent(const Device& device, const PresentInput& input) {
	const ImageShape shape = {
		.width  = input.frame.shape.width,
		.height = input.frame.shape.height,
		.format = VK_FORMAT_R8G8B8A8_UNORM,
	};
	const PipelineInput pass = {
		.words     = presentWords(),
		.bindings  = { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE },
		.pushBytes = sizeof(std::uint32_t),
	};
	const Present present = {
		.pipeline = createdComputePipeline(device, pass),
		.shown    = createdStorageImage(device, shape),
		.dithered = input.dithered,
		.filmic   = input.filmic,
	};
	const ImageBinding frame = {
		.binding = 0,
		.view    = input.frame.view,
	};
	const ImageBinding shown = {
		.binding = 1,
		.view    = present.shown.view,
	};
	bindStorageImage(device, present.pipeline, frame);
	bindStorageImage(device, present.pipeline, shown);
	return present;
}

void destroyPresent(const Device& device, const Present& present) {
	destroyComputePipeline(device, present.pipeline);
	destroyStorageImage(device, present.shown);
}

static std::uint32_t presentFlags(const Present& present) {
	return (present.dithered ? 0 : plainFlag) | (present.filmic ? filmicFlag : 0);
}

void recordPresent(VkCommandBuffer commands, const Present& present) {
	const Access before = {
		.stages   = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
		.accesses = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT,
	};
	const Access after = {
		.stages   = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
		.accesses = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
	};
	const std::uint32_t flags = presentFlags(present);
	recordBarrier(commands, before, after);
	recordPipeline(commands, present.pipeline);
	vkCmdPushConstants(commands, present.pipeline.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(flags), &flags);
	const VkExtent2D lanes = { present.shown.shape.width, present.shown.shape.height };
	recordDispatch(commands, lanes, workgroupSide);
}

}
