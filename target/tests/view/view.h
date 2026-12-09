#pragma once

#include "shared/image.h"
#include "viewer/memory.h"
#include "viewer/scene_view.h"

#include <memory>
#include <optional>
#include <source_location>
#include <string>
#include <vector>

namespace kodanuki::viewer {

struct ShownScene {
	std::unique_ptr<SceneView> view;
	Buffer readback;
};

struct Difference {
	int largest;
	int changed;
};

struct PixelBox {
	int left;
	int top;
	int width;
	int height;
};

struct MeanColour {
	double red;
	double green;
	double blue;
};

void expect(bool passed, const std::string& what, std::source_location location = std::source_location::current());
std::string writtenScene(const std::string& name, const std::string& text);
ShownScene shownScene(const std::string& path, const std::vector<std::string>& flags);
Image drawnFrames(ShownScene& shown, const std::optional<Camera>& flown, int frames);
Image loadingFrame(ShownScene& shown);
Image playedFrame(ShownScene& shown, double time);
Camera sceneCamera(const ShownScene& shown);
void closeShownScene(ShownScene& shown);
Difference differenceOf(const Image& a, const Image& b, int threshold);
MeanColour linearMean(const Image& image, const PixelBox& box);
}
