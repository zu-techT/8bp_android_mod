#pragma once

#include "../config/offsets.hpp"
#include "../math/pool_physics.hpp"
#include "../memory/safe_mem.hpp"

#include <cmath>
#include <optional>
#include <vector>

namespace bp::features {

struct ModSettings {
    bool extended_guideline = true;
    bool cushion_bounces = true;
    int max_bounces = 2;
    bool auto_aim = false;
    bool auto_play = false;
};

inline ModSettings g_settings{};

struct GameSnapshot {
    math::Vec2 cue_pos{};
    double cue_angle_rad = 0.0;
    double cue_power = 0.0;
    bool is_my_turn = false;
    std::vector<math::BallState> balls;
};

inline std::optional<GameSnapshot> read_game_snapshot(const mem::ModuleInfo& mod) {
    if (!config::g_offsets.has_guideline_offsets()) {
        return std::nullopt;
    }

    auto gm_ptr = mem::read_safe<uintptr_t>(mod.base + *config::g_offsets.game_manager_ptr);
    if (!gm_ptr || !mem::is_plausible_ptr(*gm_ptr)) return std::nullopt;

    auto table_ptr = mem::read_safe<uintptr_t>(*gm_ptr + *config::g_offsets.table_ptr_offset);
    if (!table_ptr || !mem::is_plausible_ptr(*table_ptr)) return std::nullopt;

    auto count = mem::read_safe<uint32_t>(*table_ptr + *config::g_offsets.ball_count_offset);
    auto list_ptr = mem::read_safe<uintptr_t>(*table_ptr + *config::g_offsets.ball_list_offset);
    if (!count || !list_ptr || !mem::is_plausible_ptr(*list_ptr) || *count == 0 || *count > 32) {
        return std::nullopt;
    }

    GameSnapshot snap{};
    if (auto angle = mem::read_safe<double>(*table_ptr + *config::g_offsets.cue_angle_offset)) {
        if (std::isfinite(*angle)) snap.cue_angle_rad = *angle;
    }
    if (config::g_offsets.cue_power_offset) {
        if (auto pwr = mem::read_safe<double>(*table_ptr + *config::g_offsets.cue_power_offset)) {
            if (std::isfinite(*pwr)) snap.cue_power = *pwr;
        }
    }
    if (config::g_offsets.is_my_turn_offset) {
        if (auto turn = mem::read_safe<uint8_t>(*table_ptr + *config::g_offsets.is_my_turn_offset)) {
            snap.is_my_turn = (*turn != 0);
        }
    }

    for (uint32_t i = 0; i < *count; ++i) {
        auto ball_ptr = mem::read_safe<uintptr_t>(*list_ptr + i * sizeof(uintptr_t));
        if (!ball_ptr || !mem::is_plausible_ptr(*ball_ptr)) continue;

        auto x = mem::read_safe<double>(*ball_ptr + *config::g_offsets.ball_pos_x_offset);
        auto y = mem::read_safe<double>(*ball_ptr + *config::g_offsets.ball_pos_y_offset);
        if (!x || !y || !std::isfinite(*x) || !std::isfinite(*y)) continue;

        math::BallState b{};
        b.id = i;
        b.pos = {*x, *y};
        if (config::g_offsets.ball_radius_offset) {
            if (auto r = mem::read_safe<double>(*ball_ptr + *config::g_offsets.ball_radius_offset)) {
                if (std::isfinite(*r) && *r > 0.0) b.radius = *r;
            }
        }
        if (config::g_offsets.ball_type_offset) {
            if (auto t = mem::read_safe<uint32_t>(*ball_ptr + *config::g_offsets.ball_type_offset)) {
                b.type = *t;
            }
        }
        if (b.type == 0) snap.cue_pos = b.pos;
        snap.balls.push_back(b);
    }

    return snap;
}

} // namespace bp::features
