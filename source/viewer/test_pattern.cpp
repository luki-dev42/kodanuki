#include "viewer/test_pattern.h"

namespace kodanuki::viewer {

TestFrame createdTestFrame(const Device& device, std::uint32_t width, std::uint32_t height) {
	const ImageShape shape = {
		.width  = width,
		.height = height,
		.format = VK_FORMAT_R16G16B16A16_SFLOAT,
	};
	const PipelineInput pass = {
		.words     = testPatternWords(),
		.bindings  = { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE },
		.pushBytes = 0,
	};
	const StorageImage frame      = createdStorageImage(device, shape);
	const ComputePipeline pattern = createdComputePipeline(device, pass);
	const ImageBinding written    = {
		.binding = 0,
		.view    = frame.view,
	};
	const PresentInput shown = {
		.frame    = frame,
		.dithered = true,
		.filmic   = true,
	};
	bindStorageImage(device, pattern, written);
	return TestFrame {
		.frame   = frame,
		.pattern = pattern,
		.present = createdPresent(device, shown),
	};
}

void destroyTestFrame(const Device& device, const TestFrame& frame) {
	destroyPresent(device, frame.present);
	destroyComputePipeline(device, frame.pattern);
	destroyStorageImage(device, frame.frame);
}

std::vector<std::string> testFramePasses() {
	return { "pattern", "present" };
}

void recordTestFrame(VkCommandBuffer commands, const TestFrame& frame, const Timing& timing) {
	recordTimingReset(commands, timing);
	recordPassStart(commands, timing, 0);
	recordPipeline(commands, frame.pattern);
	const VkExtent2D lanes = { frame.frame.shape.width, frame.frame.shape.height };
	recordDispatch(commands, lanes, workgroupSide);
	recordPassEnd(commands, timing, 0);
	recordPassStart(commands, timing, 1);
	recordPresent(commands, frame.present);
	recordPassEnd(commands, timing, 1);
}

}
