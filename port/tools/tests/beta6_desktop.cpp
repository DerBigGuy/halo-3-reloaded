#include "../../sdk/d3d/renderer_exit.h"
#include "../../sdk/xam/guide_shortcut.h"
#include "../../probe/extra/guide_layout.h"
#include "../../shaders/managed_shader_abi.h"
#include <assert.h>

static int shortcut;
extern "C" PORT_MS_ABI int port_config_guide_shortcut(void) { return shortcut; }

int main()
{
    assert(h3_requires_display("1", nullptr));
    assert(h3_requires_display("1", "0"));
    assert(!h3_requires_display(nullptr, nullptr));
    assert(!h3_requires_display("0", "0"));
    assert(!h3_requires_display("1", "1"));
    for (int abi = 5; abi <= 6; ++abi) {
        assert(!h3_shader_retry(H3_EXIT_RENDERER_INIT, abi, 0));
        assert(!h3_shader_retry(H3_EXIT_DEVICE_LOST, abi, 0));
    }

    int remembered = 0;
    assert(port_kbm_start_prompt(k_kbm_main_menu, 42, &remembered) == 42);
    assert(port_kbm_start_prompt(k_kbm_menu, 12, &remembered) == 42);
    assert(port_kbm_start_prompt(k_kbm_guide, 0, &remembered) == 42);
    assert(port_kbm_start_prompt(k_kbm_guide_text, 13, &remembered) == 42);
    assert(port_kbm_start_prompt(k_kbm_gameplay, 17, &remembered) == 17);
    assert(port_kbm_start_prompt(k_kbm_guide, 0, &remembered) == 0);

    int held = 0;
    const unsigned chord = PORT_XINPUT_BACK | PORT_XINPUT_START;
    assert(guide_shortcut_buttons(chord, &held) == chord);
    shortcut = 1;
    assert(guide_shortcut_buttons(PORT_XINPUT_BACK, &held) == PORT_XINPUT_BACK);
    assert(guide_shortcut_buttons(chord | PORT_XINPUT_A, &held) == (PORT_XINPUT_GUIDE | PORT_XINPUT_A));
    assert(guide_shortcut_buttons(chord, &held) == 0);
    assert(guide_shortcut_buttons(PORT_XINPUT_START, &held) == 0);
    assert(guide_shortcut_buttons(0, &held) == 0 && !held);
    assert(guide_shortcut_buttons(chord, &held) == PORT_XINPUT_GUIDE);

    const int sizes[][2] = {{640,480},{1280,800},{1920,1080},{1344,560},{3440,1440},{5120,1440}};
    for (const auto &size : sizes) {
        float w = (float)size[0], h = (float)size[1];
        float scale = guide_fit_scale(w, h, 1152, 640);
        float x = (w - 1152 * scale) / 2, y = (h - 640 * scale) / 2;
        for (int home = 0; home <= 1; ++home) {
            float l, t, r, b;
            guide_side_bounds(x, y, h, scale, home != 0, l, t, r, b);
            assert(x + l * scale > 0 && x + l * scale < 6 * scale);
            assert(x + r * scale < w && r > l);
            assert(y + t * scale > 0 && y + b * scale < h && b > t);
        }
    }
}
