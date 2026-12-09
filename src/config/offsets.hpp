#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace bp::config {

// Build-dependent offsets for 8 Ball Pool (Android ARM64).
// All offsets are RVAs relative to target_module base.
// Marked std::nullopt until verified against a specific APK/libgame.so build.
struct Offsets {
    std::string_view target_module = "libgame-BPM-";
    std::string_view expected_build = "BPM-GooglePlay-Gold-Release-Module-4098";

    // Verified Cocotron ObjC runtime RVAs (from IDA Pseudocode-A on dumped_libgame.so)
    std::optional<uintptr_t> fn_objc_get_class   = 0x3A4FA00;
    std::optional<uintptr_t> fn_objc_lookup_imp  = 0x3A510EC;

    // Verified class/selref metadata RVAs from dumped_libgame.so (base 0x6d32670000)
    std::optional<uintptr_t> cls_game_manager = 0x444c0d8;
    std::optional<uintptr_t> cls_table        = 0x4949490;
    std::optional<uintptr_t> cls_ball         = 0x4185aa8;
    std::optional<uintptr_t> sel_set_wide_guideline = 0x4a0cb90;
    std::optional<uintptr_t> sel_set_aim_angle      = 0x4ab74d8;
    std::optional<uintptr_t> sel_aim_angle          = 0x4ab74b8;
    std::optional<uintptr_t> sel_get_balls          = 0x42744d8;

    // Core singletons / managers (RVA)
    std::optional<uintptr_t> game_manager_ptr = 0x412CF28; // Verified from IDA (qword_6D3679CF28)
    std::optional<uintptr_t> table_ptr_offset = 0x430; // GameManager + 0x430 -> mTable

    // Table -> Balls & Pockets (struct offsets)
    std::optional<uintptr_t> ball_list_offset = 0x498; // Table + 0x498 -> mBalls
    std::optional<uintptr_t> ball_count_offset = std::nullopt;
    std::optional<uintptr_t> ball_pos_x_offset = 0x298; // +664 (double)
    std::optional<uintptr_t> ball_pos_y_offset = 0x2A0; // +672 (double)
    std::optional<uintptr_t> ball_radius_offset = std::nullopt;
    std::optional<uintptr_t> ball_type_offset = std::nullopt;

    // Cue / Aiming (struct offsets)
    std::optional<uintptr_t> cue_angle_offset = 0x3E8; // Table + 0x3E8 -> MCNumber* (+0x28 = double mValue)
    std::optional<uintptr_t> cue_power_offset = std::nullopt;
    std::optional<uintptr_t> is_my_turn_offset = std::nullopt;

    // Functions (RVA)
    std::optional<uintptr_t> fn_set_aim_angle = 0x390EB4C;
    std::optional<uintptr_t> fn_shoot = std::nullopt;

    constexpr bool has_guideline_offsets() const {
        return game_manager_ptr.has_value() &&
               table_ptr_offset.has_value() &&
               ball_list_offset.has_value() &&
               ball_count_offset.has_value() &&
               ball_pos_x_offset.has_value() &&
               ball_pos_y_offset.has_value() &&
               cue_angle_offset.has_value();
    }

    constexpr bool has_auto_aim_offsets() const {
        return has_guideline_offsets() &&
               cue_power_offset.has_value() &&
               is_my_turn_offset.has_value();
    }
};

inline Offsets g_offsets{};

} // namespace bp::config
