// Run with no physical devices. Exercise the production mapping and snapshot
// code using SDL3's virtual driver, with deterministic updates in place of the worker.
// Link the game's CRT too: otherwise the test misses symbol collisions with static SDL.
// clang -fno-builtin -I/opt/sdl3/include port/tools/tests/linux_sdl3_gamepad.c port/sdk/runtime/crt_linux.c /opt/sdl3/lib/libSDL3.a -pthread -lm -ldl -o /tmp/pads
#define HALO3_SDL3_GAMEPAD 1
#include "../../sdk/runtime/gamepad_sdl_linux.c"

void PORT_MS_ABI port_write_error(const char *text) { fputs(text, stderr); }
void PORT_MS_ABI port_exit(int code) { exit(code); }
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s (%s)\n", __LINE__, #x, SDL_GetError()); return 1; } } while (0)

static Uint16 low, high;
static bool SDLCALL rumble(void *arg, Uint16 left, Uint16 right)
{
    (void)arg;
    low = left;
    high = right;
    return true;
}

static SDL_JoystickID attach(const char *name, Uint16 vendor, Uint16 product)
{
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;
    desc.nhats = 1;
    desc.vendor_id = vendor;
    desc.product_id = product;
    desc.name = name;
    desc.Rumble = rumble;
    return SDL_AttachVirtualJoystick(&desc);
}

int main(void)
{
    port_input_gamepad pad;
    // SDL's HID enumeration duplicates native wide strings before any device
    // is opened. Virtual gamepads alone don't exercise this path.
    const wchar_t name[] = L"Pad \U0001F3AE";
    wchar_t *copy = SDL_wcsdup(name);
    CHECK(copy && SDL_wcslen(copy) == 5 && SDL_wcscmp(copy, name) == 0);
    SDL_free(copy);
    CHECK(setenv("SteamDeck", "1", 1) == 0);
    CHECK(SDL_InitSubSystem(SDL_INIT_GAMEPAD));
    update_devices();
    CHECK(port_sdl_gamepad_state(0, &pad, 0) == -1);
    const SDL_JoystickID builtin = attach("Generic X-Box pad", 0x045e, 0x028e);
    update_devices();
    CHECK(builtin && pads[0].id == builtin);
    SDL_JoystickID direct = attach("DualSense Wireless Controller", 0x054c, 0x0ce6);
    update_devices();
    CHECK(direct && pads[0].id == direct && pads[1].id == builtin);
    CHECK(SDL_DetachVirtualJoystick(direct));
    update_devices();
    CHECK(pads[0].id == builtin && !pads[1].id);
    const SDL_JoystickID steam = attach("Microsoft X-Box 360 pad 0", 0x28de, 0x11ff);
    update_devices();
    CHECK(steam && pads[0].id == steam && pads[1].id == builtin);
    CHECK(port_sdl_gamepad_state(2, &pad, 0) == 0);
    CHECK(SDL_DetachVirtualJoystick(builtin));
    update_devices();
    CHECK(pads[0].id == steam && !pads[1].id);
    CHECK(SDL_DetachVirtualJoystick(steam));
    update_devices();
    CHECK(port_sdl_gamepad_state(0, &pad, 1) == -1);

    // Use SDL's actual Linux database entries. The generic USB and Bluetooth
    // layout has Square first, while hid-playstation has Cross first.
    const struct {
        const char *guid;
        Uint16 product;
        int cross, circle, square, triangle, ry, lt, rt;
    } cases[] = {
        {"030000004c050000e60c000000010000", 0x0ce6, 1, 2, 0, 3, 5, 3, 4},
        {"050000004c050000f20d000000010000", 0x0df2, 1, 2, 0, 3, 5, 3, 4},
        {"030000004c050000e60c000011810000", 0x0ce6, 0, 1, 3, 2, 4, 2, 5},
    };
    for (unsigned p = 0; p < SDL_arraysize(cases); ++p) {
        SDL_JoystickID id = attach("DualSense Wireless Controller", 0x054c, cases[p].product);
        CHECK(id);
        char *mapping = SDL_GetGamepadMappingForGUID(SDL_StringToGUID(cases[p].guid));
        CHECK(mapping && SDL_SetGamepadMapping(id, mapping));
        SDL_free(mapping);
        update_devices();
        CHECK(pads[0].id == id);
        SDL_Joystick *js = SDL_GetGamepadJoystick(pads[0].pad);
        CHECK(js);
        const unsigned short bits[] = {PORT_XINPUT_A, PORT_XINPUT_B, PORT_XINPUT_X, PORT_XINPUT_Y};
        const int buttons[] = {cases[p].cross, cases[p].circle, cases[p].square, cases[p].triangle};
        for (int b = 0; b < 4; ++b) {
            CHECK(SDL_SetJoystickVirtualButton(js, buttons[b], true));
            update_devices();
            CHECK(port_sdl_gamepad_state(0, &pad, 1) == 1 && pad.buttons == bits[b]);
            CHECK(SDL_SetJoystickVirtualButton(js, buttons[b], false));
            update_devices();
            CHECK(port_sdl_gamepad_state(0, &pad, 1) == 1 && pad.buttons == 0);
        }
        CHECK(SDL_SetJoystickVirtualAxis(js, 0, -20000));
        CHECK(SDL_SetJoystickVirtualAxis(js, 1, -32768));
        CHECK(SDL_SetJoystickVirtualAxis(js, cases[p].lt == 2 ? 3 : 2, 23000));
        CHECK(SDL_SetJoystickVirtualAxis(js, cases[p].ry, 32000));
        CHECK(SDL_SetJoystickVirtualAxis(js, cases[p].lt, 32767));
        CHECK(SDL_SetJoystickVirtualAxis(js, cases[p].rt, 0));
        CHECK(SDL_SetJoystickVirtualButton(js, 9, true));
        CHECK(SDL_SetJoystickVirtualHat(js, 0, SDL_HAT_UP));
        update_devices();
        CHECK(port_sdl_gamepad_state(0, &pad, 1) == 1);
        CHECK(pad.thumb_lx == -20000 && pad.thumb_ly == 32767);
        CHECK(pad.thumb_rx == 23000 && pad.thumb_ry == -32000);
        CHECK(pad.left_trigger == 255 && (pad.right_trigger == 127 || pad.right_trigger == 128));
        CHECK(pad.buttons == (PORT_XINPUT_START | PORT_XINPUT_DPAD_UP));
        SDL_Delay(2);
        CHECK(port_sdl_gamepad_state(0, &pad, 1) == 1);
        CHECK(SDL_SetJoystickVirtualButton(js, cases[p].cross, true));
        update_devices();
        CHECK(SDL_SetJoystickVirtualButton(js, cases[p].cross, false));
        update_devices();
        CHECK(port_sdl_gamepad_state(0, &pad, 0) == 1 && !(pad.buttons & PORT_XINPUT_A));
        CHECK(port_sdl_gamepad_state(0, &pad, 1) == 1 && (pad.buttons & PORT_XINPUT_A));
        CHECK(port_sdl_gamepad_state(0, &pad, 1) == 1 && !(pad.buttons & PORT_XINPUT_A));
        CHECK(port_sdl_gamepad_vibration(0, 12345, 23456) == 1);
        update_devices();
        CHECK(low == 12345 && high == 23456);
        CHECK(port_sdl_gamepad_vibration(0, 0, 0) == 1);
        update_devices();
        CHECK(!low && !high);
        CHECK(SDL_DetachVirtualJoystick(id));
        update_devices();
        CHECK(port_sdl_gamepad_state(0, &pad, 1) == -1);
    }
    SDL_Quit();
    return 0;
}
