#include "trusted_prompt.h"

#include <cairo.h>
#include <drm_fourcc.h>
#include <pango/pangocairo.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/types/wlr_buffer.h>

struct trusted_prompt {
    struct caller_rules *rules;
    bool showing;
    struct prompt_request current;
    uint64_t shown_at;
    size_t focus;
    struct prompt_request waiting[PROMPT_MAX_WAITING];
    size_t waiting_count;
};

struct trusted_prompt *trusted_prompt_create(struct caller_rules *rules) {
    if (!rules) return NULL;
    struct trusted_prompt *prompt = calloc(1, sizeof(*prompt));
    if (prompt) prompt->rules = rules;
    return prompt;
}

void trusted_prompt_destroy(struct trusted_prompt *prompt) {
    if (!prompt) return;
    trusted_prompt_refuse_all(prompt);
    free(prompt);
}

static void finish(const struct prompt_request *request, bool allowed) {
    // Copy first: the callback may submit a new question and reuse the slot.
    const struct prompt_request copy = *request;
    if (copy.done) copy.done(copy.token, allowed);
}

static bool same_question(const struct prompt_request *a, const struct prompt_request *b) {
    return a->call == b->call && strcmp(a->caller.exe, b->caller.exe) == 0;
}

// Shows the next waiting question that still needs the person; answers the others from the rules.
static void advance(struct trusted_prompt *prompt, uint64_t now_ms) {
    prompt->showing = false;
    while (prompt->waiting_count) {
        struct prompt_request next = prompt->waiting[0];
        memmove(&prompt->waiting[0], &prompt->waiting[1], (prompt->waiting_count - 1) * sizeof(prompt->waiting[0]));
        prompt->waiting_count--;
        const enum caller_verdict verdict = caller_rules_decide(prompt->rules, &next.caller, next.call);
        if (verdict == VERDICT_ASK) {
            prompt->current = next;
            prompt->shown_at = now_ms;
            prompt->focus = 0;
            prompt->showing = true;
            return;
        }
        finish(&next, verdict == VERDICT_ALLOW);
    }
}

bool trusted_prompt_submit(struct trusted_prompt *prompt, const struct prompt_request *request, uint64_t now_ms) {
    if (!prompt || !request) return false;
    if (request->caller.exe[0] == '\0' || (int)request->call < 0 || request->call >= CALL_COUNT) {
        finish(request, false);
        return false;
    }
    bool duplicate = prompt->showing && same_question(&prompt->current, request);
    for (size_t i = 0; !duplicate && i < prompt->waiting_count; i++) {
        duplicate = same_question(&prompt->waiting[i], request);
    }
    if (duplicate || prompt->waiting_count >= PROMPT_MAX_WAITING) {
        finish(request, false);
        return false;
    }
    prompt->waiting[prompt->waiting_count++] = *request;
    prompt->waiting[prompt->waiting_count - 1].detail[PROMPT_DETAIL_MAX - 1] = '\0';
    if (!prompt->showing) advance(prompt, now_ms);
    return true;
}

const struct prompt_request *trusted_prompt_current(const struct trusted_prompt *prompt) {
    return prompt && prompt->showing ? &prompt->current : NULL;
}

size_t trusted_prompt_waiting(const struct trusted_prompt *prompt) {
    return prompt ? prompt->waiting_count : 0;
}

size_t trusted_prompt_button_count(const struct trusted_prompt *prompt) {
    if (!prompt || !prompt->showing) return 0;
    return caller_call_allows_always(prompt->current.call) ? 3 : 2;
}

enum prompt_button trusted_prompt_button(const struct trusted_prompt *prompt, size_t index) {
    return index < trusted_prompt_button_count(prompt) ? (enum prompt_button)index : PROMPT_DENY;
}

size_t trusted_prompt_focus(const struct trusted_prompt *prompt) {
    return prompt && prompt->showing ? prompt->focus : 0;
}

void trusted_prompt_move_focus(struct trusted_prompt *prompt, int step) {
    const size_t count = trusted_prompt_button_count(prompt);
    if (!count) return;
    long next = ((long)prompt->focus + step) % (long)count;
    if (next < 0) next += (long)count;
    prompt->focus = (size_t)next;
}

void trusted_prompt_answer(struct trusted_prompt *prompt, enum prompt_button button, uint64_t now_ms) {
    if (!prompt || !prompt->showing) return;
    const struct prompt_request answered = prompt->current;
    enum caller_answer answer = ANSWER_DENY;
    if (button == PROMPT_ALLOW_ONCE) {
        answer = ANSWER_ALLOW_ONCE;
    } else if (button == PROMPT_ALLOW_ALWAYS) {
        answer = caller_call_allows_always(answered.call) ? ANSWER_ALLOW_ALWAYS : ANSWER_ALLOW_ONCE;
    }
    caller_rules_record(prompt->rules, &answered.caller, answered.call, answer);
    prompt->showing = false;
    finish(&answered, answer != ANSWER_DENY);
    if (!prompt->showing) advance(prompt, now_ms);
}

bool trusted_prompt_tick(struct trusted_prompt *prompt, uint64_t now_ms) {
    if (!prompt || !prompt->showing || now_ms - prompt->shown_at < PROMPT_TIMEOUT_MS) return false;
    trusted_prompt_answer(prompt, PROMPT_DENY, now_ms);
    return true;
}

int trusted_prompt_seconds_left(const struct trusted_prompt *prompt, uint64_t now_ms) {
    if (!prompt || !prompt->showing) return 0;
    const uint64_t elapsed = now_ms - prompt->shown_at;
    if (elapsed >= PROMPT_TIMEOUT_MS) return 0;
    return (int)((PROMPT_TIMEOUT_MS - elapsed + 999) / 1000);
}

void trusted_prompt_refuse_all(struct trusted_prompt *prompt) {
    if (!prompt) return;
    while (prompt->showing || prompt->waiting_count) {
        struct prompt_request request;
        if (prompt->showing) {
            request = prompt->current;
            prompt->showing = false;
        } else {
            request = prompt->waiting[0];
            memmove(&prompt->waiting[0], &prompt->waiting[1],
                (prompt->waiting_count - 1) * sizeof(prompt->waiting[0]));
            prompt->waiting_count--;
        }
        finish(&request, false);
    }
}

const char *trusted_prompt_call_text(enum caller_call call) {
    switch (call) {
    case CALL_SHORTCUT_FOREIGN: return "wants to change a keyboard shortcut that belongs to another program.";
    case CALL_INHIBIT_LONG: return "wants to keep the computer awake for a long time.";
    case CALL_ENVIRONMENT: return "wants to start or share something in a container or environment.";
    case CALL_DISPLAY: return "wants to change your displays.";
    case CALL_BLOCK_SHORTCUTS: return "wants to switch off every keyboard shortcut, including the lock key.";
    case CALL_COUNT: break;
    }
    return "wants to make a privileged call.";
}

#define PROMPT_MIN_WIDTH 300
#define PROMPT_MAX_WIDTH 520
#define PROMPT_HEIGHT 260
#define PROMPT_BUTTON_Y 206
#define PROMPT_BUTTON_HEIGHT 36
#define PROMPT_MARGIN 20
#define PROMPT_GAP 10

bool trusted_prompt_layout(size_t button_count, int width, struct prompt_layout *out) {
    if (!out || button_count < 2 || button_count > PROMPT_BUTTON_COUNT || width < PROMPT_MIN_WIDTH
            || width > PROMPT_MAX_WIDTH) return false;
    memset(out, 0, sizeof(*out));
    out->width = width;
    out->height = PROMPT_HEIGHT;
    out->button_count = button_count;
    const int inner = width - 2 * PROMPT_MARGIN - (int)(button_count - 1) * PROMPT_GAP;
    const int each = inner / (int)button_count;
    for (size_t i = 0; i < button_count; i++) {
        out->buttons[i] = (struct prompt_box){
            PROMPT_MARGIN + (int)i * (each + PROMPT_GAP), PROMPT_BUTTON_Y, each, PROMPT_BUTTON_HEIGHT};
    }
    return true;
}

int trusted_prompt_hit(const struct prompt_layout *layout, double x, double y) {
    if (!layout) return -1;
    for (size_t i = 0; i < layout->button_count; i++) {
        const struct prompt_box *b = &layout->buttons[i];
        if (x >= b->x && x < b->x + b->width && y >= b->y && y < b->y + b->height) return (int)i;
    }
    return -1;
}

struct prompt_image {
    struct wlr_buffer buffer;
    cairo_surface_t *surface;
};

static void image_destroy(struct wlr_buffer *buffer) {
    struct prompt_image *image = (struct prompt_image *)buffer;
    cairo_surface_destroy(image->surface);
    free(image);
}

static bool image_access(struct wlr_buffer *buffer, uint32_t flags, void **data, uint32_t *format, size_t *stride) {
    struct prompt_image *image = (struct prompt_image *)buffer;
    if (flags & WLR_BUFFER_DATA_PTR_ACCESS_WRITE) return false;
    *data = cairo_image_surface_get_data(image->surface);
    *format = DRM_FORMAT_ARGB8888;
    *stride = cairo_image_surface_get_stride(image->surface);
    return true;
}

static void image_end_access(struct wlr_buffer *buffer) {
    (void)buffer;
}

static const struct wlr_buffer_impl image_impl = {
    .destroy = image_destroy,
    .begin_data_ptr_access = image_access,
    .end_data_ptr_access = image_end_access,
};

// Draws text as plain characters: no markup, no control or direction-override characters, bounded length. Paths
// come from the system, but they are still chosen by whoever named the file.
static void text(cairo_t *cr, PangoLayout *layout, const char *value, const char *font_name, int x, int y, int width,
        int lines, PangoEllipsizeMode ellipsize) {
    char *utf8 = g_utf8_make_valid(value ? value : "", (gssize)strnlen(value ? value : "", 512));
    GString *clean = g_string_new(NULL);
    for (const char *p = utf8; *p; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        if (g_unichar_iscntrl(c) || (c >= 0x202a && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069)
                || c == 0x200e || c == 0x200f || c == 0x061c) continue;
        g_string_append_unichar(clean, c);
    }
    PangoFontDescription *font = pango_font_description_from_string(font_name);
    pango_layout_set_font_description(layout, font);
    pango_font_description_free(font);
    pango_layout_set_text(layout, clean->str, -1);
    pango_layout_set_width(layout, width * PANGO_SCALE);
    pango_layout_set_ellipsize(layout, ellipsize);
    pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
    pango_layout_set_height(layout, lines > 1 ? -lines : -1);
    pango_layout_set_single_paragraph_mode(layout, lines <= 1);
    cairo_move_to(cr, x, y);
    pango_cairo_show_layout(cr, layout);
    g_string_free(clean, TRUE);
    g_free(utf8);
}

static const char *button_label(enum prompt_button button) {
    switch (button) {
    case PROMPT_ALLOW_ONCE: return "Allow once";
    case PROMPT_ALLOW_ALWAYS: return "Allow always";
    default: return "Deny";
    }
}

struct wlr_buffer *trusted_prompt_render(const struct trusted_prompt *prompt, const struct prompt_layout *layout,
        uint64_t now_ms, double scale) {
    const struct prompt_request *request = trusted_prompt_current(prompt);
    if (!request || !layout || layout->button_count != trusted_prompt_button_count(prompt)
            || layout->width < PROMPT_MIN_WIDTH || layout->width > PROMPT_MAX_WIDTH || scale < 1 || scale > 3) {
        return NULL;
    }
    const int width = layout->width, height = layout->height;
    const int pw = (int)(width * scale + 0.5), ph = (int)(height * scale + 0.5);
    struct prompt_image *image = calloc(1, sizeof(*image));
    if (!image) return NULL;
    image->surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
    if (cairo_surface_status(image->surface) != CAIRO_STATUS_SUCCESS) {
        image_destroy(&image->buffer);
        return NULL;
    }
    cairo_t *cr = cairo_create(image->surface);
    cairo_scale(cr, scale, scale);
    PangoLayout *pango = pango_cairo_create_layout(cr);

    cairo_set_source_rgb(cr, 0.07, 0.08, 0.13);
    cairo_paint(cr);
    // A thick border in a colour no window decoration uses, so the prompt is recognisable as the system's own.
    cairo_set_line_width(cr, 3);
    cairo_rectangle(cr, 1.5, 1.5, width - 3, height - 3);
    cairo_set_source_rgb(cr, 0.93, 0.66, 0.20);
    cairo_stroke(cr);

    const int text_width = width - 2 * PROMPT_MARGIN;
    cairo_set_source_rgb(cr, 0.96, 0.96, 0.99);
    text(cr, pango, "Allow this program?", "Sans Bold 14", PROMPT_MARGIN, 16, text_width, 1, PANGO_ELLIPSIZE_END);

    const char *slash = strrchr(request->caller.exe, '/');
    const char *name = slash && slash[1] ? slash + 1 : request->caller.exe;
    text(cr, pango, name, "Sans Bold 12", PROMPT_MARGIN, 50, text_width, 1, PANGO_ELLIPSIZE_END);
    cairo_set_source_rgb(cr, 0.78, 0.78, 0.88);
    text(cr, pango, request->caller.exe, "Monospace 9", PROMPT_MARGIN, 74, text_width, 1, PANGO_ELLIPSIZE_MIDDLE);

    cairo_set_source_rgb(cr, 0.96, 0.96, 0.99);
    text(cr, pango, trusted_prompt_call_text(request->call), "Sans 11", PROMPT_MARGIN, 100, text_width, 2,
        PANGO_ELLIPSIZE_END);
    if (request->detail[0]) {
        cairo_set_source_rgb(cr, 0.83, 0.82, 0.93);
        text(cr, pango, request->detail, "Sans 10", PROMPT_MARGIN, 146, text_width, 1, PANGO_ELLIPSIZE_END);
    }
    char countdown[64];
    snprintf(countdown, sizeof(countdown), "Refused in %d s if you do nothing",
        trusted_prompt_seconds_left(prompt, now_ms));
    cairo_set_source_rgb(cr, 0.83, 0.82, 0.93);
    text(cr, pango, countdown, "Sans 9", PROMPT_MARGIN, 172, text_width, 1, PANGO_ELLIPSIZE_END);

    for (size_t i = 0; i < layout->button_count; i++) {
        const struct prompt_box *b = &layout->buttons[i];
        const bool focused = i == trusted_prompt_focus(prompt);
        cairo_rectangle(cr, b->x, b->y, b->width, b->height);
        if (focused) {
            cairo_set_source_rgb(cr, 0.30, 0.28, 0.57);
        } else {
            cairo_set_source_rgb(cr, 0.15, 0.16, 0.24);
        }
        cairo_fill(cr);
        if (focused) {
            cairo_set_line_width(cr, 2);
            cairo_rectangle(cr, b->x + 1, b->y + 1, b->width - 2, b->height - 2);
            cairo_set_source_rgb(cr, 0.84, 0.80, 1);
            cairo_stroke(cr);
        }
        cairo_set_source_rgb(cr, 0.96, 0.96, 0.99);
        PangoFontDescription *font = pango_font_description_from_string("Sans 11");
        pango_layout_set_font_description(pango, font);
        pango_font_description_free(font);
        pango_layout_set_height(pango, -1);
        pango_layout_set_single_paragraph_mode(pango, TRUE);
        pango_layout_set_text(pango, button_label(trusted_prompt_button(prompt, i)), -1);
        pango_layout_set_width(pango, -1);
        int lw = 0, lh = 0;
        pango_layout_get_pixel_size(pango, &lw, &lh);
        cairo_move_to(cr, b->x + (b->width - lw) / 2.0, b->y + (b->height - lh) / 2.0);
        pango_cairo_show_layout(cr, pango);
    }

    g_object_unref(pango);
    cairo_destroy(cr);
    cairo_surface_flush(image->surface);
    wlr_buffer_init(&image->buffer, &image_impl, pw, ph);
    return &image->buffer;
}
