// SPDX-License-Identifier: GPL-3.0-only
#include "effects_gl.h"

#include <string.h>

#include <wlr/render/wlr_renderer.h>
#include <wlr/util/log.h>

#ifdef MYTOP_HAVE_GLES
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <wlr/render/egl.h>
#include <wlr/render/gles2.h>

bool effects_gl_available(struct wlr_renderer *renderer) {
    return renderer && wlr_renderer_is_gles2(renderer);
}

bool effects_gl_begin(struct wlr_renderer *renderer, struct effects_gl_context *saved) {
    memset(saved, 0, sizeof(*saved));
    if (!effects_gl_available(renderer)) return false;
    struct wlr_egl *egl = wlr_gles2_renderer_get_egl(renderer);
    if (!egl) return false;
    const EGLDisplay display = wlr_egl_get_display(egl);
    const EGLContext context = wlr_egl_get_context(egl);
    saved->display = eglGetCurrentDisplay();
    saved->context = eglGetCurrentContext();
    saved->draw = eglGetCurrentSurface(EGL_DRAW);
    saved->read = eglGetCurrentSurface(EGL_READ);
    saved->own_display = display;
    if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context)) return false;
    saved->entered = true;
    return true;
}

void effects_gl_end(struct effects_gl_context *saved) {
    if (!saved->entered) return;
    if (saved->context != EGL_NO_CONTEXT) {
        eglMakeCurrent((EGLDisplay)saved->display, (EGLSurface)saved->draw, (EGLSurface)saved->read,
            (EGLContext)saved->context);
    } else {
        eglMakeCurrent((EGLDisplay)saved->own_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }
    saved->entered = false;
}

static GLuint compile(GLenum type, const char *const *sources, int count) {
    GLuint shader = glCreateShader(type);
    if (!shader) return 0;
    glShaderSource(shader, count, sources, NULL);
    glCompileShader(shader);
    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = {0};
        glGetShaderInfoLog(shader, sizeof(log) - 1, NULL, log);
        wlr_log(WLR_ERROR, "Effects shader didn't compile: %s", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

unsigned int effects_gl_program(const char *vertex, const char *const *fragment_parts, int fragment_count) {
    const char *vertex_parts[] = {vertex};
    const GLuint vs = compile(GL_VERTEX_SHADER, vertex_parts, 1);
    const GLuint fs = compile(GL_FRAGMENT_SHADER, fragment_parts, fragment_count);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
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
        wlr_log(WLR_ERROR, "Effects shader didn't link");
        glDeleteProgram(id);
        return 0;
    }
    return id;
}

unsigned int effects_gl_buffer_fbo(struct wlr_renderer *renderer, struct wlr_buffer *buffer) {
    return effects_gl_available(renderer) ? wlr_gles2_renderer_get_buffer_fbo(renderer, buffer) : 0;
}

bool effects_gl_texture(struct wlr_texture *texture, unsigned int *target, unsigned int *name) {
    if (!texture || !wlr_texture_is_gles2(texture)) return false;
    struct wlr_gles2_texture_attribs attribs;
    wlr_gles2_texture_get_attribs(texture, &attribs);
    *target = attribs.target;
    *name = attribs.tex;
    return true;
}

bool effects_gl_target_external(unsigned int target) {
    return target == GL_TEXTURE_EXTERNAL_OES;
}

#else

bool effects_gl_available(struct wlr_renderer *renderer) {
    (void)renderer;
    return false;
}

bool effects_gl_begin(struct wlr_renderer *renderer, struct effects_gl_context *saved) {
    (void)renderer;
    memset(saved, 0, sizeof(*saved));
    return false;
}

void effects_gl_end(struct effects_gl_context *saved) {
    (void)saved;
}

unsigned int effects_gl_program(const char *vertex, const char *const *fragment_parts, int fragment_count) {
    (void)vertex;
    (void)fragment_parts;
    (void)fragment_count;
    return 0;
}

unsigned int effects_gl_buffer_fbo(struct wlr_renderer *renderer, struct wlr_buffer *buffer) {
    (void)renderer;
    (void)buffer;
    return 0;
}

bool effects_gl_texture(struct wlr_texture *texture, unsigned int *target, unsigned int *name) {
    (void)texture;
    (void)target;
    (void)name;
    return false;
}

bool effects_gl_target_external(unsigned int target) {
    (void)target;
    return false;
}

#endif
