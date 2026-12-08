#include "viewer/fly.h"
#include "viewer/places.h"

#include "check.h"
#include "math/vector.h"

#include <cmath>
#include <cstring>

namespace kodanuki {

static Camera flightCamera() {
	const Camera camera = {
		.eye      = { 0, 1, 5 },
		.target   = { 0, 1, 1 },
		.up       = { 0, 1, 0 },
		.fov      = 1,
		.aperture = 0,
		.focus    = 0,
	};
	return camera;
}

static double eyeToTarget(const Camera& camera) {
	return math::length(camera.target - camera.eye);
}

static math::Vector viewDirection(const Camera& camera) {
	return math::normalized(camera.target - camera.eye);
}

static void checkForwardFlight() {
	const viewer::Fly start   = viewer::startedFly(flightCamera());
	viewer::Steering steering = viewer::stillSteering();
	steering.forward          = true;
	const viewer::Fly moved   = viewer::flown(start, steering, 0.5);
	steering.fast             = true;
	const viewer::Fly fast    = viewer::flown(start, steering, 0.5);
	const Near near           = {
		.got       = moved.camera.eye.z,
		.want      = 4,
		.tolerance = 1e-5,
		.what      = "W flies the eye along the view at the speed, the distance to the target in two seconds",
	};
	checkNear(near);
	check(std::abs(eyeToTarget(moved.camera) - 4) < 1e-5 && std::abs(moved.camera.target.z - 0) < 1e-5, "the target moves with the eye and keeps its distance");
	check(std::abs(fast.camera.eye.z - 1) < 1e-5, "Shift flies four times as fast");
}

static void checkTurns() {
	const viewer::Fly start  = viewer::startedFly(flightCamera());
	viewer::Steering right   = viewer::stillSteering();
	right.turnX              = 100;
	const viewer::Fly turned = viewer::flown(start, right, 0.1);
	const math::Vector side  = math::cross(viewDirection(start.camera), start.camera.up);
	viewer::Steering up      = viewer::stillSteering();
	up.turnY                 = -100000;
	const viewer::Fly tilted = viewer::flown(start, up, 0.1);
	const double angle       = std::acos(math::dot(viewDirection(tilted.camera), start.camera.up));
	check(math::dot(viewDirection(turned.camera), side) > 0.2 && std::abs(eyeToTarget(turned.camera) - 4) < 1e-5, "the mouse moved right turns the view to the camera's right, the target at its distance");
	check(std::memcmp(&turned.camera.eye, &start.camera.eye, sizeof(start.camera.eye)) == 0, "turning keeps the eye where it stands");
	check(viewDirection(tilted.camera).y > 0.99 && angle > 0.0174 && angle < 0.0176, "the mouse moved up tilts the view up, but stops a degree short of the up");
}

static void checkWheelAndStillness() {
	const viewer::Fly start  = viewer::startedFly(flightCamera());
	viewer::Steering wheel   = viewer::stillSteering();
	wheel.wheel              = 2;
	const viewer::Fly faster = viewer::flown(start, wheel, 0.1);
	const viewer::Fly still  = viewer::flown(start, viewer::stillSteering(), 0.1);
	check(std::abs(faster.speed - start.speed * 1.5625f) < 1e-5 && viewer::steers(wheel), "two steps of the wheel scale the speed by 1.25 twice");
	check(std::memcmp(&still.camera, &start.camera, sizeof(Camera)) == 0 && still.speed == start.speed && !viewer::steers(viewer::stillSteering()), "no steering leaves the camera and the speed as they were");
}

static void checkFarEyePlace() {
	const Region region          = { .lower = { -1.5, -1.5, -1.5 }, .size = { 3, 3, 3 } };
	const math::Vector eye       = { 0, -38, 35 };
	const viewer::EyePlace found = viewer::eyePlaceOf(region, eye);
	const double top             = double(1 << 30);
	bool kept                    = true;
	for (int axis = 0; axis < 3; ++axis) {
		const double place = found.place[axis];
		const double back  = region.lower[axis] + (place + double(found.fraction[axis])) * found.unit;
		kept               = kept && place >= 1 - top && place <= 2 * top - 1 && std::abs(back - math::component(eye, axis)) < 1e-4;
	}
	check(kept, "an eye twelve regions out keeps its place in an int and the rest in its fraction, so the GPU walk finds the region");
}

void checkFlight() {
	checkForwardFlight();
	checkTurns();
	checkWheelAndStillness();
	checkFarEyePlace();
}

}
