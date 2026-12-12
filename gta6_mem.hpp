#pragma once
// GTA 6 Single-Player Pure In-Process Memory, crSkeleton & grcViewport Engine (LarpCity v1.0.2.1)
// Credits & Attribution:
// - Structure offsets adapted from "worldsmith by worldsmithh" (GPL-3.0-or-later)
//   and ACDevkit/Kerosene (MIT).
// - UI & D3D12 renderer powered by Dear ImGui v1.91.8 by Omar Cornut (MIT).

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace gta6 {

constexpr uint32_t EXPECTED_IMAGE_SIZE = 0x0B06D000;
constexpr uint8_t EXPECTED_GUID[16] = {
    0xBA, 0x12, 0x69, 0x2A, 0x4F, 0xEB, 0x7F, 0x42,
    0x4C, 0x4C, 0x44, 0x20, 0x50, 0x44, 0x42, 0x2E
};

// Verified v1.0.2.1 RVAs
constexpr uint64_t RVA_LOCAL_PLAYER = 0x0AB56E38;
constexpr uint64_t RVA_ENTITY_POOLS = 0x0ABBE7C0;
constexpr uint64_t RVA_CAMERA       = 0x0A02CF40;
constexpr uint64_t RVA_RENDER_SIZE  = 0x092D7924;
constexpr uint64_t RVA_CHAR_REL_MGR     = 0x0A94B7A8;
constexpr uint64_t RVA_MAX_WANTED_SCORE = 0x0A0206C8; // int32_t max wanted crime score (default 13255 for 6 stars, 0 = never wanted)
constexpr uint64_t RVA_MAX_WANTED       = 0x0A0206CC; // int32_t max wanted stars (0..6)
constexpr uint64_t RVA_SET_MAX_WANTED   = 0x0582F080; // void __fastcall(int32_t maxStars) — updates both 0x0A0206CC & 0x0A0206C8
constexpr uint64_t RVA_CLEAR_WANTED_PED = 0x03EB8530; // void __fastcall(uint64_t playerPed) — GameThread CLEAR_PLAYER_WANTED_LEVEL
constexpr uint64_t RVA_RESET_WANTED_HEAT= 0x023679F0; // void __fastcall(uint64_t comp4a, uint8_t fullReset) — GameThread Heat & suspect tag reset
constexpr uint64_t RVA_IS_PLAYER_IN_HEAT= 0x002EB170; // bool __fastcall(uint64_t playerPed) — GameThread Heat search zone check
constexpr uint64_t RVA_DEAD_TABLE       = 0x07C331D8;
constexpr uint64_t RVA_ECS_STRIDE   = 0x0ABBEECC;
constexpr uint64_t RVA_ECS_IDX_TBL  = 0x0ABBEED8;
constexpr uint64_t RVA_ECS_POOLS    = 0x0ABBEEE8;
constexpr uint64_t RVA_GENERIC_ECS  = 0x0ABBF3B0;
constexpr uint64_t RVA_CLOCK_HOUR   = 0x0AB5CDD0;
constexpr uint64_t RVA_CLOCK_MIN    = 0x0AB5CDC4;

// Exact RAGE Double-Buffered grcViewport Pipeline RVAs (verified from 0x051FCC50 -> 0x04FA03F0 -> 0x04F1D350)
// NOTE: Never read 0x0A94D9F0 asynchronously (transient worker-thread shadow/reflection sub-pass override).
constexpr uint64_t RVA_VIEWPORT_MGR          = 0x0A210CB8; // +0x58 = Update idx, +0x5C = finalized Render idx
constexpr uint64_t RVA_VIEWPORT_ARR          = 0x0A94BBB0; // Main grcViewport double-buffer array (stride 0x730)
constexpr uint64_t RVA_VIEWPORT_W            = 0x099FECF8; // Viewport pixel scale width
constexpr uint64_t RVA_VIEWPORT_H            = 0x099FECFC; // Viewport pixel scale height
constexpr uint64_t RVA_VIEWPORT_STRIP_JITTER = 0x04FA0510; // void __fastcall(void* vpCopy, float jx, float jy)
constexpr uint64_t RVA_VIEWPORT_BUILD_COLS   = 0x04F1D350; // void __fastcall(const void* vpCopy, float outCols[4][4])
constexpr uint64_t RVA_VIEWPORT_PROJECT      = 0x04F1D2E0; // void(viewport, out4, world4), pure math
constexpr uint64_t RVA_VIEWPORT_SELECT       = 0x05551A40; // int(), game-thread TLS-dependent
constexpr uint64_t RVA_VIEWPORT_OVERRIDE     = 0x0A94D9F0;
constexpr uint64_t RVA_NATIVE_SCREEN_COORD   = 0x029E3070; // bool(world4, normalizedX*, normalizedY*), game TLS

// Exact RAGE crSkeleton Bone & CWeapon::CalcFireVec RVAs
constexpr uint64_t RVA_BONE_TAG2IDX = 0x000746E0; // bool __fastcall(void* skel, uint32_t tag, int32_t* outIdx)
constexpr uint64_t RVA_BONE_GETPOS  = 0x04FB4F10; // void __fastcall(void* skel, float outVec4[4], int32_t idx)
constexpr uint64_t RVA_WEAPON_CALC  = 0x02528830; // uint64_t __fastcall CWeapon::CalcFireVec(void* weapon, uint8_t* params)
constexpr uint64_t RVA_GAMETHREAD   = 0x051F20F0; // Main GameThread tick

// Verified Protagonist Fitness Attributes, Workout Cooldown GC Heap & Clock RVAs (v1.0.2.1)
constexpr uint64_t RVA_SCRIPT_GC_HEAP  = 0x0ABCE178; // Script Managed GC Heap slab base
constexpr uint64_t RVA_MANAGED_ARR_VT  = 0x0ABC4750; // Script Managed Array vtable (cap 11, elem 8)
constexpr uint64_t RVA_PROTAG_SET_ATTR = 0x04C03DC0; // void __fastcall(uint32_t leadHash, int32_t attrIdx, int32_t newRank)
constexpr uint64_t RVA_PED_SET_ATTR    = 0x018AF5E0; // bool __fastcall(uint64_t pedPtr, int32_t attrIdx, int32_t newRank)
constexpr uint64_t RVA_GET_CLOCK_EPOCH = 0x00762FD0; // int32_t __fastcall() (VI_GET_CLOCK_EPOCH_SECONDS)
constexpr uint64_t RVA_ADD_CLOCK_TIME  = 0x03CEB050; // void __fastcall(int32_t h, int32_t m, int32_t s)
constexpr uint64_t RVA_GET_PLAYER_REF  = 0x05172940; // void __fastcall(uint64_t outRef[2])
constexpr uint64_t RVA_RESOLVE_ENT_REF = 0x0526E340; // uint64_t __fastcall(const uint64_t ref[2])
constexpr uint64_t RVA_GET_PED_VEH_REF = 0x009AD450; // void __fastcall(uint64_t outVehRef[2], uint64_t pedPtr, uint8_t includeLast)
constexpr uint64_t RVA_SET_ENT_COORDS  = 0x05C30260; // void __fastcall(const uint64_t ref[2], const float pos4[4], uint8_t, uint8_t, uint8_t, uint8_t, float)

// Verified 17 Human crSkeleton Bone JOAAT Tags
enum HumanBoneId : uint8_t {
    BONE_HEAD = 0,
    BONE_NECK,
    BONE_SPINE3,
    BONE_SPINE1,
    BONE_PELVIS,
    BONE_L_UPPERARM,
    BONE_L_FOREARM,
    BONE_L_HAND,
    BONE_R_UPPERARM,
    BONE_R_FOREARM,
    BONE_R_HAND,
    BONE_L_THIGH,
    BONE_L_CALF,
    BONE_L_FOOT,
    BONE_R_THIGH,
    BONE_R_CALF,
    BONE_R_FOOT,
    HUMAN_BONE_COUNT = 17
};

constexpr uint32_t BONETAG_HEAD       = 0x34C53E77; // SKEL_Head
constexpr uint32_t BONETAG_NECK       = 0x216B0232; // SKEL_Neck0
constexpr uint32_t BONETAG_SPINE3     = 0x2B3FA955; // SKEL_Spine3
constexpr uint32_t BONETAG_SPINE1     = 0xE07293B0; // SKEL_Spine1
constexpr uint32_t BONETAG_PELVIS     = 0x8133DE19; // SKEL_Pelvis
constexpr uint32_t BONETAG_L_UPPERARM = 0x3363E579; // SKEL_L_UpperArm
constexpr uint32_t BONETAG_L_FOREARM  = 0x052EA8FA; // SKEL_L_Forearm
constexpr uint32_t BONETAG_L_HAND     = 0xA49BBD43; // SKEL_L_Hand
constexpr uint32_t BONETAG_R_UPPERARM = 0x0295D8F8; // SKEL_R_UpperArm
constexpr uint32_t BONETAG_R_FOREARM  = 0xB409B89D; // SKEL_R_Forearm
constexpr uint32_t BONETAG_R_HAND     = 0xB35ABA83; // SKEL_R_Hand
constexpr uint32_t BONETAG_L_THIGH    = 0x3314F242; // SKEL_L_Thigh
constexpr uint32_t BONETAG_L_CALF     = 0xAF6F89C0; // SKEL_L_Calf
constexpr uint32_t BONETAG_L_FOOT     = 0x3EC3BB37; // SKEL_L_Foot
constexpr uint32_t BONETAG_R_THIGH    = 0x364E7F26; // SKEL_R_Thigh
constexpr uint32_t BONETAG_R_CALF     = 0xD1BD2D01; // SKEL_R_Calf
constexpr uint32_t BONETAG_R_FOOT     = 0xAFCE3373; // SKEL_R_Foot

inline constexpr std::array<uint32_t, HUMAN_BONE_COUNT> kHumanBoneTags = {
    BONETAG_HEAD,
    BONETAG_NECK,
    BONETAG_SPINE3,
    BONETAG_SPINE1,
    BONETAG_PELVIS,
    BONETAG_L_UPPERARM,
    BONETAG_L_FOREARM,
    BONETAG_L_HAND,
    BONETAG_R_UPPERARM,
    BONETAG_R_FOREARM,
    BONETAG_R_HAND,
    BONETAG_L_THIGH,
    BONETAG_L_CALF,
    BONETAG_L_FOOT,
    BONETAG_R_THIGH,
    BONETAG_R_CALF,
    BONETAG_R_FOOT
};

inline constexpr std::array<const char*, HUMAN_BONE_COUNT> kHumanBoneNames = {
    "头骨", "颈椎", "上胸", "腰椎", "盆骨",
    "左肩", "左肘", "左手",
    "右肩", "右肘", "右手",
    "左腿", "左膝", "左脚",
    "右腿", "右膝", "右脚"
};

struct BoneEdge {
    uint8_t a;
    uint8_t b;
};

inline constexpr std::array<BoneEdge, 16> kSkeletonEdges = {{
    // Spine
    { BONE_HEAD,       BONE_NECK },
    { BONE_NECK,       BONE_SPINE3 },
    { BONE_SPINE3,     BONE_SPINE1 },
    { BONE_SPINE1,     BONE_PELVIS },
    // Left arm
    { BONE_NECK,       BONE_L_UPPERARM },
    { BONE_L_UPPERARM, BONE_L_FOREARM },
    { BONE_L_FOREARM,  BONE_L_HAND },
    // Right arm
    { BONE_NECK,       BONE_R_UPPERARM },
    { BONE_R_UPPERARM, BONE_R_FOREARM },
    { BONE_R_FOREARM,  BONE_R_HAND },
    // Left leg
    { BONE_PELVIS,     BONE_L_THIGH },
    { BONE_L_THIGH,    BONE_L_CALF },
    { BONE_L_CALF,     BONE_L_FOOT },
    // Right leg
    { BONE_PELVIS,     BONE_R_THIGH },
    { BONE_R_THIGH,    BONE_R_CALF },
    { BONE_R_CALF,     BONE_R_FOOT },
}};

constexpr uint32_t LEAD_JASON = 0x257E5BAC;
constexpr uint32_t LEAD_LUCIA = 0x2FE5AF54;

constexpr uint32_t ITEM_CASH           = 0x7C407083;
constexpr uint32_t SLOT_WALLET         = 0xF8248DC6;
constexpr uint32_t SLOT_BANK           = 0x9E5F7B71;
constexpr uint32_t ITEM_BANKS          = 0x33D93B8C;
constexpr uint32_t ITEM_FAMILY_SAVINGS = 0x3CC125DE;
constexpr uint32_t ITEM_ACCOUNT        = 0x00FC0216;
constexpr uint32_t CHAR_SLOT_0         = 0xDEA71BFA;
constexpr uint32_t CHAR_SLOT_1         = 0xD07C7F8D;

inline constexpr int64_t buckme_checking_slot_default_cap(uint32_t sl) noexcept {
    switch (sl) {
        case 0x5A709045U: return 5000LL;
        case 0x006854CFU: return 15000LL;
        case 0x81CC2559U: return 85000LL;
        case 0x9E5F7B71U: return 400000LL;
        case 0x33AFF5CFU: return 1500000LL;
        default:          return 0LL;
    }
}

struct Vec3 {
    float x = 0.f, y = 0.f, z = 0.f;
};

inline Vec3 lerp_vec3(const Vec3& a, const Vec3& b, float t) noexcept {
    return {
        a.x + (b.x - a.x) * t,
        a.y + (b.y - a.y) * t,
        a.z + (b.z - a.z) * t
    };
}

struct CameraData {
    bool valid = false;
    bool has_viewport_cols = false;
    alignas(16) float vp_cols[4][4]{}; // Exact 4 SIMD columns output by RVA_VIEWPORT_BUILD_COLS (0x04F1D350)
    float inv_vp_w = 1.f / 1920.f;
    float inv_vp_h = 1.f / 1080.f;
    int32_t render_buf_idx = -1;
    uint64_t native_game_base = 0;
    alignas(16) uint8_t native_viewport[0x730]{};

    bool has_cam_plane = false;
    Vec3 right{}, fwd{}, up{}, pos{};
    float tan_half_fov = 0.5f;
    float aspect = 16.f / 9.f;
    float fov = 55.f;
    int render_w = 1920;
    int render_h = 1080;

    static CameraData lerp(const CameraData& a, const CameraData& b, float t) noexcept {
        if (!a.valid) return b;
        if (!b.valid) return a;
        // A native viewport is one coherent engine state; never blend matrices
        // from two different frames while retaining only one viewport copy.
        if (a.native_game_base || b.native_game_base) return t < 0.5f ? a : b;
        t = std::clamp(t, 0.0f, 1.0f);
        CameraData r = b;
        if (a.has_viewport_cols && b.has_viewport_cols) {
            for (int c = 0; c < 4; ++c) {
                for (int k = 0; k < 4; ++k) {
                    r.vp_cols[c][k] = a.vp_cols[c][k] + (b.vp_cols[c][k] - a.vp_cols[c][k]) * t;
                }
            }
            r.inv_vp_w = a.inv_vp_w + (b.inv_vp_w - a.inv_vp_w) * t;
            r.inv_vp_h = a.inv_vp_h + (b.inv_vp_h - a.inv_vp_h) * t;
            r.has_viewport_cols = true;
        }
        if (a.has_cam_plane && b.has_cam_plane) {
            r.pos   = lerp_vec3(a.pos, b.pos, t);
            r.fwd   = lerp_vec3(a.fwd, b.fwd, t);
            r.right = lerp_vec3(a.right, b.right, t);
            r.up    = lerp_vec3(a.up, b.up, t);
            float fl = std::sqrt(r.fwd.x * r.fwd.x + r.fwd.y * r.fwd.y + r.fwd.z * r.fwd.z);
            if (fl > 1e-4f) { r.fwd.x /= fl; r.fwd.y /= fl; r.fwd.z /= fl; }
            r.tan_half_fov = a.tan_half_fov + (b.tan_half_fov - a.tan_half_fov) * t;
            r.aspect       = a.aspect + (b.aspect - a.aspect) * t;
        }
        return r;
    }
};

struct NpcRenderEntry {
    uint64_t ptr = 0;
    uint32_t entity_handle = 0;
    Vec3 pos{};
    Vec3 feet{};
    Vec3 top{};
    float dist = 0.f;
    float hp_cur = 100.f;
    float hp_max = 100.f;
    bool is_cop = false;
    bool relationship_known = false;
    bool targetable = false;
    uint32_t relationship_hash = 0;
    uint32_t player_relationship_hash = 0;
    uint32_t damage_flags = 0;
    uint32_t damage_group_mode = 0;
    uint32_t damage_group_hash = 0;
    bool damage_query_known = false;
    bool can_be_damaged = false;
    bool player_damage_allowed = false;
    uint16_t skeleton_bone_count = 0;
    uint32_t skeleton_failure_flags = 0;
    uint8_t friendly_flags = 0;
    bool has_skeleton = false;
    uint32_t bone_valid_mask = 0; // Bitmask of valid joints [0..HUMAN_BONE_COUNT-1]
    uint32_t cover_tested_mask = 0;
    uint32_t cover_clear_mask = 0;
    std::array<float, HUMAN_BONE_COUNT> cover_color_strength{}; // Display only; never target admission.
    std::array<Vec3, HUMAN_BONE_COUNT> bones{};
    std::array<int16_t, HUMAN_BONE_COUNT> bone_indices{};

    bool bone_ok(uint8_t bid) const noexcept {
        return bid < HUMAN_BONE_COUNT && ((bone_valid_mask & (1U << bid)) != 0);
    }

    static NpcRenderEntry lerp(const NpcRenderEntry& a, const NpcRenderEntry& b, float t) noexcept {
        NpcRenderEntry r = b;
        // Guard against teleport/respawn discontinuities (> 4.5m in 1 frame)
        float dx = b.pos.x - a.pos.x, dy = b.pos.y - a.pos.y, dz = b.pos.z - a.pos.z;
        if (dx * dx + dy * dy + dz * dz > 20.25f) {
            return b;
        }
        r.pos  = lerp_vec3(a.pos, b.pos, t);
        r.feet = lerp_vec3(a.feet, b.feet, t);
        r.top  = lerp_vec3(a.top, b.top, t);
        r.dist = a.dist + (b.dist - a.dist) * t;
        uint32_t shared_mask = a.bone_valid_mask & b.bone_valid_mask;
        for (uint8_t i = 0; i < HUMAN_BONE_COUNT; ++i) {
            if (shared_mask & (1U << i)) {
                r.bones[i] = lerp_vec3(a.bones[i], b.bones[i], t);
            }
        }
        return r;
    }
};

struct VehicleRenderEntry {
    uint64_t ptr = 0;
    Vec3 pos{};
    float dist = 0.f;
};

struct ProtagonistFitnessInfo {
    bool valid = false;
    bool is_active = false;
    int strength = 65;       // Attr[30] & Attr[0] (25..100) — 力量训练 / 生命上限
    int cardio = 60;         // Attr[31] & Attr[1] (25..100) — 有氧运动 / 耐力上限
    int focus = 75;          // Attr[32] & Attr[2] (25..100) — 专注力 / 特殊能力上限
    int body = 55;           // Attr[33] & Attr[3] (10..100) — 身体&营养 / 体型肌肉度
    int strength_cd_sec = 0; // Activity type 4 remaining in-game seconds (锻炼结束 · 休息并恢复)
    int cardio_cd_sec = 0;   // Activity type 3 remaining in-game seconds (锻炼结束 · 休息并恢复)
    int focus_cd_sec = 0;    // Activity type 5/6 remaining in-game seconds
};

inline int fitness_rank_to_tier(int rank) noexcept {
    if (rank >= 100) return 4;
    if (rank >= 83)  return 3;
    if (rank >= 66)  return 2;
    return 1;
}

inline int fitness_tier_to_rank(int tier) noexcept {
    switch (std::clamp(tier, 1, 4)) {
        case 1:  return 55;
        case 2:  return 75;
        case 3:  return 88;
        default: return 100;
    }
}

inline const char* body_nutrition_stage_name(int rank) noexcept {
    if (rank >= 95) return "巅峰体魄";
    if (rank >= 72) return "健美强壮";
    if (rank >= 42) return "匀称标准";
    return "纤细偏瘦";
}

struct TelemetrySnapshot {
    bool connected = false;
    bool bullet_hook_ok = false;
    bool frame_hook_ok = false;
    bool dx12_hook_ok = false;
    DWORD pid = 0;
    uint64_t base = 0;

    float jason_val = 0.f;
    int jason_cond = 0;
    float lucia_val = 0.f;
    int lucia_cond = 0;

    int rel_val = 100;
    int rel_state = 3;

    ProtagonistFitnessInfo fitness[2]{}; // [0] = Jason, [1] = Lucia
    int active_protag = 0;               // 0 = Jason, 1 = Lucia

    float hp_cur = 130.f;
    float hp_max = 130.f;
    Vec3 player_pos{};
    int wanted_stars = 0;
    int max_wanted = 6;
    int clock_h = 12;
    int clock_m = 0;

    int64_t wallet_a = 0;
    int64_t wallet_b = 0;
    int64_t bank = 0;
    int64_t family_savings = 0;
};

struct Bookmark {
    std::string name;
    float x = 0.f, y = 0.f, z = 0.f;
};

inline bool ptr_ok(uint64_t p) noexcept {
    return p >= 0x10000ULL && p < 0x7FFFFFFFFFFFULL;
}

// SEH-guarded raw in-process memory accessors (zero syscalls, no C++ unwind objects in frame)
inline bool seh_read_raw(uint64_t addr, void* out, size_t sz) noexcept {
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(addr), sz);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool seh_write_raw(uint64_t addr, const void* src, size_t sz) noexcept {
    __try {
        std::memcpy(reinterpret_cast<void*>(addr), src, sz);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Must only be called on the GameThread (ENTITY::SET_ENTITY_COORDS on active vehicle or player ped)
inline bool seh_call_teleport_player_gt(uint64_t base, float wx, float wy, float wz) noexcept {
    if (!base) return false;
    using FnGetPlayerRef = void(__fastcall*)(uint64_t*);
    using FnResolveRef   = uint64_t(__fastcall*)(const uint64_t*);
    using FnGetVehRef    = void(__fastcall*)(uint64_t*, uint64_t, uint8_t);
    using FnSetCoords    = void(__fastcall*)(const uint64_t*, const float*, uint8_t, uint8_t, uint8_t, uint8_t, float);

    auto fn_p   = reinterpret_cast<FnGetPlayerRef>(base + RVA_GET_PLAYER_REF);
    auto fn_res = reinterpret_cast<FnResolveRef>(base + RVA_RESOLVE_ENT_REF);
    auto fn_v   = reinterpret_cast<FnGetVehRef>(base + RVA_GET_PED_VEH_REF);
    auto fn_set = reinterpret_cast<FnSetCoords>(base + RVA_SET_ENT_COORDS);

    __try {
        alignas(16) uint64_t ped_ref[2]{ 0, 0 };
        alignas(16) uint64_t veh_ref[2]{ 0, 0 };
        alignas(16) float pos4[4]{ wx, wy, wz, 0.f };
        fn_p(ped_ref);
        if (!ped_ref[0]) return false;
        uint64_t ped_ptr = fn_res(ped_ref);
        if (ped_ptr) {
            fn_v(veh_ref, ped_ptr, 0);
        }
        const uint64_t* tgt = veh_ref[0] ? veh_ref : ped_ref;
        fn_set(tgt, pos4, 0, 0, 0, 0, -1.0f);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool seh_call_get_clock_epoch(uint64_t base, int32_t& out_epoch) noexcept {
    if (!base) return false;
    using Fn = int32_t(__fastcall*)();
    auto fn = reinterpret_cast<Fn>(base + RVA_GET_CLOCK_EPOCH);
    __try {
        out_epoch = fn();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Must only be called on the GameThread (syncs CProtagonistEntry, CPedAttributeComponent, CStatsMgr & Event 0x233)
inline bool seh_call_protag_set_attr(uint64_t base, uint32_t lead_hash, int32_t attr_idx, int32_t new_rank) noexcept {
    if (!base) return false;
    using Fn = void(__fastcall*)(uint32_t, int32_t, int32_t);
    auto fn = reinterpret_cast<Fn>(base + RVA_PROTAG_SET_ATTR);
    __try {
        fn(lead_hash, attr_idx, new_rank);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Must only be called on the GameThread (ADD_TO_CLOCK_TIME)
inline bool seh_call_add_clock_time(uint64_t base, int32_t hours, int32_t mins, int32_t secs) noexcept {
    if (!base) return false;
    using Fn = void(__fastcall*)(int32_t, int32_t, int32_t);
    auto fn = reinterpret_cast<Fn>(base + RVA_ADD_CLOCK_TIME);
    __try {
        fn(hours, mins, secs);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool seh_call_set_max_wanted(uint64_t base, int32_t max_stars) noexcept {
    if (!base) return false;
    using Fn = void(__fastcall*)(int32_t);
    auto fn = reinterpret_cast<Fn>(base + RVA_SET_MAX_WANTED);
    __try {
        fn(max_stars);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Must only be called on the GameThread
inline bool seh_call_clear_wanted_ped(uint64_t base, uint64_t player_ped) noexcept {
    if (!base || !player_ped) return false;
    using Fn = void(__fastcall*)(uint64_t);
    auto fn = reinterpret_cast<Fn>(base + RVA_CLEAR_WANTED_PED);
    __try {
        fn(player_ped);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Must only be called on the GameThread
inline bool seh_call_reset_wanted_heat(uint64_t base, uint64_t comp4a, uint8_t full_reset) noexcept {
    if (!base || !comp4a) return false;
    using Fn = void(__fastcall*)(uint64_t, uint8_t);
    auto fn = reinterpret_cast<Fn>(base + RVA_RESET_WANTED_HEAT);
    __try {
        fn(comp4a, full_reset);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Must only be called on the GameThread
inline bool seh_call_is_player_in_heat(uint64_t base, uint64_t player_ped, bool& out_heat) noexcept {
    out_heat = false;
    if (!base || !player_ped) return false;
    using Fn = bool(__fastcall*)(uint64_t);
    auto fn = reinterpret_cast<Fn>(base + RVA_IS_PLAYER_IN_HEAT);
    __try {
        out_heat = fn(player_ped);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Pointer-based helpers verified against the local 1.0.2.1 native handlers.
// Script native handlers themselves take opaque 16-byte references, NOT CPed*.
constexpr uint64_t RVA_PED_REL_HASH = 0x00F31190; // void(uint32_t* outHash, CPed*)
constexpr uint64_t RVA_ENTITY_DAMAGE_COMPONENT = 0x052F71A0; // component*(uint32_t ecs), read-only
constexpr uint64_t RVA_PED_GROUP_REF = 0x05E8F3B0;
constexpr uint64_t RVA_PED_IN_GROUP = 0x04BE7A90;
constexpr uint64_t RVA_PED_IS_PLAYER_ECS = 0x04E52860;
constexpr uint64_t RVA_SECONDARY_PED_REF = 0x020F4DB0;
constexpr uint64_t RVA_RESOLVE_PED_REF = 0x0526E340;

struct TargetFacts {
    bool known = false;
    bool self = false;
    bool player_controlled = false;
    bool story_partner = false;
    bool same_group = false;
    bool same_relationship_group = false;
    uint32_t relationship_hash = 0;
    uint32_t player_relationship_hash = 0;
    bool damage_query_known = false;
    uint32_t damage_flags = 0;
    uint32_t damage_group_mode = 0;
    uint32_t damage_group_hash = 0;
};

inline bool same_nonzero_relationship(uint32_t a, uint32_t b) noexcept {
    return a != 0 && a == b;
}

inline bool damage_rules_allow_player(const TargetFacts& facts) noexcept {
    if (!facts.damage_query_known || !facts.player_relationship_hash ||
        (facts.damage_flags & 0x10U) != 0) return false;
    // These are damage restriction modes verified in 0x05419A0, NOT
    // unverified numeric relationship attitudes from another game.
    switch (facts.damage_group_mode) {
    case 0: return true;
    case 1: return facts.damage_group_hash != 0 &&
        facts.damage_group_hash != facts.player_relationship_hash;
    case 2: return facts.damage_group_hash != 0 &&
        facts.damage_group_hash == facts.player_relationship_hash;
    default: return false;
    }
}

inline bool target_is_eligible(const TargetFacts& facts) noexcept {
    if (!facts.known || facts.self || facts.player_controlled || facts.story_partner ||
        facts.same_group || facts.same_relationship_group) return false;
    if (!facts.relationship_hash || !facts.player_relationship_hash ||
        same_nonzero_relationship(facts.relationship_hash, facts.player_relationship_hash)) return false;
    // Ordinary non-teammates need not already be attacking the player.
    return damage_rules_allow_player(facts);
}

inline bool seh_read_target_damage(uint64_t component, TargetFacts& facts) noexcept {
    facts.damage_query_known = false;
    facts.damage_flags = facts.damage_group_mode = facts.damage_group_hash = 0;
    __try {
        // GET_ENTITY_CAN_BE_DAMAGED and the damage consumer both accept an
        // absent component. The pure ECS lookup does not create one.
        if (component != 0) {
            if (!ptr_ok(component)) return false;
            facts.damage_flags = *reinterpret_cast<const uint32_t*>(component + 0x10) |
                *reinterpret_cast<const uint32_t*>(component + 0x14);
            facts.damage_group_mode = *reinterpret_cast<const uint32_t*>(component + 0x18);
            facts.damage_group_hash = *reinterpret_cast<const uint32_t*>(component + 0x1C);
            if (facts.damage_group_mode > 2 ||
                (facts.damage_group_mode != 0 && facts.damage_group_hash == 0)) return false;
        }
        facts.damage_query_known = true;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct TargetFilterContext {
    uint64_t base = 0;
    uint64_t player = 0;
    alignas(16) uint64_t group_ref[2]{};
    uint64_t story_partner = 0;
    uint32_t relationship_hash = 0;
    bool valid = false;
};

inline bool seh_make_target_context(uint64_t base, uint64_t player, TargetFilterContext& out) noexcept {
    out = {};
    __try {
        if (!base || !ptr_ok(player)) return false;
        using FnHash = void(__fastcall*)(uint32_t*, uint64_t);
        using FnGroup = void(__fastcall*)(uint64_t*, uint64_t);
        using FnPartner = void(__fastcall*)(uint64_t*);
        using FnResolve = uint64_t(__fastcall*)(uint64_t*);
        out.base = base;
        out.player = player;
        reinterpret_cast<FnHash>(base + RVA_PED_REL_HASH)(&out.relationship_hash, player);
        if (!out.relationship_hash) return false;
        reinterpret_cast<FnGroup>(base + RVA_PED_GROUP_REF)(out.group_ref, player);
        alignas(16) uint64_t partner_ref[2]{};
        reinterpret_cast<FnPartner>(base + RVA_SECONDARY_PED_REF)(partner_ref);
        if (partner_ref[0] || partner_ref[1]) out.story_partner = reinterpret_cast<FnResolve>(base + RVA_RESOLVE_PED_REF)(partner_ref);
        out.valid = true;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out.valid = false;
        return false;
    }
}

inline bool seh_query_target_facts(const TargetFilterContext& ctx, uint64_t ped, TargetFacts& facts) noexcept {
    facts = {};
    __try {
        if (!ctx.valid || !ctx.base || !ctx.relationship_hash || !ptr_ok(ped)) return false;
        facts.player_relationship_hash = ctx.relationship_hash;
        facts.self = ped == ctx.player;
        facts.story_partner = ctx.story_partner != 0 && ped == ctx.story_partner;
        using FnIsPlayer = bool(__fastcall*)(uint32_t);
        const uint32_t ecs = *reinterpret_cast<const uint32_t*>(ped + 0x9C);
        facts.player_controlled = reinterpret_cast<FnIsPlayer>(ctx.base + RVA_PED_IS_PLAYER_ECS)(
            ecs);
        if (facts.self || facts.story_partner || facts.player_controlled) {
            facts.known = true;
            return true;
        }
        if (ctx.group_ref[0] || ctx.group_ref[1]) {
            using FnInGroup = bool(__fastcall*)(uint64_t, const uint64_t*, bool);
            facts.same_group = reinterpret_cast<FnInGroup>(ctx.base + RVA_PED_IN_GROUP)(ped, ctx.group_ref, false);
        }
        if (facts.same_group) {
            facts.known = true;
            return true;
        }
        using FnHash = void(__fastcall*)(uint32_t*, uint64_t);
        reinterpret_cast<FnHash>(ctx.base + RVA_PED_REL_HASH)(&facts.relationship_hash, ped);
        if (!facts.relationship_hash) return false;
        facts.same_relationship_group = same_nonzero_relationship(facts.relationship_hash, ctx.relationship_hash);
        if (facts.same_relationship_group) {
            facts.known = true;
            return true;
        }
        using FnDamage = uint64_t(__fastcall*)(uint32_t);
        const uint64_t damage = reinterpret_cast<FnDamage>(ctx.base + RVA_ENTITY_DAMAGE_COMPONENT)(ecs);
        if (!seh_read_target_damage(damage, facts)) return false;
        facts.known = true;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        facts.known = false;
        return false;
    }
}

inline bool seh_can_target_ped(uint64_t base, uint64_t player, uint64_t ped) noexcept {
    TargetFilterContext context{};
    TargetFacts facts{};
    return seh_make_target_context(base, player, context) &&
        seh_query_target_facts(context, ped, facts) && target_is_eligible(facts);
}

// IS_PED_HUMAN's verified native model-category predicate. Bounding-box height
// is not a reliable identity test (seated/variant models must not disappear).
inline bool seh_ped_is_human(uint64_t base, uint64_t ped, bool& human) noexcept {
    human = false;
    __try {
        if (!ptr_ok(base) || !ptr_ok(ped)) return false;
        const uint64_t archetype = *reinterpret_cast<const uint64_t*>(ped + 0x20);
        if (!ptr_ok(archetype)) return false;
        const uint32_t category = *reinterpret_cast<const uint32_t*>(archetype + 0x264);
        using FnHuman = bool(__fastcall*)(uint32_t);
        human = reinterpret_cast<FnHuman>(base + 0x04EAD9E0)(category);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline void multiply_viewport_matrix(const float a[4][4], const float b[4][4], float out[4][4]) noexcept {
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            out[row][col] = std::fma(a[row][2], b[2][col],
                std::fma(a[row][0], b[0][col],
                std::fma(a[row][3], b[3][col], a[row][1] * b[1][col])));
        }
    }
}

// Same four matrices as 1.0.2.1's RVA_VIEWPORT_BUILD_COLS, computed from a
// local copy. The native jitter setter calls a TLS-dependent rebuild routine;
// it is not safe to invoke that setter from the host Present thread.
inline bool build_viewport_cols_copy(const uint8_t* vp, float out_cols[4][4]) noexcept {
    alignas(16) float world[4][4], view[4][4], projection[4][4], screen[4][4];
    alignas(16) float view_projection[4][4], composite[4][4];
    std::memcpy(world, vp, sizeof(world));
    std::memcpy(view, vp + 0x40, sizeof(view));
    std::memcpy(projection, vp + 0x80, sizeof(projection));
    std::memcpy(screen, vp + 0x200, sizeof(screen));
    if (vp[0x714] == 1) {
        // Rebuild main projection's X/Y offsets without temporal jitter.
        // Derived from 0x04FA2370; the remaining projection entries are unchanged.
        std::memcpy(&projection[2][0], vp + 0x6F8, 2 * sizeof(float));
    }
    multiply_viewport_matrix(view, projection, view_projection);
    multiply_viewport_matrix(world, view_projection, composite);
    multiply_viewport_matrix(composite, screen, out_cols);
    float norm = 0.f;
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            if (!std::isfinite(out_cols[row][col])) return false;
            norm += std::fabs(out_cols[row][col]);
        }
    }
    return std::isfinite(norm) && norm > 1e-4f;
}

inline bool seh_build_viewport_cols_inproc(
    uint64_t base,
    uint64_t vp_addr,
    float out_cols[4][4]
) noexcept {
    __try {
        if (!base || !ptr_ok(vp_addr)) return false;
        alignas(32) uint8_t vp_copy[0x740]{};
        std::memcpy(vp_copy, reinterpret_cast<const void*>(vp_addr), 0x730);

        return build_viewport_cols_copy(vp_copy, out_cols);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Match 1.0.2.1's 0x51FCC50 wrapper: its viewport choice depends on the
// current GAME thread's TLS flags, not on which array index looks newest.
// This is called only by the game-frame producer, never by host Present.
inline bool seh_capture_native_viewport(uint64_t base, CameraData& camera) noexcept {
    __try {
        if (!base) return false;
        uint64_t viewport = 0;
        const uint64_t override_ptr = *reinterpret_cast<const uint64_t*>(base + RVA_VIEWPORT_OVERRIDE);
        if (ptr_ok(override_ptr)) {
            viewport = override_ptr + 0x10;
            camera.render_buf_idx = -2;
        } else {
            using FnSelect = int32_t(__fastcall*)();
            const int32_t index = reinterpret_cast<FnSelect>(base + RVA_VIEWPORT_SELECT)();
            if (index < 0 || index > 1) return false;
            viewport = base + RVA_VIEWPORT_ARR + static_cast<uint64_t>(index) * 0x730ULL;
            camera.render_buf_idx = index;
        }
        std::memcpy(camera.native_viewport, reinterpret_cast<const void*>(viewport), sizeof(camera.native_viewport));
        using FnJitter = void(__fastcall*)(void*, float, float);
        using FnBuild = void(__fastcall*)(const void*, float (*)[4]);
        reinterpret_cast<FnJitter>(base + RVA_VIEWPORT_STRIP_JITTER)(camera.native_viewport, 0.f, 0.f);
        reinterpret_cast<FnBuild>(base + RVA_VIEWPORT_BUILD_COLS)(camera.native_viewport, camera.vp_cols);
        float norm = 0.f;
        for (const auto& row : camera.vp_cols) {
            for (float value : row) {
                if (!std::isfinite(value)) return false;
                norm += std::fabs(value);
            }
        }
        if (!std::isfinite(norm) || norm <= 1e-4f) return false;
        camera.native_game_base = base;
        // Gameplay camera globals can belong to a different buffer or camera
        // override. Clip only against this native viewport's homogeneous W.
        camera.has_cam_plane = false;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool seh_project_native_viewport(const CameraData& camera, const Vec3& point, float out[4]) noexcept {
    __try {
        if (!camera.native_game_base) return false;
        alignas(16) const float world[4]{ point.x, point.y, point.z, 1.f };
        using FnProject = void(__fastcall*)(const void*, float*, const float*);
        reinterpret_cast<FnProject>(camera.native_game_base + RVA_VIEWPORT_PROJECT)(camera.native_viewport, out, world);
        return std::isfinite(out[0]) && std::isfinite(out[1]);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Diagnostic reference for the copied viewport. The full script-native path
// uses game TLS, so this must only run on the scene producer's game thread.
inline bool seh_project_current_native(uint64_t base, const Vec3& point, float& x, float& y) noexcept {
    __try {
        if (!base) return false;
        alignas(16) const float world[4]{ point.x, point.y, point.z, 1.f };
        using FnScreen = bool(__fastcall*)(const float*, float*, float*);
        return reinterpret_cast<FnScreen>(base + RVA_NATIVE_SCREEN_COORD)(world, &x, &y) &&
            std::isfinite(x) && std::isfinite(y);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// MetaPed rigs include clothing and facial attachments. The 1.0.2.1 skeleton
// layout and limits are corroborated by ACDevkit/Kerosene, src/bodyshape.cpp
// (ceb9154). A 512-bone ceiling incorrectly rejects these valid rigs.
struct SkeletonView {
    uint64_t object = 0;
    uint64_t pose = 0;
    uint64_t definition = 0;
    uint32_t bone_count = 0;
    int32_t pose_count = 0;
};

struct SkeletonBoneCache {
    uint64_t object = 0;
    uint64_t definition = 0;
    uint32_t entity_handle = 0;
    uint32_t bone_count = 0;
    uint64_t refreshed_ms = 0;
    uint32_t failure_flags = 0;
    std::array<int16_t, HUMAN_BONE_COUNT> indices{};
    SkeletonBoneCache() { indices.fill(-1); }
};

// A failed tag lookup is transient during model/pose setup. Retry only failed
// entries on the next scene sample; successful entries retain their cache.
template <typename Resolve>
inline void refresh_skeleton_indices(SkeletonBoneCache& cache, const SkeletonView& view,
    uint32_t handle, uint64_t now_ms, Resolve resolve) {
    const bool refresh_all = cache.object != view.object || cache.definition != view.definition ||
        cache.entity_handle != handle || cache.bone_count != view.bone_count ||
        now_ms - cache.refreshed_ms >= 1000ULL;
    for (uint8_t i = 0; i < HUMAN_BONE_COUNT; ++i) {
        if (!refresh_all && cache.indices[i] >= 0) continue;
        int32_t index = -1;
        cache.indices[i] = resolve(kHumanBoneTags[i], &index) && index >= 0 &&
            static_cast<uint32_t>(index) < view.bone_count ? static_cast<int16_t>(index) : -1;
    }
    if (refresh_all) {
        cache.object = view.object;
        cache.definition = view.definition;
        cache.entity_handle = handle;
        cache.bone_count = view.bone_count;
        cache.refreshed_ms = now_ms;
    }
}

inline bool seh_read_skeleton_view(uint64_t object, SkeletonView& out) noexcept {
    out = {};
    __try {
        if (!ptr_ok(object)) return false;
        out.object = object;
        out.pose = *reinterpret_cast<const uint64_t*>(object);
        out.definition = *reinterpret_cast<const uint64_t*>(object + 0x18);
        const uint32_t rig_count = *reinterpret_cast<const uint32_t*>(object + 0x1D0);
        out.bone_count = *reinterpret_cast<const uint32_t*>(object + 0x1D4);
        out.pose_count = *reinterpret_cast<const int32_t*>(object + 0x1D8);
        return ptr_ok(out.pose) && out.bone_count > 0 && out.bone_count <= 4096 &&
            rig_count <= out.bone_count && out.pose_count > 0 && out.pose_count <= 2048;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool seh_open_ped_skeleton(uint64_t base, uint64_t ped, SkeletonView& out) noexcept {
    out = {};
    __try {
        if (!base || !ptr_ok(ped)) return false;
        const uint64_t vt = *reinterpret_cast<const uint64_t*>(ped);
        if (vt < base || vt >= base + EXPECTED_IMAGE_SIZE) return false;
        const uint64_t getter = *reinterpret_cast<const uint64_t*>(vt + 0xA8);
        if (getter < base || getter >= base + EXPECTED_IMAGE_SIZE) return false;
        using FnGetSkel = uint64_t(__fastcall*)(uint64_t);
        return seh_read_skeleton_view(reinterpret_cast<FnGetSkel>(getter)(ped), out);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool seh_bone_has_pose(const SkeletonView& skel, int32_t index) noexcept {
    if (index < 0 || static_cast<uint32_t>(index) >= skel.bone_count) return false;
    const uint64_t slots = skel.pose + (2ULL * skel.pose_count + 1ULL) * 48ULL;
    int16_t slot = -1;
    return seh_read_raw(slots + static_cast<uint64_t>(index) * 2ULL, &slot, sizeof(slot)) &&
        // Native GetBonePos computes an unposed bone on demand when slot == -1.
        slot >= -1 && slot < skel.pose_count;
}

// SEH-guarded single-bone query used by CWeapon::CalcFireVec at the exact microsecond of firing
inline bool seh_query_ped_bone_inproc(
    uint64_t base,
    uint64_t ped,
    uint32_t bone_tag,
    int32_t cached_idx,
    int32_t* out_idx,
    float out_xyz[3]
) noexcept {
    __try {
        SkeletonView view{};
        if (!seh_open_ped_skeleton(base, ped, view)) return false;
        using FnTagToIdx   = bool(__fastcall*)(void*, uint32_t, int32_t*);
        using FnGetBonePos = void(__fastcall*)(void*, float*, int32_t);
        void* skel = reinterpret_cast<void*>(view.object);
        // A model/outfit may have changed since selection. Resolve the tag again
        // at firing time instead of trusting a previous skeleton's numeric index.
        (void)cached_idx;
        int32_t bidx = -1;
        auto fn_t2i = reinterpret_cast<FnTagToIdx>(base + RVA_BONE_TAG2IDX);
        if (!fn_t2i(skel, bone_tag, &bidx) || !seh_bone_has_pose(view, bidx)) return false;
        if (out_idx) *out_idx = bidx;

        alignas(16) float v4[4]{};
        reinterpret_cast<FnGetBonePos>(base + RVA_BONE_GETPOS)(skel, v4, bidx);
        if (!std::isfinite(v4[0]) || !std::isfinite(v4[1]) || !std::isfinite(v4[2])) return false;
        out_xyz[0] = v4[0];
        out_xyz[1] = v4[1];
        out_xyz[2] = v4[2];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Resolve and sample real joints; cache belongs to an entity/skeleton, not its archetype.
inline uint32_t seh_query_ped_skeleton_17(
    uint64_t base,
    uint64_t ped,
    const Vec3& ped_origin,
    SkeletonBoneCache& cache,
    Vec3 out_bones[HUMAN_BONE_COUNT]
) noexcept {
    cache.failure_flags = 0;
    __try {
        SkeletonView view{};
        if (!seh_open_ped_skeleton(base, ped, view)) { cache.failure_flags = 1; return 0; }
        using FnTagToIdx   = bool(__fastcall*)(void*, uint32_t, int32_t*);
        using FnGetBonePos = void(__fastcall*)(void*, float*, int32_t);
        void* skel = reinterpret_cast<void*>(view.object);
        const uint32_t handle = *reinterpret_cast<const uint32_t*>(ped + 0x9C);
        const uint64_t now_ms = GetTickCount64();
        const auto fn_t2i = reinterpret_cast<FnTagToIdx>(base + RVA_BONE_TAG2IDX);
        refresh_skeleton_indices(cache, view, handle, now_ms,
            [fn_t2i, skel](uint32_t tag, int32_t* index) { return fn_t2i(skel, tag, index); });

        auto fn_pos = reinterpret_cast<FnGetBonePos>(base + RVA_BONE_GETPOS);
        uint32_t mask = 0;
        alignas(16) float v4[4]{};
        for (uint8_t i = 0; i < HUMAN_BONE_COUNT; ++i) {
            int32_t idx = cache.indices[i];
            if (idx < 0) { cache.failure_flags |= 2; continue; }
            if (!seh_bone_has_pose(view, idx)) { cache.failure_flags |= 4; continue; }
            fn_pos(skel, v4, idx);
            if (!std::isfinite(v4[0]) || !std::isfinite(v4[1]) || !std::isfinite(v4[2])) {
                cache.failure_flags |= 8; continue;
            }
            float dx = v4[0] - ped_origin.x;
            float dy = v4[1] - ped_origin.y;
            float dz = v4[2] - ped_origin.z;
            if (dx * dx + dy * dy + dz * dz > 12.25f) { cache.failure_flags |= 16; continue; }
            out_bones[i] = { v4[0], v4[1], v4[2] };
            mask |= (1U << i);
        }
        return mask;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        cache.failure_flags |= 32;
        return 0;
    }
}

inline int morality_tier_index(float val, int cond) {
    if (cond == 3) return 4;
    if (cond == 1 || cond == 2) return 3;
    if (val > -10.f) return 0;
    if (val > -40.f) return 1;
    if (val > -70.f) return 2;
    return 3;
}

inline const char* morality_tier_name(float val, int cond) {
    switch (morality_tier_index(val, cond)) {
        case 0: return "1档 亮黄 · 职业老手 (Professional)";
        case 1: return "2档 橙色 · 冷酷惯犯 (Hardened)";
        case 2: return "3档 紫色 · 暴力狂徒 (Violent)";
        case 3: return (cond == 1 || cond == 2) ? "4档 裂纹 · 失控疯子 (Psycho)" : "4档 浅灰 · 失控疯子 (Psycho)";
        default: return "5档 深黑 · 无可救药 (已永久碎裂锁定)";
    }
}

inline const char* relationship_stage_name(int state) {
    switch (state) {
        case 0: return "0档 · 濒临破裂 (Running on Empty)";
        case 1: return "1档 · 犯罪搭档 (Partners in Crime)";
        case 2: return "2档 · 疯狂热恋 (Crazy in Love)";
        default: return "3档 · 烈焰热恋 (Hot Together · 满级)";
    }
}

// Pure In-Process GTA 6 Memory & Scene Engine (no external RPM/WPM bloat)
class GameEngine {
public:
    GameEngine() = default;

    bool mem_read(uint64_t addr, void* out, size_t sz) const noexcept {
        return ptr_ok(addr) && seh_read_raw(addr, out, sz);
    }

    bool mem_write(uint64_t addr, const void* data, size_t sz) const noexcept {
        return !read_only_ && ptr_ok(addr) && seh_write_raw(addr, data, sz);
    }

    template <typename T>
    bool read(uint64_t addr, T& out) const noexcept {
        return mem_read(addr, &out, sizeof(T));
    }

    template <typename T>
    T read_or(uint64_t addr, T fallback = T{}) const noexcept {
        T val{};
        return mem_read(addr, &val, sizeof(T)) ? val : fallback;
    }

    template <typename T>
    bool write(uint64_t addr, const T& val) const noexcept {
        return mem_write(addr, &val, sizeof(T));
    }

    bool verify_image(uint64_t base) const noexcept {
        if (read_or<uint16_t>(base) != 0x5A4D) return false;
        uint32_t pe_off = read_or<uint32_t>(base + 0x3C);
        if (!pe_off || pe_off > 0x1000) return false;
        uint64_t pe = base + pe_off;
        if (read_or<uint32_t>(pe) != 0x00004550 || read_or<uint16_t>(pe + 0x18) != 0x20B) return false;
        uint64_t opt = pe + 0x18;
        if (read_or<uint32_t>(opt + 56) != EXPECTED_IMAGE_SIZE) return false;
        uint32_t dbg_rva = read_or<uint32_t>(opt + 112 + 6 * 8);
        uint32_t dbg_sz  = read_or<uint32_t>(opt + 112 + 6 * 8 + 4);
        if (!dbg_rva || !dbg_sz) return false;
        uint32_t n = std::min<uint32_t>(16, dbg_sz / 28);
        for (uint32_t k = 0; k < n; ++k) {
            uint64_t entry = base + dbg_rva + k * 28;
            if (read_or<uint32_t>(entry + 12) != 2) continue;
            uint64_t cv = base + read_or<uint32_t>(entry + 20);
            if (read_or<uint32_t>(cv) == 0x53445352) {
                uint8_t guid[16]{};
                if (!mem_read(cv + 4, guid, 16)) return false;
                uint32_t age = read_or<uint32_t>(cv + 20);
                if (std::memcmp(guid, EXPECTED_GUID, 16) == 0 && age == 1) return true;
            }
        }
        return false;
    }

    bool ensure_connected(bool read_only = false) {
        std::lock_guard<std::recursive_mutex> lk(mtx_);
        read_only_ = read_only;
        pid_ = GetCurrentProcessId();
        if (base_ && verify_image(base_)) {
            return true;
        }
        base_ = 0;
        uint64_t at = 0x10000;
        MEMORY_BASIC_INFORMATION mbi{};
        while (at < 0x7FFFFFFF0000ULL) {
            if (VirtualQuery(reinterpret_cast<LPCVOID>(at), &mbi, sizeof(mbi)) == 0) break;
            uint64_t b = reinterpret_cast<uint64_t>(mbi.BaseAddress);
            uint64_t sz = std::max<uint64_t>(mbi.RegionSize, 0x1000ULL);
            if (mbi.State == MEM_COMMIT &&
                (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) == 0 &&
                (b % 0x10000ULL == 0)) {
                if (verify_image(b)) {
                    base_ = b;
                    return true;
                }
            }
            at = b + sz;
        }
        return false;
    }

    void bind_known_base(uint64_t base, bool read_only = true) noexcept {
        base_ = base;
        pid_ = GetCurrentProcessId();
        read_only_ = read_only;
    }

    DWORD pid() const noexcept { return pid_; }
    uint64_t base() const noexcept { return base_; }
    bool is_connected() const noexcept { return base_ != 0; }

    // --- Morality & Relationship ---
    uint64_t find_temper_struct(uint32_t lead_hash) const {
        if (!base_) return 0;
        uint64_t mgr = read_or<uint64_t>(base_ + RVA_CHAR_REL_MGR);
        if (!ptr_ok(mgr)) return 0;
        uint32_t count = read_or<uint32_t>(mgr + 0x148);
        uint64_t table = read_or<uint64_t>(mgr + 0x150);
        if (!count || count > 256 || !ptr_ok(table)) return 0;
        for (uint32_t gi = 0; gi < count; ++gi) {
            uint64_t grp = table + static_cast<uint64_t>(gi) * 0x1710ULL;
            uint8_t ctrl[16]{};
            if (!mem_read(grp, ctrl, 16)) continue;
            for (int si = 0; si < 16; ++si) {
                if (ctrl[si] < 0x80) {
                    uint64_t entry = grp + 0x10ULL + static_cast<uint64_t>(si) * 0x170ULL;
                    if (read_or<uint32_t>(entry) == lead_hash) {
                        return entry + 0x08ULL;
                    }
                }
            }
        }
        return 0;
    }

    bool read_morality(uint32_t lead_hash, float& out_val, int& out_cond) const {
        uint64_t cs = find_temper_struct(lead_hash);
        if (!ptr_ok(cs)) return false;
        return read(cs + 0x144, out_val) && read(cs + 0x148, out_cond);
    }

    bool set_morality(uint32_t lead_hash, float val, int cond = 0) const {
        uint64_t cs = find_temper_struct(lead_hash);
        if (!ptr_ok(cs)) return false;
        bool a = write<int32_t>(cs + 0x148, cond);
        bool b = write<float>(cs + 0x144, val);
        return a && b;
    }

    bool unlock_shatter(uint32_t lead_hash) const {
        uint64_t cs = find_temper_struct(lead_hash);
        return ptr_ok(cs) && write<int32_t>(cs + 0x148, 0);
    }

    bool read_relationship(int& out_val, int& out_state) const {
        if (!base_) return false;
        uint64_t mgr = read_or<uint64_t>(base_ + RVA_CHAR_REL_MGR);
        if (!ptr_ok(mgr)) return false;
        return read(mgr + 0x17C, out_val) && read(mgr + 0x194, out_state);
    }

    bool set_relationship(int state, int val) const {
        if (!base_) return false;
        uint64_t mgr = read_or<uint64_t>(base_ + RVA_CHAR_REL_MGR);
        if (!ptr_ok(mgr)) return false;
        write<int32_t>(mgr + 0x188, 100);
        write<int32_t>(mgr + 0x18C, 0);
        bool a = write<int32_t>(mgr + 0x17C, std::clamp(val, 0, 100));
        bool b = write<int32_t>(mgr + 0x194, std::clamp(state, 0, 3));
        return a && b;
    }

    // --- Protagonist Fitness (力量训练 / 有氧运动 / 专注力 / 身体&营养) & Workout Cooldowns ---
    int32_t get_clock_epoch_seconds() const noexcept {
        int32_t ep = 0;
        return seh_call_get_clock_epoch(base_, ep) ? ep : 0;
    }

    uint64_t resolve_ped_handle(uint32_t handle) const noexcept {
        if (!base_) return 0;
        uint32_t idx = handle & 0x1FFFFU;
        if (idx == 0x1FFFFU) return 0;
        uint64_t pool = read_or<uint64_t>(base_ + RVA_ENTITY_POOLS + 3 * 8);
        if (!ptr_ok(pool)) return 0;
        uint64_t storage = read_or<uint64_t>(pool);
        uint32_t elem    = read_or<uint32_t>(pool + 0x08);
        uint64_t flags   = read_or<uint64_t>(pool + 0x28);
        uint32_t occ     = read_or<uint32_t>(pool + 0x30);
        if (!ptr_ok(storage) || !ptr_ok(flags) || !elem || !occ) return 0;
        uint32_t fl = read_or<uint32_t>(flags + static_cast<uint64_t>(idx) * 4);
        if ((fl & occ) != occ) return 0;
        uint64_t ped = storage + static_cast<uint64_t>(idx) * elem;
        return (read_or<uint8_t>(ped + 0x30) == 3) ? ped : 0;
    }

    static uint64_t query_committed_span(uint64_t start, uint64_t max_bytes = 0x2000000ULL) noexcept {
        if (!ptr_ok(start)) return 0;
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<LPCVOID>(start), &mbi, sizeof(mbi))) return 0;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) return 0;
        PVOID alloc_base = mbi.AllocationBase;
        uint64_t end = reinterpret_cast<uint64_t>(mbi.BaseAddress) + mbi.RegionSize;
        while (end > start && (end - start) < max_bytes) {
            MEMORY_BASIC_INFORMATION nxt{};
            if (!VirtualQuery(reinterpret_cast<LPCVOID>(end), &nxt, sizeof(nxt))) break;
            if (nxt.State != MEM_COMMIT || nxt.AllocationBase != alloc_base ||
                (nxt.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) {
                break;
            }
            end = reinterpret_cast<uint64_t>(nxt.BaseAddress) + nxt.RegionSize;
        }
        return (end > start) ? std::min<uint64_t>(end - start, max_bytes) : 0;
    }

    bool validate_cooldown_ctrl(
        uint64_t ctrl,
        uint32_t uid,
        uint64_t gc_heap,
        uint64_t gc_end,
        uint64_t& out_arr,
        uint32_t& out_count
    ) const noexcept {
        if (!uid || ctrl < gc_heap || ctrl + 0x78ULL > gc_end || (ctrl & 7ULL) != 0) return false;
        if (read_or<uint32_t>(ctrl + 0x08) != uid) return false;
        uint64_t lw = read_or<uint64_t>(ctrl + 0x70);
        if (lw < gc_heap || lw + 0x20ULL > gc_end) return false;
        uint32_t lsz = read_or<uint32_t>(lw + 0x10, 0xFFFFU);
        if (lsz > 11U) return false;
        uint64_t arr = read_or<uint64_t>(lw + 0x08);
        if (arr < gc_heap || arr + 0x80ULL > gc_end) return false;
        if (read_or<uint64_t>(arr + 0x00) != (base_ + RVA_MANAGED_ARR_VT)) return false;
        if (read_or<uint64_t>(arr + 0x08) != 0x0000000B0000000BULL) return false;
        if (read_or<uint64_t>(arr + 0x10) != 8ULL) return false;
        out_arr = arr;
        out_count = lsz;
        return true;
    }

    bool find_cooldown_list(int who, uint32_t uid, uint64_t& out_arr, uint32_t& out_count) const noexcept {
        out_arr = 0;
        out_count = 0;
        if (!base_ || !uid || who < 0 || who > 1) return false;
        uint64_t gc_heap = read_or<uint64_t>(base_ + RVA_SCRIPT_GC_HEAP);
        uint64_t gc_span = query_committed_span(gc_heap, 0x2000000ULL);
        if (!gc_span || gc_span < 0x100ULL) return false;
        uint64_t gc_end = gc_heap + gc_span;

        uint64_t cached = cooldown_ctrl_cache_[who];
        if (cached && validate_cooldown_ctrl(cached, uid, gc_heap, gc_end, out_arr, out_count)) {
            return true;
        }

        constexpr size_t kChunk = 65536;
        alignas(8) uint8_t buf[kChunk + 0x80]{};
        for (uint64_t off = 0; off + 0x78ULL <= gc_span; off += kChunk) {
            size_t to_read = static_cast<size_t>(std::min<uint64_t>(kChunk + 0x78ULL, gc_span - off));
            if (!mem_read(gc_heap + off, buf, to_read)) continue;
            size_t limit = (to_read >= 0x78) ? (to_read - 0x78) : 0;
            for (size_t rel = 0; rel <= limit; rel += 8) {
                uint32_t cand_uid = 0;
                std::memcpy(&cand_uid, buf + rel + 0x08, 4);
                if (cand_uid == uid) {
                    uint64_t cand_ctrl = gc_heap + off + rel;
                    if (validate_cooldown_ctrl(cand_ctrl, uid, gc_heap, gc_end, out_arr, out_count)) {
                        cooldown_ctrl_cache_[who] = cand_ctrl;
                        return true;
                    }
                }
            }
        }
        return false;
    }

    bool read_fitness_state(int who, uint32_t lead_hash, ProtagonistFitnessInfo& out) const {
        out = ProtagonistFitnessInfo{};
        uint64_t cs = find_temper_struct(lead_hash);
        if (!ptr_ok(cs)) return false;
        uint64_t entry = cs - 0x08ULL;

        int32_t ranks[4]{ 65, 60, 75, 55 };
        if (!mem_read(entry + 0xB0ULL + 30ULL * 4ULL, ranks, sizeof(ranks))) {
            return false;
        }

        uint32_t uid = read_or<uint32_t>(entry + 0x14);
        uint32_t ped_h = read_or<uint32_t>(entry + 0x144, 0xFFFFFFFFU);
        uint64_t ped = resolve_ped_handle(ped_h);
        uint64_t cur_player = get_player_ped();
        out.is_active = (ped != 0 && ped == cur_player);

        if (ped) {
            uint32_t ecs_h = read_or<uint32_t>(ped + 0x9C);
            uint64_t comp08 = get_ped_ecs(ecs_h, 0x08);
            if (ptr_ok(comp08)) {
                for (int k = 0; k < 4; ++k) {
                    uint64_t ep = read_or<uint64_t>(comp08 + 0x30ULL + static_cast<uint64_t>(30 + k) * 8ULL);
                    if (ptr_ok(ep)) {
                        ranks[k] = read_or<int32_t>(ep + 0x18, ranks[k]);
                    }
                }
            }
        }

        out.valid    = true;
        out.strength = std::clamp<int>(ranks[0], 25, 100);
        out.cardio   = std::clamp<int>(ranks[1], 25, 100);
        out.focus    = std::clamp<int>(ranks[2], 25, 100);
        out.body     = std::clamp<int>(ranks[3], 10, 100);

        int32_t now_ep = get_clock_epoch_seconds();
        uint64_t arr = 0;
        uint32_t lsz = 0;
        if (find_cooldown_list(who, uid, arr, lsz) && lsz > 0) {
            int32_t slots[22]{};
            if (mem_read(arr + 0x28ULL, slots, static_cast<size_t>(lsz) * 8ULL)) {
                for (uint32_t i = 0; i < lsz; ++i) {
                    int32_t exp_ep   = slots[i * 2 + 0];
                    int32_t act_type = slots[i * 2 + 1];
                    int rem = (exp_ep > now_ep && now_ep > 0) ? static_cast<int>(exp_ep - now_ep) : 0;
                    if (act_type == 4) {
                        out.strength_cd_sec = std::max(out.strength_cd_sec, rem);
                    } else if (act_type == 3) {
                        out.cardio_cd_sec = std::max(out.cardio_cd_sec, rem);
                    } else if (act_type == 5 || act_type == 6) {
                        out.focus_cd_sec = std::max(out.focus_cd_sec, rem);
                    }
                }
            }
        }
        return true;
    }

    int clear_workout_cooldowns(int who, uint32_t lead_hash) const {
        uint64_t cs = find_temper_struct(lead_hash);
        if (!ptr_ok(cs)) return 0;
        uint32_t uid = read_or<uint32_t>((cs - 0x08ULL) + 0x14ULL);
        uint64_t arr = 0;
        uint32_t lsz = 0;
        if (!find_cooldown_list(who, uid, arr, lsz) || lsz == 0) return 0;

        int32_t slots[22]{};
        if (!mem_read(arr + 0x28ULL, slots, static_cast<size_t>(lsz) * 8ULL)) return 0;
        int cleared = 0;
        for (uint32_t i = 0; i < lsz; ++i) {
            int32_t exp_ep   = slots[i * 2 + 0];
            int32_t act_type = slots[i * 2 + 1];
            if ((act_type == 3 || act_type == 4 || act_type == 5 || act_type == 6) && exp_ep != 0) {
                if (write<int32_t>(arr + 0x28ULL + static_cast<uint64_t>(i) * 8ULL, 0)) {
                    ++cleared;
                }
            }
        }
        return cleared;
    }

    // Call ONLY on GameThread (OnGameThreadFrameTick): invokes RVA_PROTAG_SET_ATTR for both paired attributes
    bool set_fitness_category_gt(uint32_t lead_hash, int cat_idx, int rank) const noexcept {
        if (!base_ || cat_idx < 0 || cat_idx > 3) return false;
        int lo = (cat_idx == 3) ? 10 : 25;
        int r  = std::clamp(rank, lo, 100);
        bool ok1 = seh_call_protag_set_attr(base_, lead_hash, 30 + cat_idx, r);
        bool ok2 = seh_call_protag_set_attr(base_, lead_hash, cat_idx, r);
        return ok1 && ok2;
    }

    // Direct memory fallback if GameThread hook is not active yet
    bool set_fitness_category_direct(uint32_t lead_hash, int cat_idx, int rank) const {
        if (!base_ || cat_idx < 0 || cat_idx > 3) return false;
        uint64_t cs = find_temper_struct(lead_hash);
        if (!ptr_ok(cs)) return false;
        uint64_t entry = cs - 0x08ULL;
        int lo = (cat_idx == 3) ? 10 : 25;
        int32_t r = static_cast<int32_t>(std::clamp(rank, lo, 100));

        uint64_t ped = resolve_ped_handle(read_or<uint32_t>(entry + 0x144, 0xFFFFFFFFU));
        uint64_t comp08 = ped ? get_ped_ecs(read_or<uint32_t>(ped + 0x9C), 0x08) : 0;

        bool ok = true;
        for (int attr_idx : { cat_idx, 30 + cat_idx }) {
            ok = write<int32_t>(entry + 0xB0ULL + static_cast<uint64_t>(attr_idx) * 4ULL, r) && ok;
            if (ptr_ok(comp08)) {
                uint64_t ep = read_or<uint64_t>(comp08 + 0x30ULL + static_cast<uint64_t>(attr_idx) * 8ULL);
                if (ptr_ok(ep)) {
                    int32_t curve[3]{ r, r, std::min<int32_t>(100, r + 1) };
                    ok = write<int32_t>(ep + 0x18ULL, r) && ok;
                    ok = mem_write(ep + 0x2CULL, curve, sizeof(curve)) && ok;
                }
            }
        }
        return ok;
    }

    // Call ONLY on GameThread (OnGameThreadFrameTick)
    bool advance_clock_hours_gt(int hours) const noexcept {
        if (!base_) return false;
        return seh_call_add_clock_time(base_, hours, 0, 0);
    }

    // --- Player & ECS ---
    uint64_t get_player_ped() const noexcept {
        if (!base_) return 0;
        uint64_t lp = read_or<uint64_t>(base_ + RVA_LOCAL_PLAYER);
        if (!ptr_ok(lp)) return 0;
        uint32_t handle = read_or<uint32_t>(lp + 0x9C, 0xFFFFFFFFU);
        uint32_t idx = handle & 0x1FFFFU;
        if (idx == 0x1FFFFU) return 0;
        uint64_t pool = read_or<uint64_t>(base_ + RVA_ENTITY_POOLS + 3 * 8);
        if (!ptr_ok(pool)) return 0;
        uint64_t storage = read_or<uint64_t>(pool);
        uint32_t elem    = read_or<uint32_t>(pool + 0x08);
        uint64_t flags   = read_or<uint64_t>(pool + 0x28);
        uint32_t occ     = read_or<uint32_t>(pool + 0x30);
        if (!ptr_ok(storage) || !ptr_ok(flags) || !elem || !occ) return 0;
        uint32_t fl = read_or<uint32_t>(flags + static_cast<uint64_t>(idx) * 4);
        if ((fl & occ) != occ) return 0;
        uint64_t ped = storage + static_cast<uint64_t>(idx) * elem;
        if (read_or<uint8_t>(ped + 0x30) != 3) return 0;
        return ped;
    }

    bool get_world_pos(uint64_t ent, Vec3& out) const noexcept {
        uint8_t b[16]{};
        if (!mem_read(ent + 0x70, b, 16)) return false;
        float lx, ly, lz;
        int16_t cx, cy;
        std::memcpy(&lx, b + 0, 4);
        std::memcpy(&ly, b + 4, 4);
        std::memcpy(&lz, b + 8, 4);
        std::memcpy(&cx, b + 12, 2);
        std::memcpy(&cy, b + 14, 2);
        out = { lx + cx * 32.f, ly + cy * 32.f, lz };
        return true;
    }

    bool set_world_pos_direct(uint64_t ent, float wx, float wy, float wz) const noexcept {
        if (!ptr_ok(ent)) return false;
        int16_t cx = static_cast<int16_t>(std::lround(wx / 32.f));
        int16_t cy = static_cast<int16_t>(std::lround(wy / 32.f));
        float lx = wx - cx * 32.f;
        float ly = wy - cy * 32.f;
        uint8_t b[16]{};
        std::memcpy(b + 0, &lx, 4);
        std::memcpy(b + 4, &ly, 4);
        std::memcpy(b + 8, &wz, 4);
        std::memcpy(b + 12, &cx, 2);
        std::memcpy(b + 14, &cy, 2);
        float w3[3]{ wx, wy, wz };

        auto sync_ent = [&](uint64_t e) {
            bool ok_e = mem_write(e + 0x70, b, 16);
            uint64_t ph = read_or<uint64_t>(e + 0x38);
            if (ptr_ok(ph)) {
                mem_write(ph + 0x80, b, 16);
                mem_write(ph + 0x90, w3, 12);
            }
            return ok_e;
        };

        bool ok = sync_ent(ent);
        if (read_or<uint8_t>(ent + 0x30) == 3) {
            uint32_t ecs_h = read_or<uint32_t>(ent + 0x9C);
            uint64_t c25 = get_ped_ecs(ecs_h, 0x25);
            if (ptr_ok(c25)) {
                mem_write(c25 + 0xB0, w3, 12);
                mem_write(c25 + 0x140, w3, 12);
                mem_write(c25 + 0x1B0, w3, 12);
            }
            uint64_t c32 = get_ped_ecs(ecs_h, 0x32);
            if (ptr_ok(c32)) {
                mem_write(c32 + 0x70, w3, 12);
                mem_write(c32 + 0xE0, w3, 12);
            }
            uint64_t c38 = get_ped_ecs(ecs_h, 0x38);
            if (ptr_ok(c38)) {
                uint64_t sub38 = read_or<uint64_t>(c38 + 0x28);
                if (ptr_ok(sub38)) {
                    mem_write(sub38 + 0x80, b, 16);
                    mem_write(sub38 + 0x90, w3, 12);
                }
            }
            uint64_t c47 = get_ped_ecs(ecs_h, 0x47);
            if (ptr_ok(c47)) {
                uint32_t fl47 = read_or<uint32_t>(c47 + 0x10);
                uint64_t veh = (fl47 & 0x20U) ? read_or<uint64_t>(c47 + 0x898)
                             : ((fl47 & 0x800U) ? read_or<uint64_t>(c47 + 0x8E8) : 0);
                if (ptr_ok(veh) && read_or<uint8_t>(veh + 0x30) == 2) {
                    sync_ent(veh);
                }
            }
        }
        return ok;
    }

    // Call ONLY on GameThread (OnGameThreadFrameTick)
    bool teleport_player_gt(float wx, float wy, float wz) const noexcept {
        return base_ && seh_call_teleport_player_gt(base_, wx, wy, wz);
    }

    uint64_t get_ped_ecs(uint32_t ecs_h, uint32_t comp_id, uint32_t stride, uint64_t idx_tbl, uint64_t pools) const noexcept {
        if ((ecs_h & 0x3E0000U) != 0x60000U || !stride || !ptr_ok(idx_tbl) || !ptr_ok(pools)) return 0;
        uint32_t slot = ecs_h & 0x1FFFFU;
        uint16_t cidx = read_or<uint16_t>(idx_tbl + static_cast<uint64_t>(slot * stride + comp_id) * 2, 0xFFFFU);
        if (cidx == 0xFFFFU) return 0;
        uint64_t storage = read_or<uint64_t>(pools + comp_id * 16ULL);
        uint64_t elem_sz = read_or<uint64_t>(pools + comp_id * 16ULL + 8ULL);
        if (!ptr_ok(storage) || !elem_sz) return 0;
        return storage + static_cast<uint64_t>(cidx) * elem_sz;
    }

    uint64_t get_ped_ecs(uint32_t ecs_h, uint32_t comp_id) const noexcept {
        if (!base_) return 0;
        return get_ped_ecs(
            ecs_h, comp_id,
            read_or<uint32_t>(base_ + RVA_ECS_STRIDE),
            read_or<uint64_t>(base_ + RVA_ECS_IDX_TBL),
            read_or<uint64_t>(base_ + RVA_ECS_POOLS)
        );
    }

    bool get_ped_health(uint32_t ecs_h, float& cur, float& mx) const noexcept {
        if (!base_ || !ecs_h) return false;
        uint32_t etype = (ecs_h >> 17) & 0x1FU;
        uint32_t eslot = ecs_h & 0x1FFFFU;
        uint64_t tbl = base_ + RVA_GENERIC_ECS + static_cast<uint64_t>(etype) * 0x238ULL;
        uint32_t stride = read_or<uint32_t>(tbl + 0x14);
        uint8_t cid = read_or<uint8_t>(tbl + 0x4D, 0xFFU);
        uint64_t idx_arr = read_or<uint64_t>(tbl + 0x20);
        uint64_t pools_arr = read_or<uint64_t>(tbl + 0x30);
        if (!stride || cid == 0xFFU || !ptr_ok(idx_arr) || !ptr_ok(pools_arr)) return false;
        uint16_t cidx = read_or<uint16_t>(idx_arr + static_cast<uint64_t>(eslot * stride + cid) * 2, 0xFFFFU);
        if (cidx == 0xFFFFU) return false;
        uint64_t cstorage = read_or<uint64_t>(pools_arr + static_cast<uint64_t>(cid) * 16ULL);
        uint64_t elem_sz  = read_or<uint64_t>(pools_arr + static_cast<uint64_t>(cid) * 16ULL + 8ULL);
        if (!ptr_ok(cstorage) || !elem_sz) return false;
        uint64_t hcomp = cstorage + static_cast<uint64_t>(cidx) * elem_sz;
        uint64_t p1 = read_or<uint64_t>(hcomp + 0x20);
        uint64_t p2 = ptr_ok(p1) ? read_or<uint64_t>(p1 + 0x68) : 0;
        if (!ptr_ok(p2)) return false;
        return read(p2 + 0x40, cur) && read(p2 + 0x38, mx);
    }

    // --- Combat & Survival Toggles ---
    static uint8_t encode_ammo_flag(uint8_t key_2bd, bool enabled) noexcept {
        uint32_t dl = enabled ? 0xEFU : 0xFFU;
        uint32_t al = ((static_cast<uint32_t>(key_2bd) << 1) | (static_cast<uint32_t>(key_2bd) >> 7)) & 0xFFU;
        uint32_t r8 = al & 3U;
        uint32_t r9 = r8 + 5U;
        r8 ^= 3U;
        uint32_t enc = (((dl << r8) & 0xFFU) | (dl >> r9)) ^ al;
        return static_cast<uint8_t>(enc & 0xFFU);
    }

    bool set_infinite_ammo(bool on) const {
        uint64_t ped = get_player_ped();
        if (!ped) return false;
        uint32_t ecs_h = read_or<uint32_t>(ped + 0x9C);
        bool ok = false;
        uint64_t wm = get_ped_ecs(ecs_h, 0x0F);
        if (ptr_ok(wm)) {
            uint32_t cur = 0;
            if (read(wm + 0x15D4, cur)) {
                uint32_t nxt = on ? (cur | 0x800U) : (cur & ~0x800U);
                ok = write(wm + 0x15D4, nxt) || ok;
            }
        }
        uint64_t c26 = get_ped_ecs(ecs_h, 0x26);
        uint64_t inv = ptr_ok(c26) ? read_or<uint64_t>(c26 + 0x18) : 0;
        if (ptr_ok(inv)) {
            uint64_t am = inv + 0x190ULL;
            uint8_t b2be = 0;
            if (read(am + 0x2BE, b2be)) {
                write<uint8_t>(am + 0x2BE, on ? (b2be | 1U) : (b2be & 0xFEU));
            }
            uint8_t key = 0;
            if (read(am + 0x2BD, key)) {
                write<uint8_t>(am + 0x2BC, encode_ammo_flag(key, on));
                ok = true;
            }
        }
        return ok;
    }

    bool set_god_mode(bool on) const {
        uint64_t ped = get_player_ped();
        if (!ped) return false;
        uint64_t c20 = get_ped_ecs(read_or<uint32_t>(ped + 0x9C), 0x20);
        uint64_t dt = ptr_ok(c20) ? read_or<uint64_t>(c20 + 0x110) : 0;
        if (!ptr_ok(dt)) return false;
        float scale = on ? 0.f : 1.f;
        bool ok = true;
        for (int t = 0; t < 19; ++t) {
            ok = write<float>(dt + 0xE4ULL + t * 12ULL, scale) && ok;
        }
        return ok;
    }

    bool set_never_wanted(bool on) const {
        if (!base_) return false;
        if (seh_call_set_max_wanted(base_, on ? 0 : 6)) {
            return true;
        }
        bool a = write<int32_t>(base_ + RVA_MAX_WANTED, on ? 0 : 6);
        bool b = write<int32_t>(base_ + RVA_MAX_WANTED_SCORE, on ? 0 : 13255);
        return a && b;
    }

    // Direct fallback if GameThread callback is not yet active:
    // Zero crime score (+0x5F28) ONLY — never overwrite +0x5F2C directly so CWanted::Update (0x009B1440)
    // observes old_stars != 0 and fires 0x056E3A80 to clear HUD stars and police dispatch cleanly.
    bool clear_wanted() const {
        uint64_t ped = get_player_ped();
        if (!ped) return false;
        uint64_t c4a = get_ped_ecs(read_or<uint32_t>(ped + 0x9C), 0x4A);
        return ptr_ok(c4a) && write<int32_t>(c4a + 0x5F28, 0);
    }

    // Call ONLY on GameThread (OnGameThreadFrameTick): wipes 1..6 stars, crime score, police aggro, Heat search zone & recognition tags
    bool clear_wanted_gt() const noexcept {
        if (!base_) return false;
        uint64_t ped = get_player_ped();
        if (!ped) return false;
        uint64_t c4a = get_ped_ecs(read_or<uint32_t>(ped + 0x9C), 0x4A);
        bool ok1 = seh_call_clear_wanted_ped(base_, ped);
        bool ok2 = ptr_ok(c4a) ? seh_call_reset_wanted_heat(base_, c4a, 1) : false;
        return ok1 || ok2;
    }

    // Call ONLY on GameThread (OnGameThreadFrameTick) when never_wanted is enabled
    void enforce_never_wanted_gt() const noexcept {
        if (!base_) return;
        if (read_or<int32_t>(base_ + RVA_MAX_WANTED_SCORE, -1) != 0 ||
            read_or<int32_t>(base_ + RVA_MAX_WANTED, -1) != 0) {
            seh_call_set_max_wanted(base_, 0);
        }
        uint64_t ped = get_player_ped();
        if (!ped) return;
        uint64_t c4a = get_ped_ecs(read_or<uint32_t>(ped + 0x9C), 0x4A);
        if (!ptr_ok(c4a)) return;
        bool in_heat = false;
        seh_call_is_player_in_heat(base_, ped, in_heat);
        if (read_or<int32_t>(c4a + 0x5F28) > 0 || read_or<int32_t>(c4a + 0x5F2C) > 0 || in_heat) {
            seh_call_clear_wanted_ped(base_, ped);
            if (in_heat) {
                seh_call_reset_wanted_heat(base_, c4a, 1);
            }
        }
    }

    // --- Wallet & BuckMe Bank ---
    struct MoneyInfo {
        int64_t wallet[2]{ 0, 0 };
        std::vector<uint64_t> wallet_ptrs[2];
        int64_t bank = 0;
        std::vector<uint64_t> bank_ptrs;
        int64_t family_savings = 0;
        uint64_t cash_def = 0;
    };

    bool scan_money(MoneyInfo& out) const {
        out = MoneyInfo{};
        uint64_t ped = get_player_ped();
        if (!ped) return false;
        uint64_t c26 = get_ped_ecs(read_or<uint32_t>(ped + 0x9C), 0x26);
        uint64_t inv = ptr_ok(c26) ? read_or<uint64_t>(c26 + 0x18) : 0;
        uint64_t c   = ptr_ok(inv) ? read_or<uint64_t>(inv + 0x10) : 0;
        if (!ptr_ok(c)) return false;
        uint32_t ngrp = std::min<uint32_t>(read_or<uint32_t>(c + 0x60), 4096);
        uint64_t grps = read_or<uint64_t>(c + 0x68);
        if (!ngrp || !ptr_ok(grps)) return false;

        std::vector<uint8_t> raw(ngrp * 400ULL);
        if (!mem_read(grps, raw.data(), raw.size())) return false;

        struct RawItem {
            uint32_t hash;
            uint64_t parent;
            uint32_t slot;
            int64_t qty;
            uint64_t def;
        };
        std::unordered_map<uint64_t, RawItem> items;
        items.reserve(ngrp * 4);

        for (uint32_t gi = 0; gi < ngrp; ++gi) {
            size_t bo = static_cast<size_t>(gi) * 400;
            for (int k = 0; k < 16; ++k) {
                if (raw[bo + k] >= 0x80) continue;
                uint64_t iptr = 0;
                std::memcpy(&iptr, &raw[bo + 16 + k * 24 + 16], 8);
                if (!ptr_ok(iptr)) continue;
                uint8_t ib[0x30]{};
                if (!mem_read(iptr + 0x18, ib, sizeof(ib))) continue;
                int64_t qty = 0;
                uint64_t par = 0, dptr = 0;
                uint32_t slot = 0;
                std::memcpy(&qty, ib + 0x00, 8);
                std::memcpy(&par, ib + 0x18, 8);
                std::memcpy(&dptr, ib + 0x20, 8);
                std::memcpy(&slot, ib + 0x28, 4);
                uint32_t ihash = ptr_ok(dptr) ? read_or<uint32_t>(dptr + 0x08) : 0;
                items[iptr] = { ihash, par, slot, qty, dptr };
            }
        }

        auto char_of = [&](uint64_t p) -> int {
            for (int d = 0; d < 8; ++d) {
                auto it = items.find(p);
                if (it == items.end()) return -1;
                if (it->second.slot == CHAR_SLOT_0) return 0;
                if (it->second.slot == CHAR_SLOT_1) return 1;
                p = it->second.parent;
            }
            return -1;
        };

        std::unordered_set<uint64_t> accts;
        std::unordered_set<uint64_t> family_accts;
        for (const auto& [ptr, it] : items) {
            auto pit = items.find(it.parent);
            if (pit == items.end()) continue;
            if (pit->second.hash == ITEM_BANKS) {
                accts.insert(ptr);
            } else if (pit->second.hash == ITEM_FAMILY_SAVINGS) {
                family_accts.insert(ptr);
            }
        }

        std::vector<std::pair<int64_t, uint64_t>> bank_nodes;
        for (const auto& [ptr, it] : items) {
            if (it.hash != ITEM_CASH) continue;
            if (!out.cash_def && ptr_ok(it.def)) out.cash_def = it.def;
            if (it.slot == SLOT_WALLET) {
                int who = char_of(it.parent);
                if (who == 0 || who == 1) {
                    out.wallet[who] += it.qty;
                    out.wallet_ptrs[who].push_back(ptr);
                }
            } else if (accts.count(it.parent)) {
                out.bank += it.qty;
                bank_nodes.emplace_back(buckme_checking_slot_default_cap(it.slot), ptr);
            } else if (family_accts.count(it.parent)) {
                out.family_savings += it.qty;
            }
        }
        std::sort(bank_nodes.begin(), bank_nodes.end(),
            [](const auto& a, const auto& b) { return a.first > b.first; });
        for (const auto& kv : bank_nodes) {
            out.bank_ptrs.push_back(kv.second);
        }
        return true;
    }

    bool set_wallet_cash(int who, int64_t amount) const {
        MoneyInfo m;
        if (!scan_money(m) || m.wallet_ptrs[who].empty()) return false;
        int64_t others = 0;
        for (size_t i = 1; i < m.wallet_ptrs[who].size(); ++i) {
            others += read_or<int64_t>(m.wallet_ptrs[who][i] + 0x18);
        }
        int64_t first = std::max<int64_t>(1, amount - others);
        return write<int64_t>(m.wallet_ptrs[who][0] + 0x18, first);
    }

    bool set_bank_balance(int64_t amount) const {
        MoneyInfo m;
        if (!scan_money(m) || m.bank_ptrs.empty()) return false;
        amount = std::clamp<int64_t>(amount, 1, 999'999'999LL);
        if (ptr_ok(m.cash_def)) {
            uint64_t tbl = read_or<uint64_t>(m.cash_def + 0x40);
            uint16_t n   = read_or<uint16_t>(m.cash_def + 0x48);
            if (ptr_ok(tbl) && n > 0 && n <= 64) {
                std::vector<uint8_t> raw(n * 16ULL);
                if (mem_read(tbl, raw.data(), raw.size())) {
                    int64_t req_cap = std::max<int64_t>(2'000'000LL, amount);
                    for (uint16_t i = 0; i < n; ++i) {
                        int64_t cur_cap = 0;
                        uint32_t sl = 0;
                        std::memcpy(&cur_cap, &raw[i * 16], 8);
                        std::memcpy(&sl, &raw[i * 16 + 8], 4);
                        if (buckme_checking_slot_default_cap(sl) > 0 && cur_cap < req_cap) {
                            write<int64_t>(tbl + i * 16ULL, req_cap);
                        }
                    }
                }
            }
        }
        int64_t others = 0;
        for (size_t i = 1; i < m.bank_ptrs.size(); ++i) {
            others += read_or<int64_t>(m.bank_ptrs[i] + 0x18);
        }
        int64_t first = std::max<int64_t>(1, amount - others);
        return write<int64_t>(m.bank_ptrs[0] + 0x18, first);
    }

    bool set_wallet_cap_unlocked(bool unlock) const {
        MoneyInfo m;
        if (!scan_money(m) || !ptr_ok(m.cash_def)) return false;
        uint64_t tbl = read_or<uint64_t>(m.cash_def + 0x40);
        uint16_t n   = read_or<uint16_t>(m.cash_def + 0x48);
        if (!ptr_ok(tbl) || !n || n > 64) return false;
        std::vector<uint8_t> raw(n * 16ULL);
        if (!mem_read(tbl, raw.data(), raw.size())) return false;
        for (uint16_t i = 0; i < n; ++i) {
            uint32_t sl = 0;
            std::memcpy(&sl, &raw[i * 16 + 8], 4);
            if (sl == SLOT_WALLET) {
                int64_t target = unlock ? 0x7FFFFFFFLL : 20000LL;
                return write<int64_t>(tbl + i * 16ULL, target);
            }
        }
        return false;
    }

    // Game-frame producer only: native viewport selection/jitter uses game TLS.
    CameraData read_camera() const noexcept {
        CameraData c{};
        if (!base_) return c;

        // 1. Gameplay camera plane (behind-camera plane clip + fallback)
        uint8_t b[0x54]{};
        int32_t rs[2]{};
        if (mem_read(base_ + RVA_CAMERA, b, sizeof(b)) && mem_read(base_ + RVA_RENDER_SIZE, rs, sizeof(rs))) {
            std::memcpy(&c.fov, b + 0x50, 4);
            if (c.fov >= 1.f && c.fov <= 170.f) {
                c.render_w = rs[0];
                c.render_h = rs[1];
                c.aspect = (rs[0] > 0 && rs[1] > 0) ? (static_cast<float>(rs[0]) / static_cast<float>(rs[1])) : (16.f / 9.f);
                std::memcpy(&c.right, b + 0x00, 12);
                std::memcpy(&c.fwd,   b + 0x10, 12);
                std::memcpy(&c.up,    b + 0x20, 12);
                float lx, ly, lz;
                int16_t cx, cy;
                std::memcpy(&lx, b + 0x30, 4);
                std::memcpy(&ly, b + 0x34, 4);
                std::memcpy(&lz, b + 0x38, 4);
                std::memcpy(&cx, b + 0x3C, 2);
                std::memcpy(&cy, b + 0x3E, 2);
                c.pos = { lx + cx * 32.f, ly + cy * 32.f, lz };
                c.tan_half_fov = std::tan(c.fov * (3.1415926535f / 360.f));
                c.has_cam_plane = true;
                c.valid = true;
            }
        }

        // 2. Capture the viewport selected by the game itself on this thread.
        int32_t vp_w = read_or<int32_t>(base_ + RVA_VIEWPORT_W, 0);
        int32_t vp_h = read_or<int32_t>(base_ + RVA_VIEWPORT_H, 0);
        if (vp_w > 64 && vp_h > 64) {
            if (seh_capture_native_viewport(base_, c)) {
                c.inv_vp_w = 1.0f / static_cast<float>(vp_w);
                c.inv_vp_h = 1.0f / static_cast<float>(vp_h);
                c.has_viewport_cols = true;
            }
        }
        c.valid = c.has_viewport_cols;
        return c;
    }

    static bool project(const CameraData& c, const Vec3& p, float w, float h, float& sx, float& sy) noexcept {
        if (!c.valid || !std::isfinite(w) || !std::isfinite(h) || w <= 0 || h <= 0 ||
            !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return false;

        if (c.has_viewport_cols) {
            if (c.has_cam_plane) {
                float dx = p.x - c.pos.x;
                float dy = p.y - c.pos.y;
                float dz = p.z - c.pos.z;
                if (dx * c.fwd.x + dy * c.fwd.y + dz * c.fwd.z <= 0.12f) {
                    return false;
                }
            }
            // Exact SIMD dot product matching 0x04F1D2E0:
            // result = p.x * cols[0] + p.y * cols[1] + p.z * cols[2] + cols[3]
            const auto& col = c.vp_cols;
            float cw = p.x * col[0][3] + p.y * col[1][3] + p.z * col[2][3] + col[3][3];
            if (!std::isfinite(cw) || cw <= 0.05f) return false;
            if (c.native_game_base) {
                alignas(16) float projected[4]{};
                if (!seh_project_native_viewport(c, p, projected)) return false;
                sx = projected[0] * c.inv_vp_w * w;
                sy = projected[1] * c.inv_vp_h * h;
                return std::isfinite(sx) && std::isfinite(sy);
            }
            // Reference path for synthetic projection tests without a game image.
            float cx = p.x * col[0][0] + p.y * col[1][0] + p.z * col[2][0] + col[3][0];
            float cy = p.x * col[0][1] + p.y * col[1][1] + p.z * col[2][1] + col[3][1];
            float inv_w = 1.0f / cw;
            float u = (cx * inv_w) * c.inv_vp_w;
            float v = (cy * inv_w) * c.inv_vp_h;
            sx = u * w;
            sy = v * h;
            return std::isfinite(sx) && std::isfinite(sy);
        }

        float dx = p.x - c.pos.x;
        float dy = p.y - c.pos.y;
        float dz = p.z - c.pos.z;
        float depth = dx * c.fwd.x + dy * c.fwd.y + dz * c.fwd.z;
        if (depth <= 0.15f) return false;
        float rx = dx * c.right.x + dy * c.right.y + dz * c.right.z;
        float ry = dx * c.up.x    + dy * c.up.y    + dz * c.up.z;
        float u = 0.5f + 0.5f * rx / (depth * c.tan_half_fov * c.aspect);
        float v = 0.5f - 0.5f * ry / (depth * c.tan_half_fov);
        sx = u * w;
        sy = v * h;
        return std::isfinite(sx) && std::isfinite(sy);
    }

    // Fast GameThread-coherent 17-bone scene scanner
    void scan_scene_skeletons(
        float max_range,
        bool include_vehicles,
        bool humans_only,
        uint64_t& out_player_ped,
        Vec3& out_player_pos,
        std::vector<NpcRenderEntry>& out_npcs,
        std::vector<VehicleRenderEntry>& out_vehs
    ) {
        out_npcs.clear();
        out_vehs.clear();
        out_player_ped = 0;
        out_player_pos = {};
        if (!base_) return;

        uint64_t me = get_player_ped();
        if (!me) return;
        Vec3 my_pos{};
        if (!get_world_pos(me, my_pos)) return;
        out_player_ped = me;
        out_player_pos = my_pos;

        TargetFilterContext target_context{};
        seh_make_target_context(base_, me, target_context);

        float r2 = max_range * max_range;
        uint64_t dead_tbl   = read_or<uint64_t>(base_ + RVA_DEAD_TABLE);
        uint32_t ecs_stride = read_or<uint32_t>(base_ + RVA_ECS_STRIDE);
        uint64_t ecs_idx    = read_or<uint64_t>(base_ + RVA_ECS_IDX_TBL);
        uint64_t ecs_pools  = read_or<uint64_t>(base_ + RVA_ECS_POOLS);

        uint64_t pool3 = read_or<uint64_t>(base_ + RVA_ENTITY_POOLS + 3 * 8);
        if (ptr_ok(pool3)) {
            uint64_t storage = read_or<uint64_t>(pool3);
            uint32_t elem    = read_or<uint32_t>(pool3 + 0x08);
            uint32_t cap     = std::min<uint32_t>(read_or<uint32_t>(pool3 + 0x0C), 2048);
            uint64_t flags   = read_or<uint64_t>(pool3 + 0x28);
            uint32_t occ     = read_or<uint32_t>(pool3 + 0x30);
            if (ptr_ok(storage) && ptr_ok(flags) && elem >= 0x80 && elem <= 0x40000 && occ && cap) {
                fl_buf_.resize(cap);
                if (mem_read(flags, fl_buf_.data(), cap * sizeof(uint32_t))) {
                    std::array<uint8_t, 4096> dead_cache{};
                    bool has_dead_cache = ptr_ok(dead_tbl) && mem_read(dead_tbl, dead_cache.data(), dead_cache.size());

                    struct PedCandidate {
                        uint64_t ptr;
                        uint32_t handle;
                        Vec3 pos;
                        float distance_sq, hp_cur, hp_max;
                        Vec3 up;
                        ArchCacheEntry archetype;
                    };
                    std::vector<PedCandidate> candidates;
                    candidates.reserve(cap);

                    for (uint32_t i = 0; i < cap; ++i) {
                        if ((fl_buf_[i] & occ) != occ) continue;
                        uint64_t ptr = storage + static_cast<uint64_t>(i) * elem;
                        if (ptr == me) continue;

                        uint8_t eb[0xA4]{};
                        if (!mem_read(ptr, eb, sizeof(eb)) || eb[0x30] != 3) continue;

                        float lx, ly, lz;
                        int16_t cx, cy;
                        std::memcpy(&lx, eb + 0x70, 4);
                        std::memcpy(&ly, eb + 0x74, 4);
                        std::memcpy(&lz, eb + 0x78, 4);
                        std::memcpy(&cx, eb + 0x7C, 2);
                        std::memcpy(&cy, eb + 0x7E, 2);
                        Vec3 p{ lx + cx * 32.f, ly + cy * 32.f, lz };
                        float dx = p.x - my_pos.x, dy = p.y - my_pos.y, dz = p.z - my_pos.z;
                        float dd = dx * dx + dy * dy + dz * dz;
                        if (!std::isfinite(dd) || dd > r2) continue;

                        uint32_t ecs_h = 0;
                        std::memcpy(&ecs_h, eb + 0x9C, 4);
                        uint32_t eslot = ecs_h & 0x1FFFFU;
                        uint8_t dstate = (has_dead_cache && eslot < dead_cache.size())
                            ? dead_cache[eslot]
                            : (ptr_ok(dead_tbl) ? read_or<uint8_t>(dead_tbl + eslot) : 0);
                        if (dstate == 5 || dstate == 6) continue;

                        uint64_t arch = 0;
                        std::memcpy(&arch, eb + 0x20, 8);
                        ArchCacheEntry& ac = get_arch_entry(arch);
                        bool native_human = false;
                        if (humans_only && (!seh_ped_is_human(base_, ptr, native_human) || !native_human)) continue;

                        float cur_hp = 100.f, max_hp = 100.f;
                        if (get_ped_health(ecs_h, cur_hp, max_hp) && cur_hp <= 0.f) continue;

                        Vec3 up_row{};
                        std::memcpy(&up_row, eb + 0x60, 12);

                        candidates.push_back({ptr, ecs_h, p, dd, cur_hp, max_hp, up_row, ac});
                    }

                    // Pool order is allocation order, not distance. Stopping at
                    // the first 72 entries could omit a nearby car's occupant
                    // while retaining distant pedestrians. Select before the
                    // more expensive relationship and skeleton queries.
                    const auto nearer = [](const PedCandidate& a, const PedCandidate& b) {
                        return a.distance_sq != b.distance_sq ? a.distance_sq < b.distance_sq : a.ptr < b.ptr;
                    };
                    constexpr size_t max_scene_peds = 128;
                    if (candidates.size() > max_scene_peds) {
                        std::nth_element(candidates.begin(), candidates.begin() + max_scene_peds,
                            candidates.end(), nearer);
                        candidates.resize(max_scene_peds);
                    }
                    std::sort(candidates.begin(), candidates.end(), nearer);
                    for (const auto& candidate : candidates) {
                        const uint64_t ptr = candidate.ptr;
                        const uint32_t ecs_h = candidate.handle;
                        const Vec3 p = candidate.pos, up_row = candidate.up;
                        const float dd = candidate.distance_sq;
                        const float cur_hp = candidate.hp_cur, max_hp = candidate.hp_max;
                        const auto& ac = candidate.archetype;

                        bool is_cop = false;
                        auto cit = cop_cache_.find(ecs_h);
                        if (cit != cop_cache_.end()) {
                            is_cop = cit->second;
                        } else {
                            uint64_t c12 = get_ped_ecs(ecs_h, 0x12, ecs_stride, ecs_idx, ecs_pools);
                            is_cop = ptr_ok(c12) && ((read_or<uint8_t>(c12 + 0x3C) & 1U) != 0);
                            if (cop_cache_.size() > 4096) cop_cache_.clear();
                            cop_cache_[ecs_h] = is_cop;
                        }

                        NpcRenderEntry e{};
                        e.ptr = ptr;
                        e.entity_handle = ecs_h;
                        e.pos = p;
                        e.dist = std::sqrt(dd);
                        e.hp_cur = cur_hp;
                        e.hp_max = max_hp;
                        e.is_cop = is_cop;
                        TargetFacts target_facts{};
                        e.relationship_known = seh_query_target_facts(target_context, ptr, target_facts);
                        e.targetable = target_is_eligible(target_facts);
                        e.relationship_hash = target_facts.relationship_hash;
                        e.player_relationship_hash = target_facts.player_relationship_hash;
                        e.damage_flags = target_facts.damage_flags;
                        e.damage_group_mode = target_facts.damage_group_mode;
                        e.damage_group_hash = target_facts.damage_group_hash;
                        e.damage_query_known = target_facts.damage_query_known;
                        e.can_be_damaged = target_facts.damage_query_known && (target_facts.damage_flags & 0x10U) == 0;
                        e.player_damage_allowed = damage_rules_allow_player(target_facts);
                        e.friendly_flags = (target_facts.player_controlled ? 1 : 0) |
                            (target_facts.story_partner ? 2 : 0) | (target_facts.same_group ? 4 : 0) |
                            (target_facts.same_relationship_group ? 8 : 0) |
                            (target_facts.damage_query_known && !e.can_be_damaged ? 16 : 0) |
                            (target_facts.damage_query_known && e.can_be_damaged && !e.player_damage_allowed ? 32 : 0);

                        // Batch-read all 17 3D human crSkeleton joints
                        if (bone_cache_.size() > 2048) bone_cache_.clear();
                        auto& bone_cache = bone_cache_[ptr];
                        uint32_t bmask = seh_query_ped_skeleton_17(
                            base_, ptr, p, bone_cache, e.bones.data()
                        );
                        e.bone_valid_mask = bmask;
                        e.bone_indices = bone_cache.indices;
                        e.skeleton_bone_count = static_cast<uint16_t>(bone_cache.bone_count);
                        e.skeleton_failure_flags = bone_cache.failure_flags;
                        e.has_skeleton = ((bmask & (1U << BONE_HEAD)) != 0) && ((bmask & (1U << BONE_PELVIS)) != 0);

                        if (e.bone_ok(BONE_HEAD)) {
                            const Vec3& hd = e.bones[BONE_HEAD];
                            e.top = { hd.x + up_row.x * 0.19f, hd.y + up_row.y * 0.19f, hd.z + up_row.z * 0.19f };
                        } else {
                            e.bones[BONE_HEAD] = { p.x + up_row.x * (ac.hi_z * 0.80f), p.y + up_row.y * (ac.hi_z * 0.80f), p.z + up_row.z * (ac.hi_z * 0.80f) };
                            e.top = { p.x + up_row.x * ac.hi_z, p.y + up_row.y * ac.hi_z, p.z + up_row.z * ac.hi_z };
                        }

                        if (e.bone_ok(BONE_L_FOOT) && e.bone_ok(BONE_R_FOOT)) {
                            const Vec3& lf = e.bones[BONE_L_FOOT];
                            const Vec3& rf = e.bones[BONE_R_FOOT];
                            e.feet = {
                                (lf.x + rf.x) * 0.5f - up_row.x * 0.08f,
                                (lf.y + rf.y) * 0.5f - up_row.y * 0.08f,
                                std::min(lf.z, rf.z) - 0.08f
                            };
                        } else {
                            e.feet = { p.x + up_row.x * ac.lo_z, p.y + up_row.y * ac.lo_z, p.z + up_row.z * ac.lo_z };
                        }

                        out_npcs.push_back(e);
                    }
                }
            }
        }

        if (include_vehicles) {
            uint64_t pool2 = read_or<uint64_t>(base_ + RVA_ENTITY_POOLS + 2 * 8);
            if (ptr_ok(pool2)) {
                uint64_t storage = read_or<uint64_t>(pool2);
                uint32_t elem    = read_or<uint32_t>(pool2 + 0x08);
                uint32_t cap     = std::min<uint32_t>(read_or<uint32_t>(pool2 + 0x0C), 1024);
                uint64_t flags   = read_or<uint64_t>(pool2 + 0x28);
                uint32_t occ     = read_or<uint32_t>(pool2 + 0x30);
                if (ptr_ok(storage) && ptr_ok(flags) && elem >= 0x80 && elem <= 0x40000 && occ && cap) {
                    fl_veh_buf_.resize(cap);
                    if (mem_read(flags, fl_veh_buf_.data(), cap * sizeof(uint32_t))) {
                        for (uint32_t i = 0; i < cap; ++i) {
                            if ((fl_veh_buf_[i] & occ) != occ) continue;
                            uint64_t ptr = storage + static_cast<uint64_t>(i) * elem;
                            uint8_t eb[0x80]{};
                            if (!mem_read(ptr, eb, sizeof(eb)) || eb[0x30] != 2) continue;
                            float lx, ly, lz;
                            int16_t cx, cy;
                            std::memcpy(&lx, eb + 0x70, 4);
                            std::memcpy(&ly, eb + 0x74, 4);
                            std::memcpy(&lz, eb + 0x78, 4);
                            std::memcpy(&cx, eb + 0x7C, 2);
                            std::memcpy(&cy, eb + 0x7E, 2);
                            Vec3 p{ lx + cx * 32.f, ly + cy * 32.f, lz };
                            float dx = p.x - my_pos.x, dy = p.y - my_pos.y, dz = p.z - my_pos.z;
                            float dd = dx * dx + dy * dy + dz * dz;
                            if (dd <= r2) {
                                out_vehs.push_back({ ptr, p, std::sqrt(dd) });
                                if (out_vehs.size() >= 48) break;
                            }
                        }
                    }
                }
            }
        }
    }

private:
    std::unordered_map<uint64_t, SkeletonBoneCache> bone_cache_;
    struct ArchCacheEntry {
        float lo_z = -1.0f;
        float hi_z = 0.92f;
    };

    ArchCacheEntry& get_arch_entry(uint64_t arch) {
        auto it = arch_cache_.find(arch);
        if (it != arch_cache_.end()) return it->second;

        if (arch_cache_.size() > 2048) arch_cache_.clear();
        ArchCacheEntry res{};
        if (ptr_ok(arch)) {
            uint8_t bx[0x1C]{};
            if (mem_read(arch + 0x30, bx, sizeof(bx))) {
                float lox, loy, loz, hix, hiy, hiz;
                std::memcpy(&lox, bx + 0x00, 4);
                std::memcpy(&loy, bx + 0x04, 4);
                std::memcpy(&loz, bx + 0x08, 4);
                std::memcpy(&hix, bx + 0x10, 4);
                std::memcpy(&hiy, bx + 0x14, 4);
                std::memcpy(&hiz, bx + 0x18, 4);
                if (std::isfinite(loz) && std::isfinite(hiz) && hiz > loz) {
                    float h = hiz - loz;
                    if (h < 10.0f) {
                        res.lo_z = loz;
                        res.hi_z = hiz;
                    }
                }
            }
        }
        auto [ins, _] = arch_cache_.emplace(arch, res);
        return ins->second;
    }

    mutable std::recursive_mutex mtx_;
    DWORD pid_ = 0;
    uint64_t base_ = 0;
    bool read_only_ = false;

    std::unordered_map<uint64_t, ArchCacheEntry> arch_cache_;
    std::unordered_map<uint32_t, bool> cop_cache_;
    std::vector<uint32_t> fl_buf_;
    std::vector<uint32_t> fl_veh_buf_;
    mutable uint64_t cooldown_ctrl_cache_[2]{ 0, 0 };
};

} // namespace gta6
