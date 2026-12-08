#pragma once

#include "../config/offsets.hpp"
#include "../features/game_state.hpp"
#include "../math/pool_physics.hpp"
#include "../memory/safe_mem.hpp"

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <android/log.h>
#include <dlfcn.h>
#include <elf.h>
#include <sys/mman.h>
#include <unistd.h>
#include <cstdint>
#include <cstring>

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

inline uintptr_t g_target_base = 0;
inline size_t g_target_size = 0;
inline bool g_logged_scene = false;
inline void* g_gm_class = nullptr;

inline void* find_game_manager_in_scene(void* scene, void* gm_cls) {
    if (!scene || !gm_cls) return nullptr;
    auto* base_ptr = reinterpret_cast<uintptr_t*>(scene);
    // Check direct child pointers inside CCScene (0x00..0x200)
    for (size_t i = 0; i < 64; ++i) {
        uintptr_t candidate = base_ptr[i];
        if (!mem::is_plausible_ptr(candidate)) continue;
        uintptr_t isa = *reinterpret_cast<uintptr_t*>(candidate);
        if (isa == reinterpret_cast<uintptr_t>(gm_cls)) {
            return reinterpret_cast<void*>(candidate);
        }
    }
    return nullptr;
}

inline EGLBoolean hk_eglSwapBuffers(EGLDisplay dpy, EGLSurface surface) {
    // Draw subtle top-center indicator line confirming active GLES2 hook
    draw_ndc_line(-0.15f, 0.92f, 0.15f, 0.92f, 0.0f, 1.0f, 0.4f, 0.85f);

    if (g_target_base != 0 && !g_logged_scene) {
        g_logged_scene = true;
        using SharedManagerFn = void* (*)();
        using ObjcGetClassFn = void* (*)(const char*);
        auto fn_shared = reinterpret_cast<SharedManagerFn>(g_target_base + 0x3BDF3D4);
        auto get_cls = reinterpret_cast<ObjcGetClassFn>(g_target_base + *config::g_offsets.fn_objc_get_class);
        g_gm_class = get_cls("GameManager");
        void* scene = fn_shared();
        void* gm = find_game_manager_in_scene(scene, g_gm_class);
        void* table = nullptr;
        if (gm && config::g_offsets.table_ptr_offset) {
            table = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(gm) + *config::g_offsets.table_ptr_offset);
        }
        __android_log_print(ANDROID_LOG_INFO, "8bp_mod",
                            "scene=%p gm_cls=%p GameManager*=%p Table*=%p",
                            scene, g_gm_class, gm, table);
    }

    if (g_target_base != 0 && config::g_offsets.has_guideline_offsets()) {
        mem::ModuleInfo mod{g_target_base, g_target_size};
        if (auto snap = features::read_game_snapshot(mod)) {
            math::TableBounds bounds{-100.0, 100.0, -50.0, 50.0, {}};
            auto traj = math::compute_trajectory(
                snap->cue_pos,
                snap->cue_angle_rad,
                1.0,
                bounds,
                snap->balls,
                features::g_settings.cushion_bounces ? features::g_settings.max_bounces : 0);
            for (const auto& seg : traj.cue_segments) {
                draw_ndc_line(
                    static_cast<float>(seg.start.x / 100.0),
                    static_cast<float>(seg.start.y / 50.0),
                    static_cast<float>(seg.end.x / 100.0),
                    static_cast<float>(seg.end.y / 50.0),
                    0.0f, 1.0f, 0.4f, 0.9f);
            }
            if (traj.target_segment.has_value()) {
                draw_ndc_line(
                    static_cast<float>(traj.target_segment->start.x / 100.0),
                    static_cast<float>(traj.target_segment->start.y / 50.0),
                    static_cast<float>(traj.target_segment->end.x / 100.0),
                    static_cast<float>(traj.target_segment->end.y / 50.0),
                    1.0f, 0.85f, 0.0f, 0.9f);
            }
        }
    }

    return o_eglSwapBuffers ? o_eglSwapBuffers(dpy, surface) : EGL_FALSE;
}

inline bool install_egl_got_hook(uintptr_t module_base, size_t module_size = 0) {
    g_target_base = module_base;
    g_target_size = module_size;
    void* target = dlsym(RTLD_DEFAULT, "eglSwapBuffers");
    if (!target || module_base == 0) return false;

    const auto* ehdr = reinterpret_cast<const Elf64_Ehdr*>(module_base);
    if (std::memcmp(ehdr->e_ident, ELFMAG, SELFMAG) != 0) return false;

    const auto* phdr = reinterpret_cast<const Elf64_Phdr*>(module_base + ehdr->e_phoff);
    const Elf64_Dyn* dyn = nullptr;
    for (int i = 0; i < ehdr->e_phnum; ++i) {
        if (phdr[i].p_type == PT_DYNAMIC) {
            dyn = reinterpret_cast<const Elf64_Dyn*>(module_base + phdr[i].p_vaddr);
            break;
        }
    }
    if (!dyn) return false;

    uintptr_t jmprel = 0;
    size_t pltrelsz = 0;
    for (; dyn->d_tag != DT_NULL; ++dyn) {
        if (dyn->d_tag == DT_JMPREL) jmprel = module_base + dyn->d_un.d_ptr;
        else if (dyn->d_tag == DT_PLTRELSZ) pltrelsz = dyn->d_un.d_val;
    }
    if (!jmprel || !pltrelsz) return false;

    const size_t page_size = static_cast<size_t>(sysconf(_SC_PAGESIZE));
    const auto* rels = reinterpret_cast<const Elf64_Rela*>(jmprel);
    const size_t count = pltrelsz / sizeof(Elf64_Rela);
    for (size_t i = 0; i < count; ++i) {
        auto* got_slot = reinterpret_cast<void**>(module_base + rels[i].r_offset);
        if (*got_slot == target) {
            uintptr_t page = reinterpret_cast<uintptr_t>(got_slot) & ~(page_size - 1);
            mprotect(reinterpret_cast<void*>(page), page_size, PROT_READ | PROT_WRITE);
            o_eglSwapBuffers = reinterpret_cast<EglSwapBuffersFn>(*got_slot);
            *got_slot = reinterpret_cast<void*>(&hk_eglSwapBuffers);
            return true;
        }
    }
    return false;
}

} // namespace bp::hooks
