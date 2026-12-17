// Included by guide_ingame_ui.cpp. A one-button Guide request keeps the main menu underneath from
// taking input. The presentation is full-screen even when the player has a split-screen profile.
static bool startup_motd_showing(const guide_view *view)
{
    return view->pane_count == 1 && view->panes[0].page == GUIDE_PAGE_MESSAGE_BOX &&
        view->panes[0].page_arg == GUIDE_MESSAGE_STARTUP_MOTD;
}

static IDirect3DTexture9 *startup_motd_art()
{
    // Once opened, keep the same picture through dismissal and the fade, including across expiry.
    const port_startup_motd *message = port_live_startup_motd();
    static s_guide_picture picture = {};
    if (!message || !message->jpeg_size || picture.invalid)
        return NULL;
    if (!picture.uploaded) {
        s_port_image_info info = {};
        if (message->jpeg_size > PORT_MOTD_JPEG_MAX ||
            !port_image_get_info(message->jpeg, message->jpeg_size, &info) ||
            info.file != k_port_image_file_jpeg || info.width != 476 || info.height != 190 || info.channels != 3) {
            picture.invalid = true;
            return NULL;
        }
    }
    IDirect3DTexture9 *texture = guide_picture_texture(&picture, message->jpeg, message->jpeg_size);
    if (!texture)
        picture.invalid = true; // stay text-only rather than retrying an unsuccessful upload every frame
    return texture;
}

static void draw_startup_motd(s_frame *frame, const guide_view *view, bool interactive)
{
    const float cx = k_authored_width * 0.5f;
    const float left = -frame->x / frame->scale, right = (frame->width - frame->x) / frame->scale;
    const float top = -frame->y / frame->scale, bottom = (frame->height - frame->y) / frame->scale;
    fill_vertical(frame, left, top, right, bottom, 0xee172e4c, 0xfc040c19);
    fill_horizontal(frame, left, 79, cx, 80, 0x006e8cbc, 0xda98c5ec);
    fill_horizontal(frame, cx, 79, right, 80, 0xda98c5ec, 0x006e8cbc);
    text_line(frame, "Message of the day", k_font_body, 0, 44, k_authored_width, 28,
              k_ice, _text_justification_center, true);

    wchar_t title[GUIDE_LABEL * 2], body[GUIDE_TEXT];
    to_wide(view->panes[0].title, title, GUIDE_LABEL * 2, false);
    to_wide(view->panes[0].body, body, GUIDE_TEXT, false);
    s_frame heading = *frame;
    const float title_width = text_width(frame, title, k_font_title);
    if (title_width > 904.0f)
        heading.text_scale *= 904.0f / title_width;

    // Fit the actual font metrics. Long announcements get a smaller banner before the body font changes.
    IDirect3DTexture9 *art = startup_motd_art();
    const float room = art ? 252.0f : 372.0f;
    float width, height;
    long font = k_font_heading;
    measure(frame, body, font, 896, &width, &height);
    if (height > room || width > 900) {
        font = k_font_body;
        measure(frame, body, font, 896, &width, &height);
    }
    if (height > room || width > 900) {
        font = k_font_small;
        measure(frame, body, font, 896, &width, &height);
    }
    s_frame content = *frame;
    if (height > room || width > 900) {
        const float vertical = height > room ? room / height : 1.0f;
        const float horizontal = width > 900 ? 896.0f / width : 1.0f;
        content.text_scale *= vertical < horizontal ? vertical : horizontal;
        measure(&content, body, font, 896, &width, &height);
    }
    if (height < k_line_body)
        height = k_line_body;
    if (height > room)
        height = room;
    const float art_height = !art ? 0.0f : height < 110.0f ? 254.0f : 364.0f - height;
    const float art_width = art_height * (476.0f / 190.0f);
    float y = 318.0f - (62.0f + height + (art ? art_height + 20.0f : 0.0f)) * 0.5f;
    text(&heading, title, k_font_title, 120, y, 1032, y + 52, k_hilite, _text_justification_center, false);
    y += 62;
    if (art) {
        const float x0 = cx - art_width * 0.5f, x1 = cx + art_width * 0.5f;
        draw_guide_picture(frame, art, cx, y + art_height * 0.5f, art_width, art_height, 0xffffffff);
        outline(frame, x0 - 1, y - 1, x1 + 1, y + art_height + 1, k_card_border);
        draw_card_brackets(frame, x0, y, x1, y + art_height);
        y += art_height + 20;
    }
    text(&content, body, font, 128, y, 1024, y + height + 8, k_white, _text_justification_center, true);

    focus_bar(frame, cx - 140, 555, cx + 140, 597, focus_pulse(frame->now), 1.0f);
    draw_prompt(frame, port_input_last_source_is_kbm() != 0, _ui_character_a_button, "Continue",
                cx, 576, k_white, true);
    if (interactive)
        add_hit(frame, cx - 140, 555, cx + 140, 597, GUIDE_TARGET_ACCEPT, -1, -1);
}
