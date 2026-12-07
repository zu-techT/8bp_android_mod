#pragma once

#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace bp::math {

struct Vec2 {
    double x = 0.0;
    double y = 0.0;

    Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
    Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
    Vec2 operator*(double s) const { return {x * s, y * s}; }

    double dot(const Vec2& o) const { return x * o.x + y * o.y; }
    double length_sq() const { return x * x + y * y; }
    double length() const { return std::sqrt(length_sq()); }

    Vec2 normalized() const {
        double len = length();
        if (len < 1e-9) return {0.0, 0.0};
        return {x / len, y / len};
    }
};

struct BallState {
    uint32_t id = 0;
    uint32_t type = 0; // 0 = cue, 1 = solid, 2 = stripe, 3 = 8ball (engine-dependent)
    Vec2 pos{};
    double radius = 1.0;
    bool active = true;
};

struct TableBounds {
    double min_x = 0.0;
    double max_x = 0.0;
    double min_y = 0.0;
    double max_y = 0.0;
    std::vector<Vec2> pockets;
};

struct TrajectorySegment {
    Vec2 start;
    Vec2 end;
};

struct TrajectoryResult {
    std::vector<TrajectorySegment> cue_segments;
    std::optional<TrajectorySegment> target_segment;
    std::optional<uint32_t> hit_ball_id;
};

// Ray-circle intersection for a moving ball of radius R against a stationary ball of radius R
// Equivalent to ray-circle intersection with combined radius 2*R.
inline std::optional<double> intersect_ray_circle(
    const Vec2& origin,
    const Vec2& dir,
    const Vec2& center,
    double combined_radius) {
    Vec2 oc = origin - center;
    double b = oc.dot(dir);
    double c = oc.dot(oc) - combined_radius * combined_radius;
    double disc = b * b - c;
    if (disc < 0.0) return std::nullopt;
    double t = -b - std::sqrt(disc);
    if (t < 1e-4) return std::nullopt;
    return t;
}

// Compute cue ball trajectory with up to max_bounces cushion reflections,
// plus resulting target ball direction if a ball is struck.
inline TrajectoryResult compute_trajectory(
    const Vec2& cue_pos,
    double cue_angle_rad,
    double ball_radius,
    const TableBounds& table,
    const std::vector<BallState>& balls,
    int max_bounces = 2) {
    TrajectoryResult res;
    Vec2 pos = cue_pos;
    Vec2 dir{std::cos(cue_angle_rad), std::sin(cue_angle_rad)};
    dir = dir.normalized();

    for (int bounce = 0; bounce <= max_bounces; ++bounce) {
        double best_t = std::numeric_limits<double>::max();
        std::optional<BallState> hit_ball;

        // 1. Check ball collisions
        for (const auto& b : balls) {
            if (!b.active || b.type == 0) continue;
            auto t = intersect_ray_circle(pos, dir, b.pos, ball_radius + b.radius);
            if (t.has_value() && *t < best_t) {
                best_t = *t;
                hit_ball = b;
            }
        }

        // 2. Check cushion collisions (inset by ball_radius)
        double wall_t = std::numeric_limits<double>::max();
        bool flip_x = false;
        bool flip_y = false;

        if (dir.x > 1e-6) {
            double tx = (table.max_x - ball_radius - pos.x) / dir.x;
            if (tx > 1e-4 && tx < wall_t) { wall_t = tx; flip_x = true; flip_y = false; }
        } else if (dir.x < -1e-6) {
            double tx = (table.min_x + ball_radius - pos.x) / dir.x;
            if (tx > 1e-4 && tx < wall_t) { wall_t = tx; flip_x = true; flip_y = false; }
        }

        if (dir.y > 1e-6) {
            double ty = (table.max_y - ball_radius - pos.y) / dir.y;
            if (ty > 1e-4 && ty < wall_t) { wall_t = ty; flip_x = false; flip_y = true; }
        } else if (dir.y < -1e-6) {
            double ty = (table.min_y + ball_radius - pos.y) / dir.y;
            if (ty > 1e-4 && ty < wall_t) { wall_t = ty; flip_x = false; flip_y = true; }
        }

        if (hit_ball.has_value() && best_t <= wall_t) {
            Vec2 impact = pos + dir * best_t;
            res.cue_segments.push_back({pos, impact});
            res.hit_ball_id = hit_ball->id;

            Vec2 target_dir = (hit_ball->pos - impact).normalized();
            res.target_segment = TrajectorySegment{hit_ball->pos, hit_ball->pos + target_dir * (ball_radius * 12.0)};
            break;
        }

        if (wall_t < std::numeric_limits<double>::max()) {
            Vec2 wall_hit = pos + dir * wall_t;
            res.cue_segments.push_back({pos, wall_hit});
            pos = wall_hit;
            if (flip_x) dir.x = -dir.x;
            if (flip_y) dir.y = -dir.y;
        } else {
            break;
        }
    }

    return res;
}

// Compute ideal cue angle (radians) to pot a target ball into the best-aligned pocket.
inline std::optional<double> compute_auto_aim_angle(
    const Vec2& cue_pos,
    const Vec2& target_pos,
    double ball_radius,
    const std::vector<Vec2>& pockets) {
    if (pockets.empty()) return std::nullopt;

    double best_score = -1.0;
    std::optional<double> best_angle;

    for (const auto& pocket : pockets) {
        Vec2 to_pocket = (pocket - target_pos).normalized();
        Vec2 ghost_ball = target_pos - to_pocket * (ball_radius * 2.0);
        Vec2 cue_to_ghost = (ghost_ball - cue_pos).normalized();

        double alignment = cue_to_ghost.dot(to_pocket);
        if (alignment > 0.15 && alignment > best_score) {
            best_score = alignment;
            best_angle = std::atan2(cue_to_ghost.y, cue_to_ghost.x);
        }
    }

    return best_angle;
}

} // namespace bp::math
