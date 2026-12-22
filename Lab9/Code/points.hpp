#pragma once
enum Kpt {
    NOSE = 0, L_EYE, R_EYE, L_EAR, R_EAR,
    L_SHO = 5, R_SHO, L_ELB, R_ELB,
    L_WRI, R_WRI,
    L_HIP = 11, R_HIP, L_KNE, R_KNE,
    L_ANK, R_ANK, NUM_KPT = 17
};

struct Keypoint {
    float x = 0.0f;
    float y = 0.0f;
    float conf = 0.0f;
};

struct Skeleton { Keypoint kp[NUM_KPT]; };
