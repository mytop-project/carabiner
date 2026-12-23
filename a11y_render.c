// SPDX-License-Identifier: GPL-3.0-only
#include "a11y_render.h"

#include <stdlib.h>
#include <string.h>

#include <wayland-server-core.h>
#include <wlr/render/allocator.h>
#include <wlr/render/drm_format_set.h>
#include <wlr/render/pass.h>
#include <wlr/render/swapchain.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/render/wlr_texture.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/util/log.h>

#ifdef MYTOP_HAVE_GLES
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <wlr/render/egl.h>
#include <wlr/render/gles2.h>
#endif

struct output_state {
    struct wl_list link;
    struct a11y_render *render;
    struct wlr_output *output;
    struct wl_listener destroy;
    bool software_cursor, render_locked, active;
    struct wlr_buffer *copy;
    struct wlr_texture *copy_texture;
    int width, height;
};

struct program {
    bool tried, ok;
    unsigned int id;
    int pos, tex, to_logical_x, to_logical_y, to_buffer_x, to_buffer_y;
    int zoom_on, source, lens_on, lens, lens_zoom, lens_frame;
    int color_on, matrix, invert_on, tint;
};

struct a11y_render {
    struct wlr_renderer *renderer;
    struct wlr_allocator *allocator;
    bool available;
    struct wl_list outputs;   // output_state.link
    struct program plain, external;
};

static void drop_copy(struct output_state *state) {
    if (state->copy_texture) wlr_texture_destroy(state->copy_texture);
    if (state->copy) wlr_buffer_drop(state->copy);
    state->copy_texture = NULL;
    state->copy = NULL;
    state->width = state->height = 0;
}

static void output_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct output_state *state = wl_container_of(listener, state, destroy);
    drop_copy(state);
    wl_list_remove(&state->destroy.link);
    wl_list_remove(&state->link);
    free(state);
}

static struct output_state *state_for(struct a11y_render *render, struct wlr_output *output, bool create) {
    struct output_state *state;
    wl_list_for_each(state, &render->outputs, link) {
        if (state->output == output) return state;
    }
    if (!create) return NULL;
    state = calloc(1, sizeof(*state));
    if (!state) return NULL;
    state->render = render;
    state->output = output;
    state->destroy.notify = output_destroyed;
    wl_signal_add(&output->events.destroy, &state->destroy);
    wl_list_insert(&render->outputs, &state->link);
    return state;
}

static void set_locks(struct output_state *state, bool software_cursor, bool render_lock) {
    if (state->software_cursor != software_cursor) {
        wlr_output_lock_software_cursors(state->output, software_cursor);
        state->software_cursor = software_cursor;
    }
    if (state->render_locked != render_lock) {
        // Direct scan-out would hand the display a client's buffer we must not draw into.
        wlr_output_lock_attach_render(state->output, render_lock);
        state->render_locked = render_lock;
    }
}

struct a11y_render *a11y_render_create(struct wlr_renderer *renderer, struct wlr_allocator *allocator) {
    struct a11y_render *render = calloc(1, sizeof(*render));
    if (!render) return NULL;
    render->renderer = renderer;
    render->allocator = allocator;
    wl_list_init(&render->outputs);
#ifdef MYTOP_HAVE_GLES
    render->available = renderer && allocator && wlr_renderer_is_gles2(renderer);
#endif
    if (!render->available) {
        wlr_log(WLR_INFO, "Zoom, invert and colour correction need the GLES2 renderer; they are off");
    }
    return render;
}

void a11y_render_destroy(struct a11y_render *render) {
    if (!render) return;
    struct output_state *state, *next;
    wl_list_for_each_safe(state, next, &render->outputs, link) {
        set_locks(state, false, false);
        drop_copy(state);
        wl_list_remove(&state->destroy.link);
        wl_list_remove(&state->link);
        free(state);
    }
    free(render);
}

bool a11y_render_available(const struct a11y_render *render) {
    return render && render->available;
}

bool a11y_render_wants(struct a11y_render *render, struct wlr_scene_output *view, struct wlr_output *output,
        const struct a11y_frame *frame) {
    if (!render || !render->available || !view || !output) return false;
    struct output_state *state = state_for(render, output, frame->active);
    if (!state) return false;
    if (frame->active) {
        set_locks(state, frame->software_cursor, true);
        state->active = true;
        return true;
    }
    if (state->active) {
        // The effect just ended: hardware pointer and scan-out back, and redraw everything once,
        // because the swapchain's older buffers still hold post-processed frames.
        set_locks(state, false, false);
        drop_copy(state);
        state->active = false;
        wlr_damage_ring_add_whole(&view->damage_ring);
    }
    return false;
}

#ifdef MYTOP_HAVE_GLES

static const char vertex_source[] =
    "attribute vec2 pos;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    v_uv = pos;\n"
    "    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

static const char fragment_body[] =
    "varying vec2 v_uv;\n"
    "uniform vec3 to_logical_x, to_logical_y, to_buffer_x, to_buffer_y;\n"
    "uniform float zoom_on;\n"
    "uniform vec4 source;\n"
    "uniform float lens_on;\n"
    "uniform vec4 lens;\n"
    "uniform float lens_zoom;\n"
    "uniform vec2 lens_frame;\n"
    "uniform float color_on;\n"
    "uniform mat3 matrix;\n"
    "uniform float invert_on;\n"
    "uniform vec4 tint;\n"
    "vec3 to_linear(vec3 c) {\n"
    "    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c));\n"
    "}\n"
    "vec3 to_srgb(vec3 c) {\n"
    "    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));\n"
    "}\n"
    "void main() {\n"
    "    vec3 b = vec3(v_uv, 1.0);\n"
    "    vec2 l = vec2(dot(to_logical_x, b), dot(to_logical_y, b));\n"
    "    bool on_frame = false;\n"
    "    if (zoom_on > 0.5) l = source.xy + l * source.zw;\n"
    "    if (lens_on > 0.5) {\n"
    "        vec2 lo = lens.xy;\n"
    "        vec2 hi = lens.xy + lens.zw;\n"
    "        if (l.x >= lo.x && l.y >= lo.y && l.x < hi.x && l.y < hi.y) {\n"
    "            vec2 near_lo = l - lo;\n"
    "            vec2 near_hi = hi - l;\n"
    "            on_frame = near_lo.x < lens_frame.x || near_lo.y < lens_frame.y\n"
    "                || near_hi.x < lens_frame.x || near_hi.y < lens_frame.y;\n"
    "            vec2 c = lens.xy + lens.zw * 0.5;\n"
    "            l = c + (l - c) / lens_zoom;\n"
    "        }\n"
    "    }\n"
    "    vec3 l3 = vec3(l, 1.0);\n"
    "    vec2 s = vec2(dot(to_buffer_x, l3), dot(to_buffer_y, l3));\n"
    "    vec4 color = texture2D(tex, s);\n"
    "    if (on_frame) color = vec4(0.11, 0.12, 0.13, 1.0);\n"
    "    vec3 rgb = color.rgb;\n"
    "    if (color_on > 0.5) rgb = to_srgb(clamp(matrix * to_linear(rgb), 0.0, 1.0));\n"
    "    if (invert_on > 0.5) rgb = vec3(color.a) - rgb;\n"
    "    rgb = mix(rgb, tint.rgb * color.a, tint.a);\n"
    "    gl_FragColor = vec4(rgb, color.a);\n"
    "}\n";

static unsigned int compile(GLenum type, const char *const *sources, int count) {
    GLuint shader = glCreateShader(type);
    if (!shader) return 0;
    glShaderSource(shader, count, sources, NULL);
    glCompileShader(shader);
    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = {0};
        glGetShaderInfoLog(shader, sizeof(log) - 1, NULL, log);
        wlr_log(WLR_ERROR, "Accessibility shader didn't compile: %s", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static bool build_program(struct program *program, bool external) {
    if (program->tried) return program->ok;
    program->tried = true;
    const char *header = external
        ? "#extension GL_OES_EGL_image_external : require\nprecision highp float;\nuniform samplerExternalOES tex;\n"
        : "precision highp float;\nuniform sampler2D tex;\n";
    const char *vertex[] = {vertex_source};
    const char *fragment[] = {header, fragment_body};
    const GLuint vs = compile(GL_VERTEX_SHADER, vertex, 1);
    const GLuint fs = compile(GL_FRAGMENT_SHADER, fragment, 2);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return false;
    }
    const GLuint id = glCreateProgram();
    glAttachShader(id, vs);
    glAttachShader(id, fs);
    glBindAttribLocation(id, 0, "pos");
    glLinkProgram(id);
    glDetachShader(id, vs);
    glDetachShader(id, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = GL_FALSE;
    glGetProgramiv(id, GL_LINK_STATUS, &ok);
    if (!ok) {
        wlr_log(WLR_ERROR, "Accessibility shader didn't link");
        glDeleteProgram(id);
        return false;
    }
    program->id = id;
    program->pos = 0;
    program->tex = glGetUniformLocation(id, "tex");
    program->to_logical_x = glGetUniformLocation(id, "to_logical_x");
    program->to_logical_y = glGetUniformLocation(id, "to_logical_y");
    program->to_buffer_x = glGetUniformLocation(id, "to_buffer_x");
    program->to_buffer_y = glGetUniformLocation(id, "to_buffer_y");
    program->zoom_on = glGetUniformLocation(id, "zoom_on");
    program->source = glGetUniformLocation(id, "source");
    program->lens_on = glGetUniformLocation(id, "lens_on");
    program->lens = glGetUniformLocation(id, "lens");
    program->lens_zoom = glGetUniformLocation(id, "lens_zoom");
    program->lens_frame = glGetUniformLocation(id, "lens_frame");
    program->color_on = glGetUniformLocation(id, "color_on");
    program->matrix = glGetUniformLocation(id, "matrix");
    program->invert_on = glGetUniformLocation(id, "invert_on");
    program->tint = glGetUniformLocation(id, "tint");
    program->ok = true;
    return true;
}

static bool ensure_copy(struct a11y_render *render, struct output_state *state, int width, int height) {
    if (state->copy && state->width == width && state->height == height) return true;
    drop_copy(state);
    struct wlr_swapchain *swapchain = state->output->swapchain;
    if (!swapchain) return false;
    state->copy = wlr_allocator_create_buffer(render->allocator, width, height, &swapchain->format);
    if (!state->copy) return false;
    state->copy_texture = wlr_texture_from_buffer(render->renderer, state->copy);
    if (!state->copy_texture) {
        drop_copy(state);
        return false;
    }
    state->width = width;
    state->height = height;
    return true;
}

// Draws `frame` into `target`, reading the scene's frame from `state->copy`.
static bool post_process(struct a11y_render *render, struct output_state *state, struct wlr_buffer *target,
        const struct a11y_frame *frame) {
    const int width = target->width, height = target->height;
    if (width <= 0 || height <= 0 || !ensure_copy(render, state, width, height)) return false;

    // 1. Copy the scene's frame with wlroots' own renderer.
    struct wlr_texture *scene = wlr_texture_from_buffer(render->renderer, target);
    if (!scene) return false;
    struct wlr_render_pass *pass = wlr_renderer_begin_buffer_pass(render->renderer, state->copy, NULL);
    if (!pass) {
        wlr_texture_destroy(scene);
        return false;
    }
    wlr_render_pass_add_texture(pass, &(struct wlr_render_texture_options){
        .texture = scene,
        .dst_box = {0, 0, width, height},
        .blend_mode = WLR_RENDER_BLEND_MODE_NONE,
    });
    const bool copied = wlr_render_pass_submit(pass);
    wlr_texture_destroy(scene);
    if (!copied) return false;

    // 2. Draw it back through the shader, in wlroots' GL context.
    struct wlr_egl *egl = wlr_gles2_renderer_get_egl(render->renderer);
    if (!egl) return false;
    const EGLDisplay display = wlr_egl_get_display(egl);
    const EGLContext context = wlr_egl_get_context(egl);
    const EGLDisplay previous_display = eglGetCurrentDisplay();
    const EGLContext previous_context = eglGetCurrentContext();
    const EGLSurface previous_draw = eglGetCurrentSurface(EGL_DRAW);
    const EGLSurface previous_read = eglGetCurrentSurface(EGL_READ);
    if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context)) return false;

    bool ok = false;
    struct wlr_gles2_texture_attribs attribs;
    wlr_gles2_texture_get_attribs(state->copy_texture, &attribs);
    const bool external = attribs.target == GL_TEXTURE_EXTERNAL_OES;
    struct program *program = external ? &render->external : &render->plain;
    const GLuint fbo = wlr_gles2_renderer_get_buffer_fbo(render->renderer, target);
    if (fbo && build_program(program, external)) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, width, height);
        glDisable(GL_BLEND);
        glDisable(GL_SCISSOR_TEST);
        glUseProgram(program->id);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(attribs.target, attribs.tex);
        glTexParameteri(attribs.target, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(attribs.target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(attribs.target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(attribs.target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glUniform1i(program->tex, 0);
        glUniform3f(program->to_logical_x, frame->to_logical[0], frame->to_logical[1], frame->to_logical[2]);
        glUniform3f(program->to_logical_y, frame->to_logical[3], frame->to_logical[4], frame->to_logical[5]);
        glUniform3f(program->to_buffer_x, frame->to_buffer[0], frame->to_buffer[1], frame->to_buffer[2]);
        glUniform3f(program->to_buffer_y, frame->to_buffer[3], frame->to_buffer[4], frame->to_buffer[5]);
        glUniform1f(program->zoom_on, frame->zoom ? 1.0f : 0.0f);
        glUniform4f(program->source, frame->source[0], frame->source[1], frame->source[2], frame->source[3]);
        glUniform1f(program->lens_on, frame->lens ? 1.0f : 0.0f);
        glUniform4f(program->lens, frame->lens_rect[0], frame->lens_rect[1], frame->lens_rect[2], frame->lens_rect[3]);
        glUniform1f(program->lens_zoom, frame->lens_zoom > 0.0f ? frame->lens_zoom : 1.0f);
        glUniform2f(program->lens_frame, frame->lens_frame[0], frame->lens_frame[1]);
        glUniform1f(program->color_on, frame->color ? 1.0f : 0.0f);
        // GLES 2 takes column-major matrices only.
        const GLfloat columns[9] = {
            frame->matrix[0], frame->matrix[3], frame->matrix[6],
            frame->matrix[1], frame->matrix[4], frame->matrix[7],
            frame->matrix[2], frame->matrix[5], frame->matrix[8],
        };
        glUniformMatrix3fv(program->matrix, 1, GL_FALSE, columns);
        glUniform1f(program->invert_on, frame->invert ? 1.0f : 0.0f);
        glUniform4f(program->tint, frame->tint[0], frame->tint[1], frame->tint[2], frame->tint[3]);
        static const GLfloat quad[8] = {0, 0, 1, 0, 0, 1, 1, 1};
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
        glEnableVertexAttribArray(0);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glDisableVertexAttribArray(0);
        glBindTexture(attribs.target, 0);
        glUseProgram(0);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        // The display reads this buffer next: make sure the GPU is done with it.
        glFinish();
        ok = glGetError() == GL_NO_ERROR;
    }
    if (previous_context != EGL_NO_CONTEXT) {
        eglMakeCurrent(previous_display, previous_draw, previous_read, previous_context);
    } else {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }
    return ok;
}

#else

static bool post_process(struct a11y_render *render, struct output_state *state, struct wlr_buffer *target,
        const struct a11y_frame *frame) {
    (void)render;
    (void)state;
    (void)target;
    (void)frame;
    return false;
}

#endif

bool a11y_render_commit(struct a11y_render *render, struct wlr_scene_output *view, struct wlr_output *output,
        const struct a11y_frame *frame) {
    struct output_state *state = state_for(render, output, true);
    if (!state) return wlr_scene_output_commit(view, NULL);
    // Every pixel can change with zoom or colour, and older swapchain buffers hold other frames.
    wlr_damage_ring_add_whole(&view->damage_ring);
    struct wlr_output_state pending;
    wlr_output_state_init(&pending);
    bool ok = wlr_scene_output_build_state(view, &pending, NULL);
    if (ok && (pending.committed & WLR_OUTPUT_STATE_BUFFER) && pending.buffer) {
        if (!post_process(render, state, pending.buffer, frame)) {
            wlr_log(WLR_DEBUG, "Accessibility pass skipped a frame on %s", output->name);
        }
    }
    ok = ok && wlr_output_commit_state(output, &pending);
    wlr_output_state_finish(&pending);
    return ok;
}
