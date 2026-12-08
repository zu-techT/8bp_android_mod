#pragma once

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <dlfcn.h>
#include <cstdint>

namespace bp::hooks {

using EglSwapBuffersFn = EGLBoolean (*)(EGLDisplay dpy, EGLSurface surface);
inline EglSwapBuffersFn o_eglSwapBuffers = nullptr;

// Minimal GLES2 2D line renderer (no external ImGui dependency required)
inline GLuint g_prog = 0;
inline GLint g_pos_loc = -1;
inline GLint g_col_loc = -1;

inline void ensure_gl_program() {
    if (g_prog != 0) return;

    const char* vs_src =
        "attribute vec2 aPos;\n"
        "void main() { gl_Position = vec4(aPos, 0.0, 1.0); }\n";
    const char* fs_src =
        "precision mediump float;\n"
        "uniform vec4 uColor;\n"
        "void main() { gl_FragColor = uColor; }\n";

    auto compile = [](GLenum type, const char* src) -> GLuint {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        return s;
    };

    GLuint vs = compile(GL_VERTEX_SHADER, vs_src);
    GLuint fs = compile(GL_FRAGMENT_SHADER, fs_src);
    g_prog = glCreateProgram();
    glAttachShader(g_prog, vs);
    glAttachShader(g_prog, fs);
    glLinkProgram(g_prog);
    glDeleteShader(vs);
    glDeleteShader(fs);

    g_pos_loc = glGetAttribLocation(g_prog, "aPos");
    g_col_loc = glGetUniformLocation(g_prog, "uColor");
}

inline void draw_ndc_line(float x1, float y1, float x2, float y2, float r, float g, float b, float a) {
    ensure_gl_program();
    if (g_prog == 0 || g_pos_loc < 0) return;

    GLint prev_prog = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &prev_prog);

    glUseProgram(g_prog);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    const float verts[4] = {x1, y1, x2, y2};
    glEnableVertexAttribArray(static_cast<GLuint>(g_pos_loc));
    glVertexAttribPointer(static_cast<GLuint>(g_pos_loc), 2, GL_FLOAT, GL_FALSE, 0, verts);
    glUniform4f(g_col_loc, r, g, b, a);
    glLineWidth(3.0f);
    glDrawArrays(GL_LINES, 0, 2);
    glDisableVertexAttribArray(static_cast<GLuint>(g_pos_loc));

    glUseProgram(static_cast<GLuint>(prev_prog));
}

} // namespace bp::hooks
