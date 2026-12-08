#include "viewer/looks.h"
#include "viewer/sky.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <span>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>

namespace kodanuki::viewer {

static_assert(sizeof(MaterialRecord) == 64, "the GPU reads a material as four vec4");
static_assert(std::uint32_t(MaterialKind::Plastic) == plasticKind, "the passes know a plastic by its kind");
static_assert(std::uint32_t(MaterialKind::Metal) == metalKind, "the passes know a metal by its kind");
static_assert(std::uint32_t(MaterialKind::Glass) == glassKind, "the passes know a glass by its kind");

const char lightSource[] = {
#embed "light.source.inc"
	, 0
};

constexpr VkBufferUsageFlags lookUsage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;

using PatternPair = std::pair<std::int32_t, std::uint32_t>;

static std::vector<PatternPair> patternPairs(const SceneFile& file) {
	std::vector<PatternPair> pairs;
	for (const Material& material : file.looks.materials) {
		const PatternPair pair = { material.albedo.program, material.albedo.arguments };
		if (material.albedo.program >= 0 && std::find(pairs.begin(), pairs.end(), pair) == pairs.end()) {
			pairs.push_back(pair);
		}
	}
	return pairs;
}

static std::string glslNumber(double value) {
	if (!std::isfinite(value)) {
		return value > 0 ? "3.0e38" : (value < 0 ? "-3.0e38" : "0.0");
	}
	char text[64];
	std::snprintf(text, sizeof(text), "%.9g", value);
	const std::string number = text;
	return number.find_first_of(".eE") == std::string::npos ? number + ".0" : number;
}

static std::string stepValue(std::uint16_t k) {
	return "s" + std::to_string(k);
}

static std::string calledGlsl(const std::string& function, const Step& step, int operands) {
	const std::string second = operands > 1 ? ", " + stepValue(step.b) : "";
	const std::string third  = operands > 2 ? ", " + stepValue(step.c) : "";
	return function + "(" + stepValue(step.a) + second + third + ")";
}

static std::string comparedGlsl(const std::string& comparison, const Step& step) {
	return "float(" + stepValue(step.a) + " " + comparison + " " + stepValue(step.b) + ")";
}

static std::string arithmeticGlsl(const std::string& operation, const Step& step) {
	return stepValue(step.a) + " " + operation + " " + stepValue(step.b);
}

static std::string stepGlsl(const Step& step, std::span<const double> arguments) {
	const std::string a = stepValue(step.a);
	const std::string b = stepValue(step.b);
	switch (step.opcode) {
		case Opcode::Constant: return glslNumber(step.value);
		case Opcode::Argument: return glslNumber(arguments[step.a]);
		case Opcode::PointX: return "p.x";
		case Opcode::PointY: return "p.y";
		case Opcode::PointZ: return "p.z";
		case Opcode::NormalX: return "n.x";
		case Opcode::NormalY: return "n.y";
		case Opcode::NormalZ: return "n.z";
		case Opcode::Add: return arithmeticGlsl("+", step);
		case Opcode::Subtract: return arithmeticGlsl("-", step);
		case Opcode::Multiply: return arithmeticGlsl("*", step);
		case Opcode::Divide: return arithmeticGlsl("/", step);
		case Opcode::Negate: return "-" + a;
		case Opcode::SquareRoot: return calledGlsl("sqrt", step, 1);
		case Opcode::Absolute: return calledGlsl("abs", step, 1);
		case Opcode::Floor: return calledGlsl("floor", step, 1);
		case Opcode::Sine: return calledGlsl("sin", step, 1);
		case Opcode::Cosine: return calledGlsl("cos", step, 1);
		case Opcode::Sign: return calledGlsl("sign", step, 1);
		case Opcode::ArcTangent: return calledGlsl("atan", step, 2);
		case Opcode::Power: return calledGlsl("pow", step, 2);
		case Opcode::Minimum: return calledGlsl("min", step, 2);
		case Opcode::Maximum: return calledGlsl("max", step, 2);
		case Opcode::SmoothMinimum: return calledGlsl("patternSmoothMinimum", step, 3);
		case Opcode::PositiveSquare: return "(max(" + a + ", 0.0) * max(" + a + ", 0.0))";
		case Opcode::Less: return comparedGlsl("<", step);
		case Opcode::LessEqual: return comparedGlsl("<=", step);
		case Opcode::Equal: return comparedGlsl("==", step);
		case Opcode::NotEqual: return comparedGlsl("!=", step);
		case Opcode::And: return "float(" + a + " != 0.0 && " + b + " != 0.0)";
		case Opcode::Or: return "float(" + a + " != 0.0 || " + b + " != 0.0)";
		case Opcode::Not: return "float(" + a + " == 0.0)";
		case Opcode::Select: return "(" + a + " != 0.0 ? " + b + " : " + stepValue(step.c) + ")";
	}
	return "0.0";
}

static std::string patternFunction(const Scene& scene, const PatternPair& pair, std::size_t k) {
	const Program& program                  = scene.programs[std::size_t(pair.first)];
	const std::span<const double> arguments = std::span<const double>(scene.arguments).subspan(pair.second);
	std::string glsl                        = "float pattern" + std::to_string(k) + "(vec3 p, vec3 n) {\n";
	for (std::size_t i = 0; i < program.steps.size(); ++i) {
		glsl += "\tfloat s" + std::to_string(i) + " = " + stepGlsl(program.steps[i], arguments) + ";\n";
	}
	return glsl + "\treturn s" + std::to_string(program.result) + ";\n}\n";
}

static std::string patternsGlsl(const SceneFile& file) {
	const std::vector<PatternPair> pairs = patternPairs(file);
	std::string glsl                     = "float patternSmoothMinimum(float a, float b, float r) {\n\tfloat blend = max(r - abs(a - b), 0.0) / r;\n\treturn min(a, b) - blend * blend * r * 0.25;\n}\n";
	for (std::size_t k = 0; k < pairs.size(); ++k) {
		glsl += patternFunction(file.scene, pairs[k], k);
	}
	glsl += "float scenePattern(uint pattern, vec3 p, vec3 n) {\n\tswitch (pattern) {\n";
	for (std::size_t k = 0; k < pairs.size(); ++k) {
		glsl += "\tcase " + std::to_string(k) + "u: return pattern" + std::to_string(k) + "(p, n);\n";
	}
	return glsl + "\t}\n\treturn 0.0;\n}\n";
}

static std::array<float, 4> middleColour(const Albedo& albedo) {
	const std::size_t count = albedo.stops.size() / 3;
	if (count == 0) {
		return { 0.5f, 0.5f, 0.5f, 0 };
	}
	const std::size_t k = albedo.program >= 0 ? count / 2 : 0;
	return { albedo.stops[3 * k], albedo.stops[3 * k + 1], albedo.stops[3 * k + 2], 0 };
}

static std::array<float, 4> withRoughness(const Albedo& albedo, float roughness) {
	std::array<float, 4> colour = middleColour(albedo);
	colour[3]                   = roughness;
	return colour;
}

static std::uint32_t patternOf(const Albedo& albedo, const std::vector<PatternPair>& pairs) {
	const PatternPair pair = { albedo.program, albedo.arguments };
	return albedo.program >= 0 ? std::uint32_t(std::find(pairs.begin(), pairs.end(), pair) - pairs.begin()) : noPattern;
}

static MaterialRecord materialRecord(const Material& material, std::uint32_t pattern, std::size_t firstStop) {
	return MaterialRecord {
		.albedo    = withRoughness(material.albedo, material.roughness),
		.absorb    = { float(material.absorb.red), float(material.absorb.green), float(material.absorb.blue), material.refraction },
		.glow      = { float(material.glow.red * material.strength), float(material.glow.green * material.strength), float(material.glow.blue * material.strength), 0 },
		.kind      = std::uint32_t(material.kind),
		.pattern   = pattern,
		.firstStop = std::uint32_t(firstStop),
		.stopCount = std::uint32_t(material.albedo.stops.size() / 3),
	};
}

SceneLooks sceneLooks(const SceneFile& file, int threads) {
	const std::vector<PatternPair> pairs = patternPairs(file);
	SceneLooks looks                     = {
		.materials = {},
		.stops     = {},
		.sky       = bakedSky(file, threads),
		.patterns  = patternsGlsl(file),
	};
	for (const Material& material : file.looks.materials) {
		looks.materials.push_back(materialRecord(material, patternOf(material.albedo, pairs), looks.stops.size()));
		for (std::size_t k = 0; k + 2 < material.albedo.stops.size(); k += 3) {
			looks.stops.push_back({ material.albedo.stops[k], material.albedo.stops[k + 1], material.albedo.stops[k + 2], 0 });
		}
	}
	return looks;
}

template <typename T>
Buffer filledBuffer(const Device& device, const std::vector<T>& items) {
	const Buffer buffer = createdHostBuffer(device, std::max<std::size_t>(items.size(), 1) * sizeof(T), lookUsage);
	std::memcpy(buffer.mapped, items.data(), items.size() * sizeof(T));
	return buffer;
}

template <typename T>
Buffer refilledBuffer(const Device& device, const Buffer& buffer, const std::vector<T>& items) {
	if (buffer.size < items.size() * sizeof(T)) {
		destroyBuffer(device, buffer);
		return filledBuffer(device, items);
	}
	std::memcpy(buffer.mapped, items.data(), items.size() * sizeof(T));
	return buffer;
}

LookBuffers createdLookBuffers(const Device& device, const SceneLooks& looks) {
	return LookBuffers {
		.materials = filledBuffer(device, looks.materials),
		.stops     = filledBuffer(device, looks.stops),
		.sky       = filledBuffer(device, looks.sky),
	};
}

LookBuffers writtenLooks(const Device& device, const LookBuffers& buffers, const SceneLooks& looks) {
	return LookBuffers {
		.materials = refilledBuffer(device, buffers.materials, looks.materials),
		.stops     = refilledBuffer(device, buffers.stops, looks.stops),
		.sky       = refilledBuffer(device, buffers.sky, looks.sky),
	};
}

void destroyLookBuffers(const Device& device, const LookBuffers& buffers) {
	destroyBuffer(device, buffers.materials);
	destroyBuffer(device, buffers.stops);
	destroyBuffer(device, buffers.sky);
}

static bool wroteAll(int file, const std::string& text) {
	std::size_t written = 0;
	while (written < text.size()) {
		const ssize_t wrote = write(file, text.data() + written, text.size() - written);
		if (wrote <= 0) {
			return false;
		}
		written += std::size_t(wrote);
	}
	return lseek(file, 0, SEEK_SET) == 0;
}

static std::vector<std::uint32_t> wordsOf(int file) {
	const off_t bytes = lseek(file, 0, SEEK_END);
	if (bytes <= 0 || bytes % 4 != 0) {
		return {};
	}
	std::vector<std::uint32_t> words(std::size_t(bytes) / 4);
	const ssize_t read = pread(file, words.data(), std::size_t(bytes), 0);
	return read == bytes ? words : std::vector<std::uint32_t> {};
}

static bool ranGlslc(int input, int output) {
	std::vector<std::string> words = { "glslc", "-fshader-stage=compute", "--target-env=vulkan1.3", "-O0", "-o", "-", "-" };
	std::vector<char*> argv;
	for (std::string& word : words) {
		argv.push_back(word.data());
	}
	argv.push_back(nullptr);
	posix_spawn_file_actions_t actions;
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_adddup2(&actions, input, 0);
	posix_spawn_file_actions_adddup2(&actions, output, 1);
	pid_t child       = 0;
	const int spawned = posix_spawnp(&child, "glslc", &actions, nullptr, argv.data(), environ);
	posix_spawn_file_actions_destroy(&actions);
	int status = 0;
	return spawned == 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

std::vector<std::uint32_t> compiledLightWords(const std::string& patterns) {
	const int input                        = memfd_create("light.comp", MFD_CLOEXEC);
	const int output                       = memfd_create("light.spv", MFD_CLOEXEC);
	const bool compiled                    = input >= 0 && output >= 0 && wroteAll(input, std::string(lightSource) + "\n" + patterns) && ranGlslc(input, output);
	const std::vector<std::uint32_t> words = compiled ? wordsOf(output) : std::vector<std::uint32_t> {};
	close(input);
	close(output);
	return words;
}

}
