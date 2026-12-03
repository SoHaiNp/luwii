#include "platform/sdl2/sdl2.h"

#include "core/log.h"
#include "libretro/libretro.h"

#define MOD "inp"
#define AXIS_THRESHOLD 16384 /* half deflection */

/* RetroArch's default keyboard layout, by physical key position
 * (scancodes), so it is the same on US and ABNT2 keyboards. */
static const struct {
	SDL_Scancode key;
	unsigned id;
} keys[] = {
	{ SDL_SCANCODE_UP, RETRO_DEVICE_ID_JOYPAD_UP },
	{ SDL_SCANCODE_DOWN, RETRO_DEVICE_ID_JOYPAD_DOWN },
	{ SDL_SCANCODE_LEFT, RETRO_DEVICE_ID_JOYPAD_LEFT },
	{ SDL_SCANCODE_RIGHT, RETRO_DEVICE_ID_JOYPAD_RIGHT },
	{ SDL_SCANCODE_X, RETRO_DEVICE_ID_JOYPAD_A },
	{ SDL_SCANCODE_Z, RETRO_DEVICE_ID_JOYPAD_B },
	{ SDL_SCANCODE_S, RETRO_DEVICE_ID_JOYPAD_X },
	{ SDL_SCANCODE_A, RETRO_DEVICE_ID_JOYPAD_Y },
	{ SDL_SCANCODE_Q, RETRO_DEVICE_ID_JOYPAD_L },
	{ SDL_SCANCODE_W, RETRO_DEVICE_ID_JOYPAD_R },
	{ SDL_SCANCODE_RETURN, RETRO_DEVICE_ID_JOYPAD_START },
	{ SDL_SCANCODE_RSHIFT, RETRO_DEVICE_ID_JOYPAD_SELECT },
	{ SDL_SCANCODE_BACKSPACE, RETRO_DEVICE_ID_JOYPAD_SELECT },
};

/* SDL names controller buttons by position on an Xbox pad (A = bottom);
 * the RetroPad follows the SNES (B = bottom, A = right). Positions, not
 * labels: main.c turns off SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, which
 * would otherwise make Nintendo pads report the button labelled A (right)
 * as SDL's A (bottom). */
static const struct {
	SDL_GameControllerButton button;
	unsigned id;
} buttons[] = {
	{ SDL_CONTROLLER_BUTTON_A, RETRO_DEVICE_ID_JOYPAD_B },
	{ SDL_CONTROLLER_BUTTON_B, RETRO_DEVICE_ID_JOYPAD_A },
	{ SDL_CONTROLLER_BUTTON_X, RETRO_DEVICE_ID_JOYPAD_Y },
	{ SDL_CONTROLLER_BUTTON_Y, RETRO_DEVICE_ID_JOYPAD_X },
	{ SDL_CONTROLLER_BUTTON_BACK, RETRO_DEVICE_ID_JOYPAD_SELECT },
	{ SDL_CONTROLLER_BUTTON_START, RETRO_DEVICE_ID_JOYPAD_START },
	{ SDL_CONTROLLER_BUTTON_LEFTSHOULDER, RETRO_DEVICE_ID_JOYPAD_L },
	{ SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, RETRO_DEVICE_ID_JOYPAD_R },
	{ SDL_CONTROLLER_BUTTON_LEFTSTICK, RETRO_DEVICE_ID_JOYPAD_L3 },
	{ SDL_CONTROLLER_BUTTON_RIGHTSTICK, RETRO_DEVICE_ID_JOYPAD_R3 },
	{ SDL_CONTROLLER_BUTTON_DPAD_UP, RETRO_DEVICE_ID_JOYPAD_UP },
	{ SDL_CONTROLLER_BUTTON_DPAD_DOWN, RETRO_DEVICE_ID_JOYPAD_DOWN },
	{ SDL_CONTROLLER_BUTTON_DPAD_LEFT, RETRO_DEVICE_ID_JOYPAD_LEFT },
	{ SDL_CONTROLLER_BUTTON_DPAD_RIGHT, RETRO_DEVICE_ID_JOYPAD_RIGHT },
};

static SDL_GameController *pad;
static uint16_t state; /* bit n = RetroPad button n, sampled at each poll */

static void open_first_pad(void)
{
	int i;

	for (i = 0; i < SDL_NumJoysticks() && !pad; i++) {
		if (!SDL_IsGameController(i))
			continue;
		pad = SDL_GameControllerOpen(i);
		if (pad)
			LW_LOGI(MOD, "controller: %s", SDL_GameControllerName(pad));
	}
}

void lw_sdl_input_event(const SDL_Event *e)
{
	if (e->type == SDL_CONTROLLERDEVICEADDED && !pad) {
		open_first_pad();
	} else if (e->type == SDL_CONTROLLERDEVICEREMOVED && pad &&
	           e->cdevice.which ==
	               SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad))) {
		LW_LOGI(MOD, "controller removed");
		SDL_GameControllerClose(pad);
		pad = NULL;
		open_first_pad();
	}
}

static unsigned bit(unsigned id)
{
	return 1u << id;
}

void lw_sdl_input_poll(void *user)
{
	const Uint8 *kb = SDL_GetKeyboardState(NULL);
	unsigned s = 0;
	size_t i;

	(void)user;
	for (i = 0; i < sizeof keys / sizeof keys[0]; i++)
		if (kb[keys[i].key])
			s |= bit(keys[i].id);

	if (pad) {
		Sint16 x = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX);
		Sint16 y = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY);

		for (i = 0; i < sizeof buttons / sizeof buttons[0]; i++)
			if (SDL_GameControllerGetButton(pad, buttons[i].button))
				s |= bit(buttons[i].id);
		/* Left stick doubles as the D-pad; triggers are L2/R2. */
		if (x <= -AXIS_THRESHOLD)
			s |= bit(RETRO_DEVICE_ID_JOYPAD_LEFT);
		if (x >= AXIS_THRESHOLD)
			s |= bit(RETRO_DEVICE_ID_JOYPAD_RIGHT);
		if (y <= -AXIS_THRESHOLD)
			s |= bit(RETRO_DEVICE_ID_JOYPAD_UP);
		if (y >= AXIS_THRESHOLD)
			s |= bit(RETRO_DEVICE_ID_JOYPAD_DOWN);
		if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) >= AXIS_THRESHOLD)
			s |= bit(RETRO_DEVICE_ID_JOYPAD_L2);
		if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) >= AXIS_THRESHOLD)
			s |= bit(RETRO_DEVICE_ID_JOYPAD_R2);
	}
	state = (uint16_t)s;
}

int16_t lw_sdl_input_state(void *user, unsigned port, unsigned device,
                           unsigned index, unsigned id)
{
	(void)user, (void)index;
	if (port != 0 || (device & RETRO_DEVICE_MASK) != RETRO_DEVICE_JOYPAD)
		return 0;
	if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
		return (int16_t)state;
	return id < 16 ? (int16_t)((state >> id) & 1) : 0;
}

void lw_sdl_input_close(void)
{
	if (pad)
		SDL_GameControllerClose(pad);
	pad = NULL;
}
