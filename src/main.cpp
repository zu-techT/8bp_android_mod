#include "config/offsets.hpp"
#include "features/game_state.hpp"
#include "math/pool_physics.hpp"
#include "memory/safe_mem.hpp"

#include <android/log.h>
#include <dlfcn.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <cstdio>
#include <thread>
#include <chrono>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "8bp_mod", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "8bp_mod", __VA_ARGS__)

namespace {

using ObjcGetClassFn = void* (*)(const char*);
using SelRegisterNameFn = void* (*)(const char*);
using ObjcMsgSendFn = void* (*)(void*, void*, ...);

void test_objc_runtime() {
    auto p_objc_getClass = reinterpret_cast<ObjcGetClassFn>(dlsym(RTLD_DEFAULT, "objc_getClass"));
    auto p_sel_registerName = reinterpret_cast<SelRegisterNameFn>(dlsym(RTLD_DEFAULT, "sel_registerName"));
    auto p_objc_msgSend = reinterpret_cast<ObjcMsgSendFn>(dlsym(RTLD_DEFAULT, "objc_msgSend"));

    LOGI("ObjC symbols: getClass=%p sel=%p msgSend=%p",
         p_objc_getClass, p_sel_registerName, p_objc_msgSend);

    if (p_objc_getClass && p_sel_registerName && p_objc_msgSend) {
        void* gm_cls = p_objc_getClass("GameManager");
        LOGI("GameManager class = %p", gm_cls);
        if (gm_cls) {
            void* sel_shared = p_sel_registerName("sharedGameManager");
            void* gm = p_objc_msgSend(gm_cls, sel_shared);
            LOGI("sharedGameManager = %p", gm);
        }
    }
}

void dump_module_once(const bp::mem::ModuleInfo& mod) {
    const char* paths[] = {
        "/sdcard/Android/data/com.miniclip.eightballpool/files/dumped_libgame.so",
        "/sdcard/Download/dumped_libgame.so",
        "/data/data/com.miniclip.eightballpool/files/dumped_libgame.so"
    };
    FILE* out = nullptr;
    const char* used_path = nullptr;
    for (const char* path : paths) {
        out = std::fopen(path, "wb");
        if (out) {
            used_path = path;
            break;
        }
    }
    if (!out) {
        LOGW("Failed to open any output path for dump");
        return;
    }

    FILE* maps = std::fopen("/proc/self/maps", "r");
    if (!maps) {
        std::fclose(out);
        return;
    }

    char line[512];
    uintptr_t cursor = mod.base;
    size_t total_written = 0;
    while (std::fgets(line, sizeof(line), maps)) {
        bool match = (std::strstr(line, bp::config::g_offsets.target_module.data()) != nullptr) ||
                     (std::strstr(line, "/data/data/com.miniclip.eightballpool/") != nullptr &&
                      std::strstr(line, "(deleted)") != nullptr);
        if (!match) continue;
        uintptr_t start = 0, end = 0;
        char perms[8] = {};
        if (std::sscanf(line, "%lx-%lx %7s", &start, &end, perms) != 3) continue;
        if (start > cursor) {
            // Zero-pad gap to preserve RVA alignment
            size_t gap = start - cursor;
            char zeros[4096] = {};
            while (gap > 0) {
                size_t chunk = gap > sizeof(zeros) ? sizeof(zeros) : gap;
                std::fwrite(zeros, 1, chunk, out);
                gap -= chunk;
            }
            cursor = start;
        }
        size_t seg_size = end - start;
        if (perms[0] == 'r') {
            total_written += std::fwrite(reinterpret_cast<const void*>(start), 1, seg_size, out);
        } else {
            char zeros[4096] = {};
            size_t rem = seg_size;
            while (rem > 0) {
                size_t chunk = rem > sizeof(zeros) ? sizeof(zeros) : rem;
                std::fwrite(zeros, 1, chunk, out);
                rem -= chunk;
            }
        }
        cursor = end;
    }

    std::fclose(maps);
    std::fclose(out);
    LOGI("Safely dumped %zu bytes to %s", total_written, used_path);
}

void mod_worker() {
    LOGI("8bp_mod initialized. Waiting for target module: %s", bp::config::g_offsets.target_module.data());

    std::optional<bp::mem::ModuleInfo> mod;
    for (int i = 0; i < 30; ++i) {
        mod = bp::mem::find_module(bp::config::g_offsets.target_module);
        if (mod.has_value()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }

    if (!mod.has_value()) {
        LOGW("Target module %s not found in /proc/self/maps. Logging large r-xp regions:",
             bp::config::g_offsets.target_module.data());
        FILE* maps = std::fopen("/proc/self/maps", "r");
        if (maps) {
            char line[512];
            while (std::fgets(line, sizeof(line), maps)) {
                uintptr_t start = 0, end = 0;
                char perms[8] = {};
                if (std::sscanf(line, "%lx-%lx %7s", &start, &end, perms) == 3) {
                    size_t sz = end - start;
                    if (perms[0] == 'r' && perms[2] == 'x' && sz >= 512 * 1024) {
                        LOGI("r-xp region: 0x%lx-0x%lx (%zu KB) | %s",
                             static_cast<unsigned long>(start),
                             static_cast<unsigned long>(end),
                             sz / 1024,
                             line);
                    }
                }
            }
            std::fclose(maps);
        }
        return;
    }

    LOGI("Found %s at base=0x%lx size=0x%zx",
         bp::config::g_offsets.target_module.data(),
         static_cast<unsigned long>(mod->base),
         mod->size);

    if (!bp::config::g_offsets.has_guideline_offsets()) {
        LOGI("Testing ObjC runtime on decrypted module...");
        std::this_thread::sleep_for(std::chrono::seconds(5));
        test_objc_runtime();
        return;
    }

    while (true) {
        auto snap = bp::features::read_game_snapshot(*mod);
        if (snap.has_value() && bp::features::g_settings.extended_guideline) {
            bp::math::TableBounds bounds{};
            auto traj = bp::math::compute_trajectory(
                snap->cue_pos,
                snap->cue_angle_rad,
                1.0,
                bounds,
                snap->balls,
                bp::features::g_settings.cushion_bounces ? bp::features::g_settings.max_bounces : 0);
            (void)traj;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
}

__attribute__((constructor))
void on_load() {
    std::thread(mod_worker).detach();
}

} // namespace
