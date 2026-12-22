/*
 * pose_judge.hpp - Joint angle math and 4-level pose challenge evaluation
 */
#ifndef POSE_JUDGE_HPP
#define POSE_JUDGE_HPP

#include "points.hpp"
#include <algorithm>
#include <cmath>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static inline const char *level_name(int level) {
    switch (level) {
        case 0: return "第 1 關：雙手舉高";
        case 1: return "第 2 關：T 字平舉";
        case 2: return "第 3 關：單腳金雞獨立";
        case 3: return "第 4 關：深蹲達標";
        default: return "全部通關";
    }
}

static inline float clamp_f(float x, float lo, float hi) {
    return std::max(lo, std::min(hi, x));
}

static inline float clamp01(float x) {
    return clamp_f(x, 0.0f, 1.0f);
}

static inline float ramp(float x, float lo, float hi) {
    if (hi <= lo) return 0.0f;
    return clamp01((x - lo) / (hi - lo));
}

/* Angle ABC in degrees with B as vertex */
static inline float joint_angle(const Keypoint &a, const Keypoint &b, const Keypoint &c) {
    float v1x = a.x - b.x, v1y = a.y - b.y;
    float v2x = c.x - b.x, v2y = c.y - b.y;
    float n = std::hypot(v1x, v1y) * std::hypot(v2x, v2y);
    if (n < 1e-5f) return 0.0f;
    float cosv = clamp_f((v1x * v2x + v1y * v2y) / n, -1.0f, 1.0f);
    return std::acos(cosv) * 180.0f / static_cast<float>(M_PI);
}

/* Angle from straight-down vector: 0 deg = down, 90 deg = horizontal, 180 deg = up */
static inline float angle_from_down(const Keypoint &from, const Keypoint &to) {
    Keypoint below;
    below.x = from.x;
    below.y = from.y + 100.0f;
    below.conf = 1.0f;
    return joint_angle(below, from, to);
}

static inline bool has_kpts(const Keypoint *k, float kt, std::initializer_list<int> ids) {
    for (int id : ids) {
        if (k[id].conf < kt) return false;
    }
    return true;
}

static inline float torso_scale(const Keypoint *k, float kt) {
    if (!has_kpts(k, kt, {L_SHO, R_SHO, L_HIP, R_HIP})) return -1.0f;
    float sx = 0.5f * (k[L_SHO].x + k[R_SHO].x);
    float sy = 0.5f * (k[L_SHO].y + k[R_SHO].y);
    float hx = 0.5f * (k[L_HIP].x + k[R_HIP].x);
    float hy = 0.5f * (k[L_HIP].y + k[R_HIP].y);
    float d = std::hypot(hx - sx, hy - sy);
    return (d >= 15.0f) ? d : -1.0f;
}

static inline bool judge_pose(int level, const Skeleton &p, float kt, float &progress) {
    const Keypoint *k = p.kp;
    progress = 0.0f;

    if (level == 0) {
        if (!has_kpts(k, kt, {L_SHO, R_SHO, L_ELB, R_ELB, L_WRI, R_WRI})) {
            return false;
        }
        float upL = angle_from_down(k[L_SHO], k[L_WRI]);
        float upR = angle_from_down(k[R_SHO], k[R_WRI]);
        float elL = joint_angle(k[L_SHO], k[L_ELB], k[L_WRI]);
        float elR = joint_angle(k[R_SHO], k[R_ELB], k[R_WRI]);

        float pL = 0.7f * ramp(upL, 60.0f, 140.0f) + 0.3f * ramp(elL, 100.0f, 140.0f);
        float pR = 0.7f * ramp(upR, 60.0f, 140.0f) + 0.3f * ramp(elR, 100.0f, 140.0f);
        progress = std::min(pL, pR);

        return upL >= 140.0f && upR >= 140.0f &&
               elL >= 140.0f && elR >= 140.0f &&
               k[L_WRI].y < k[L_SHO].y &&
               k[R_WRI].y < k[R_SHO].y;
    }

    if (level == 1) {
        float scale = torso_scale(k, kt);
        if (scale < 0.0f || !has_kpts(k, kt, {L_ELB, R_ELB, L_WRI, R_WRI})) {
            return false;
        }
        float abL = angle_from_down(k[L_SHO], k[L_ELB]);
        float abR = angle_from_down(k[R_SHO], k[R_ELB]);
        float elL = joint_angle(k[L_SHO], k[L_ELB], k[L_WRI]);
        float elR = joint_angle(k[R_SHO], k[R_ELB], k[R_WRI]);
        float dyL = std::fabs(k[L_WRI].y - k[L_SHO].y) / scale;
        float dyR = std::fabs(k[R_WRI].y - k[R_SHO].y) / scale;

        float pL = 0.50f * ramp(45.0f - std::fabs(abL - 90.0f), 0.0f, 25.0f) +
                   0.25f * ramp(elL, 100.0f, 150.0f) +
                   0.25f * ramp(0.8f - dyL, 0.0f, 0.5f);
        float pR = 0.50f * ramp(45.0f - std::fabs(abR - 90.0f), 0.0f, 25.0f) +
                   0.25f * ramp(elR, 100.0f, 150.0f) +
                   0.25f * ramp(0.8f - dyR, 0.0f, 0.5f);
        progress = std::min(pL, pR);

        return std::fabs(abL - 90.0f) <= 20.0f &&
               std::fabs(abR - 90.0f) <= 20.0f &&
               elL >= 150.0f && elR >= 150.0f &&
               dyL < 0.3f && dyR < 0.3f;
    }

    if (level == 2) {
        float scale = torso_scale(k, kt);
        if (scale < 0.0f || !has_kpts(k, kt, {L_KNE, R_KNE, L_ANK, R_ANK})) {
            return false;
        }
        bool left_up = k[L_ANK].y < k[R_ANK].y;
        int au = left_up ? L_ANK : R_ANK;
        int hs = left_up ? R_HIP : L_HIP;
        int ks = left_up ? R_KNE : L_KNE;
        int as = left_up ? R_ANK : L_ANK;

        float lift = (k[as].y - k[au].y) / scale;
        float stand = joint_angle(k[hs], k[ks], k[as]);

        progress = 0.6f * ramp(lift, 0.0f, 0.25f) + 0.4f * ramp(stand, 110.0f, 150.0f);
        return lift >= 0.25f && stand >= 150.0f;
    }

    if (level == 3) {
        float scale = torso_scale(k, kt);
        if (scale < 0.0f || !has_kpts(k, kt, {L_KNE, R_KNE, L_ANK, R_ANK})) {
            return false;
        }
        float kL = joint_angle(k[L_HIP], k[L_KNE], k[L_ANK]);
        float kR = joint_angle(k[R_HIP], k[R_KNE], k[R_ANK]);
        float hip_drop = ((k[L_KNE].y + k[R_KNE].y) - (k[L_HIP].y + k[R_HIP].y)) * 0.5f / scale;

        progress = ramp(170.0f - (kL + kR) * 0.5f, 0.0f, 65.0f);
        return kL > 0 && kR > 0 && kL <= 105.0f && kR <= 105.0f && hip_drop < 0.6f;
    }

    return false;
}

#endif /* POSE_JUDGE_HPP */
