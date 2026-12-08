#include "viewer/input.h"

namespace kodanuki::viewer {

static WindowInput quietInput() {
	return WindowInput {
		.closed   = false,
		.resized  = false,
		.reload   = false,
		.pause    = false,
		.step     = 0,
		.landed   = false,
		.view     = std::nullopt,
		.steering = stillSteering(),
	};
}

static WindowInput mouseButtonInput(SDL_Window* window, const SDL_MouseButtonEvent& button, const WindowInput& input) {
	if (button.button == SDL_BUTTON_RIGHT) {
		SDL_SetWindowRelativeMouseMode(window, button.down);
	}
	return input;
}

static WindowInput mouseMotionInput(const SDL_MouseMotionEvent& motion, const WindowInput& input) {
	if ((motion.state & SDL_BUTTON_RMASK) == 0) {
		return input;
	}
	WindowInput moved = input;
	moved.steering.turnX += motion.xrel;
	moved.steering.turnY += motion.yrel;
	return moved;
}

static WindowInput wheelInput(const SDL_MouseWheelEvent& wheel, const WindowInput& input) {
	const float direction = wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;
	WindowInput turned    = input;
	turned.steering.wheel += wheel.y * direction;
	return turned;
}

static std::optional<FrameView> chosenView(SDL_Keycode key, const std::optional<FrameView>& view) {
	if (key == SDLK_1) {
		return FrameView::Steps;
	}
	return key == SDLK_2 ? std::optional<FrameView>(FrameView::Normals) : view;
}

static WindowInput keyInput(const SDL_KeyboardEvent& key, const WindowInput& input) {
	WindowInput pressed = input;
	pressed.closed      = input.closed || key.key == SDLK_ESCAPE;
	pressed.reload      = input.reload || (key.key == SDLK_R && !key.repeat);
	pressed.pause       = input.pause != (key.key == SDLK_P && !key.repeat);
	pressed.step        = input.step + (key.key == SDLK_RIGHT ? 1 : 0) - (key.key == SDLK_LEFT ? 1 : 0);
	pressed.landed      = input.landed || (key.key == SDLK_C && !key.repeat);
	pressed.view        = chosenView(key.key, input.view);
	return pressed;
}

static WindowInput closedInput(const WindowInput& input) {
	WindowInput closed = input;
	closed.closed      = true;
	return closed;
}

static WindowInput resizedInput(const WindowInput& input) {
	WindowInput resized = input;
	resized.resized     = true;
	return resized;
}

static WindowInput eventInput(SDL_Window* window, const SDL_Event& event, const WindowInput& input) {
	switch (event.type) {
		case SDL_EVENT_QUIT: return closedInput(input);
		case SDL_EVENT_WINDOW_CLOSE_REQUESTED: return closedInput(input);
		case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: return resizedInput(input);
		case SDL_EVENT_KEY_DOWN: return keyInput(event.key, input);
		case SDL_EVENT_MOUSE_BUTTON_DOWN: return mouseButtonInput(window, event.button, input);
		case SDL_EVENT_MOUSE_BUTTON_UP: return mouseButtonInput(window, event.button, input);
		case SDL_EVENT_MOUSE_MOTION: return mouseMotionInput(event.motion, input);
		case SDL_EVENT_MOUSE_WHEEL: return wheelInput(event.wheel, input);
	}
	return input;
}

static bool heldKey(const bool* keys, SDL_Scancode first, SDL_Scancode second) {
	return keys[first] || keys[second];
}

static Steering heldSteering(const Steering& steering) {
	const bool* keys = SDL_GetKeyboardState(nullptr);
	Steering held    = steering;
	held.forward     = keys[SDL_SCANCODE_W];
	held.back        = keys[SDL_SCANCODE_S];
	held.left        = keys[SDL_SCANCODE_A];
	held.right       = keys[SDL_SCANCODE_D];
	held.rise        = heldKey(keys, SDL_SCANCODE_SPACE, SDL_SCANCODE_E);
	held.sink        = keys[SDL_SCANCODE_Q] || heldKey(keys, SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL);
	held.fast        = heldKey(keys, SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RSHIFT);
	return held;
}

WindowInput polledInput(SDL_Window* window) {
	WindowInput input = quietInput();
	SDL_Event event;
	while (SDL_PollEvent(&event)) {
		input = eventInput(window, event, input);
	}
	input.steering = heldSteering(input.steering);
	return input;
}

}
