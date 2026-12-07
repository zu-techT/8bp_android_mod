#include "config/offsets.hpp"
#include "features/game_state.hpp"
#include "math/pool_physics.hpp"
#include "memory/safe_mem.hpp"

#include <android/log.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <thread>
#include <chrono>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "8bp_mod", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "8bp_mod", __VA_ARGS__)

namespace {

void mod_worker() {
    LOGI("8bp_mod initialized. Waiting for target module: %s", bp::config::g_offsets.target_module.data());

    std::optional<bp::mem::ModuleInfo> mod;
    for (int i = 0; i < 30; ++i) {
        mod = bp::mem::find_module(bp::config::g_offsets.target_module);
        if (mod.has_value()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }

    if (!mod.has_value()) {
        LOGW("Target module %s not found in /proc/self/maps", bp::config::g_offsets.target_module.data());
        return;
    }

    LOGI("Found %s at base=0x%lx size=0x%zx",
         bp::config::g_offsets.target_module.data(),
         static_cast<unsigned long>(mod->base),
         mod->size);

    if (!bp::config::g_offsets.has_guideline_offsets()) {
        LOGW("Offsets are UNSET for build '%s'. Fill src/config/offsets.hpp to enable Guideline & Auto-Aim.",
             bp::config::g_offsets.expected_build.data());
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
