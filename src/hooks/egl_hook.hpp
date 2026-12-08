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
inline bool g_logged_match = false;
inline void* g_live_table = nullptr;

using SetAimAngleFn = int64_t (*)(void* self, void* sel, double* angle_ptr);
inline SetAimAngleFn o_setAimAngle = nullptr;

inline int64_t hk_setAimAngle(void* self, void* sel, double* angle_ptr) {
    if (self) g_live_table = self;
    return o_setAimAngle ? o_setAimAngle(self, sel, angle_ptr) : 0;
}

inline void write_arm64_abs_jump(void* dst, void* target) {
    auto* code = reinterpret_cast<uint32_t*>(dst);
    code[0] = 0x58000050; // LDR X16, #8
    code[1] = 0xD61F0200; // BR X16
    auto addr = reinterpret_cast<uint64_t>(target);
    std::memcpy(&code[2], &addr, sizeof(addr));
}

inline bool install_table_inline_hook(uintptr_t base) {
    uintptr_t target = base + *config::g_offsets.fn_set_aim_angle;
    void* tramp = mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (tramp == MAP_FAILED) return false;

    std::memcpy(tramp, reinterpret_cast<const void*>(target), 16);
    write_arm64_abs_jump(reinterpret_cast<uint8_t*>(tramp) + 16,
                         reinterpret_cast<void*>(target + 16));
    __builtin___clear_cache(reinterpret_cast<char*>(tramp),
                            reinterpret_cast<char*>(tramp) + 32);
    o_setAimAngle = reinterpret_cast<SetAimAngleFn>(tramp);

    const size_t page_size = static_cast<size_t>(sysconf(_SC_PAGESIZE));
    uintptr_t page = target & ~(page_size - 1);
    mprotect(reinterpret_cast<void*>(page), page_size, PROT_READ | PROT_WRITE | PROT_EXEC);
    write_arm64_abs_jump(reinterpret_cast<void*>(target),
                         reinterpret_cast<void*>(&hk_setAimAngle));
    __builtin___clear_cache(reinterpret_cast<char*>(target),
                            reinterpret_cast<char*>(target) + 16);
    return true;
}

template <typename Ret, typename... Args>
inline Ret call_objc(uintptr_t base, void* obj, uintptr_t sel_rva, Args... args) {
    using LookupFn = void* (*)(void*, void*);
    auto lookup = reinterpret_cast<LookupFn>(base + *config::g_offsets.fn_objc_lookup_imp);
    void* sel = reinterpret_cast<void*>(base + sel_rva);
    void* imp = lookup(obj, sel);
    using Fn = Ret (*)(void*, void*, Args...);
    return reinterpret_cast<Fn>(imp)(obj, sel, args...);
}

inline void* find_gm_recursive(uintptr_t base, void* node, void* gm_cls, int depth) {
    if (!node || !gm_cls || depth > 3) return nullptr;
    if (*reinterpret_cast<uintptr_t*>(node) == reinterpret_cast<uintptr_t>(gm_cls)) {
        return node;
    }
    void* children = call_objc<void*>(base, node, 0x4c6ee48);
    if (!children) return nullptr;
    size_t count = call_objc<size_t>(base, children, 0x4b6eb00);
    if (count > 64) count = 64;
    for (size_t i = 0; i < count; ++i) {
        void* child = call_objc<void*>(base, children, 0x417e0e8, i);
        if (!child) continue;
        if (void* found = find_gm_recursive(base, child, gm_cls, depth + 1)) {
            return found;
        }
    }
    return nullptr;
}

inline void* find_game_manager_safe(uintptr_t base) {
    using SharedManagerFn = void* (*)();
    using ObjcGetClassFn = void* (*)(const char*);
    auto fn_shared = reinterpret_cast<SharedManagerFn>(base + 0x3BDF3D4);
    auto get_cls = reinterpret_cast<ObjcGetClassFn>(base + *config::g_offsets.fn_objc_get_class);

    void* scene = fn_shared();
    void* gm_cls = get_cls("GameManager");
    return find_gm_recursive(base, scene, gm_cls, 0);
}

inline EGLBoolean hk_eglSwapBuffers(EGLDisplay dpy, EGLSurface surface) {
    // Draw subtle top-center indicator line confirming active GLES2 hook
    draw_ndc_line(-0.15f, 0.92f, 0.15f, 0.92f, 0.0f, 1.0f, 0.4f, 0.85f);

    if (g_target_base != 0 && g_live_table != nullptr) {
        auto table = reinterpret_cast<uintptr_t>(g_live_table);
        if (config::g_offsets.ball_list_offset &&
            config::g_offsets.cue_angle_offset && config::g_offsets.ball_pos_x_offset &&
            config::g_offsets.ball_pos_y_offset) {
            if (mem::is_plausible_ptr(table)) {
                auto balls_arr = *reinterpret_cast<void**>(table + *config::g_offsets.ball_list_offset);
                auto cue_num = *reinterpret_cast<uintptr_t*>(table + *config::g_offsets.cue_angle_offset);
                if (balls_arr && mem::is_plausible_ptr(cue_num)) {
                    double cue_angle = *reinterpret_cast<double*>(cue_num + 0x28);
                    size_t n = call_objc<size_t>(g_target_base, balls_arr, 0x4b6eb00);
                    if (n > 32) n = 32;

                    std::vector<math::BallState> balls;
                    math::Vec2 cue_pos{};
                    for (size_t i = 0; i < n; ++i) {
                        void* b = call_objc<void*>(g_target_base, balls_arr, 0x417e0e8, i);
                        if (!b) continue;
                        double bx = *reinterpret_cast<double*>(reinterpret_cast<uintptr_t>(b) + *config::g_offsets.ball_pos_x_offset);
                        double by = *reinterpret_cast<double*>(reinterpret_cast<uintptr_t>(b) + *config::g_offsets.ball_pos_y_offset);
                        if (!std::isfinite(bx) || !std::isfinite(by)) continue;
                        math::BallState st{};
                        st.id = static_cast<uint32_t>(i);
                        st.type = (i == 0) ? 0 : 1;
                        st.pos = {bx, by};
                        st.radius = 1.0;
                        if (i == 0) cue_pos = st.pos;
                        balls.push_back(st);
                    }

                    if (!balls.empty() && std::isfinite(cue_angle)) {
                        if (!g_logged_match) {
                            g_logged_match = true;
                            __android_log_print(ANDROID_LOG_INFO, "8bp_mod",
                                                "MATCH table=%lx balls=%zu cue=(%.2f,%.2f) angle=%.3f",
                                                static_cast<unsigned long>(table), balls.size(),
                                                cue_pos.x, cue_pos.y, cue_angle);
                        }
                        math::TableBounds bounds{-100.0, 100.0, -50.0, 50.0, {}};
                        auto traj = math::compute_trajectory(cue_pos, cue_angle, 1.0, bounds, balls, 2);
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
