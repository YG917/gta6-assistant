#pragma once
// GTA 6 Single-Player Mod Core: Frame-Sync & Trajectory Redirect Helpers (LarpCity v1.0.2.1)
// Credits & Attribution:
// - Structure offsets adapted from "worldsmith by worldsmithh" (GPL-3.0-or-later)
//   and ACDevkit/Kerosene (MIT).
// - UI powered by Dear ImGui v1.91.8 by Omar Cornut (MIT).

#include "gta6_mem.hpp"
#include "gta6_visibility.hpp"
#include "gta6_weapon.hpp"
#include "gta6_motion.hpp"
#include "aim_prediction.hpp"

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>

namespace gta6_mod {

struct TargetRedirectSnapshot {
    uint64_t seq = 0;
    bool active = false;
    uint64_t game_base = 0;
    uint64_t player_ped = 0;
    gta6::Vec3 player_pos{};
    uint64_t target_ped = 0;
    uint32_t target_handle = 0;
    double source_time_sec = 0.0;
    bool check_cover = false;
    bool predict_motion = false;
    gta6::WeaponAimRay sampled_ray{};
    uint32_t bone_tag = gta6::BONETAG_HEAD;
    int32_t cached_bone_idx = -1;
    gta6::Vec3 target_world{};
};

struct ShotTraceEntry {
    gta6::Vec3 from{};
    gta6::Vec3 to{};
    double timestamp_sec = 0.0;
    bool valid = false;
};

// A shot can discover cover after the render thread selected its target.
// Keep that rejection attached to the exact entity until a newer game snapshot
// validates it again, so the lock decoration cannot outlive its usable target.
struct TargetCoverFeedback {
    uint64_t target_ped = 0;
    uint32_t target_handle = 0;
    double rejected_at = 0.0;
};

struct ShotAimTelemetry {
    uint64_t caller_rva = 0;
    bool speed_known = false, velocity_known = false, predicted = false;
    float bullet_speed = 0.f, target_speed = 0.f, lead_m = 0.f;
    double flight_seconds = 0.0, origin_error_m = -1.0, physical_origin_error_m = -1.0;
};

using FnGameFrameCallback = void(*)(uint64_t game_base);

class TrajectoryAndFrameSync {
public:
    static TrajectoryAndFrameSync& instance() {
        static TrajectoryAndFrameSync inst;
        return inst;
    }

    void set_frame_callback(FnGameFrameCallback cb) {
        frame_cb_.store(cb, std::memory_order_release);
    }

    void set_redirect_enabled(bool on) {
        redirect_enabled_.store(on, std::memory_order_release);
    }

    bool is_redirect_enabled() const {
        return redirect_enabled_.load(std::memory_order_acquire);
    }

    bool weapon_hook_active() const {
        return weapon_site_.load(std::memory_order_acquire) != 0;
    }

    bool frame_hook_active() const {
        return frame_site_.load(std::memory_order_acquire) != 0;
    }

    uint64_t redirected_shots() const {
        return shots_count_.load(std::memory_order_relaxed);
    }
    uint64_t frame_entries() const { return frame_entries_.load(std::memory_order_relaxed); }
    uint64_t frame_returns() const { return frame_returns_.load(std::memory_order_relaxed); }
    uint64_t cover_blocked_shots() const { return cover_blocked_shots_.load(std::memory_order_relaxed); }
    uint64_t cover_unknown_shots() const { return cover_unknown_shots_.load(std::memory_order_relaxed); }

    TargetRedirectSnapshot target_snapshot() {
        std::lock_guard<std::mutex> lock(target_mtx_);
        return target_;
    }

    TargetCoverFeedback cover_feedback() {
        std::lock_guard<std::mutex> lock(target_mtx_);
        return cover_feedback_;
    }
    ShotAimTelemetry aim_telemetry() {
        std::lock_guard<std::mutex> lock(target_mtx_);
        return aim_telemetry_;
    }
    uint64_t predicted_shots() const { return predicted_shots_.load(std::memory_order_relaxed); }

    static double now_seconds() {
        LARGE_INTEGER qpc{}, freq{};
        QueryPerformanceCounter(&qpc);
        QueryPerformanceFrequency(&freq);
        return freq.QuadPart > 0 ? (static_cast<double>(qpc.QuadPart) / static_cast<double>(freq.QuadPart)) : 0.0;
    }

    void publish_target(
        bool active,
        uint64_t base,
        uint64_t player_ped,
        const gta6::Vec3& player_pos,
        uint64_t target_ped,
        uint32_t bone_tag,
        int32_t cached_bone_idx,
        const gta6::Vec3& target_world,
        uint32_t target_handle = 0,
        double source_time_sec = 0.0,
        bool check_cover = false,
        bool predict_motion = false,
        const gta6::WeaponAimRay& sampled_ray = {}
    ) {
        std::lock_guard<std::mutex> lk(target_mtx_);
        target_.seq++;
        target_.active = active;
        target_.game_base = base;
        target_.player_ped = player_ped;
        target_.player_pos = player_pos;
        target_.target_ped = target_ped;
        target_.target_handle = target_handle;
        target_.source_time_sec = source_time_sec;
        target_.check_cover = check_cover;
        target_.predict_motion = predict_motion;
        target_.sampled_ray = sampled_ray;
        target_.bone_tag = bone_tag;
        target_.cached_bone_idx = cached_bone_idx;
        target_.target_world = target_world;
    }

    void copy_traces(std::array<ShotTraceEntry, 16>& out) {
        std::lock_guard<std::mutex> lk(trace_mtx_);
        out = traces_;
    }

    bool ensure_installed(uint64_t base) {
        if (!gta6::ptr_ok(base)) return false;
        std::lock_guard<std::mutex> lk(install_mtx_);

        const uint64_t previous_base = installed_base_.load(std::memory_order_acquire);
        if (previous_base != 0 && previous_base != base) {
            if (!uninstall_locked()) return false;
        }
        installed_base_.store(base, std::memory_order_release);

        if (!tramp_page_) {
            tramp_page_ = static_cast<uint8_t*>(alloc_near(base + gta6::RVA_WEAPON_CALC));
            if (!tramp_page_) return false;
        }

        if (weapon_site_.load(std::memory_order_relaxed) == 0) {
            install_weapon_hook(base);
        }
        if (frame_site_.load(std::memory_order_relaxed) == 0) {
            install_frame_hook(base);
        }
        return weapon_site_.load() != 0 && frame_site_.load() != 0;
    }

    bool uninstall() {
        std::lock_guard<std::mutex> lk(install_mtx_);
        return uninstall_locked();
    }

private:
    TrajectoryAndFrameSync() = default;

    static constexpr uint64_t kWeaponExpect = 0x5441554156415741ULL; // 41 57 41 56 41 55 41 54
    static constexpr uint64_t kFrameExpect  = 0x5756544156415741ULL; // 41 57 41 56 41 54 56 57

    using FnCalcFireVec = uint64_t(__fastcall*)(void*, uint8_t*);
    using FnGameFrame = uint64_t(__fastcall*)();

    static void* alloc_near(uint64_t target) {
        uint64_t aligned = target & ~0xFFFFULL;
        for (uint64_t step = 1; step < 16000; ++step) {
            if (aligned > step * 0x10000ULL) {
                uint64_t cand = aligned - step * 0x10000ULL;
                if (std::abs(static_cast<int64_t>(cand) - static_cast<int64_t>(target)) < 0x70000000LL) {
                    void* p = VirtualAlloc(reinterpret_cast<LPVOID>(cand), 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
                    if (p) return p;
                }
            }
            uint64_t cand_hi = aligned + step * 0x10000ULL;
            if (cand_hi < 0x7FFFFFFF0000ULL &&
                std::abs(static_cast<int64_t>(cand_hi) - static_cast<int64_t>(target)) < 0x70000000LL) {
                void* p = VirtualAlloc(reinterpret_cast<LPVOID>(cand_hi), 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
                if (p) return p;
            }
        }
        return nullptr;
    }

    static bool atomic_write_code8(uint64_t site, uint64_t val) {
        DWORD old_prot = 0;
        if (!VirtualProtect(reinterpret_cast<LPVOID>(site), 8, PAGE_EXECUTE_READWRITE, &old_prot)) {
            return false;
        }
        InterlockedExchange64(reinterpret_cast<volatile LONG64*>(site), static_cast<LONG64>(val));
        DWORD dummy = 0;
        VirtualProtect(reinterpret_cast<LPVOID>(site), 8, old_prot, &dummy);
        FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(site), 8);
        return true;
    }

    static bool read_entity_world_pos_raw(uint64_t ent, gta6::Vec3& out) noexcept {
        uint8_t b[16]{};
        if (!gta6::seh_read_raw(ent + 0x70ULL, b, 16)) return false;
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

    static uint64_t __fastcall hook_calc_fire_vec(void* weapon, uint8_t* fire_params) {
        const uint64_t native_caller = reinterpret_cast<uint64_t>(_ReturnAddress());
        auto& self = instance();
        self.in_flight_.fetch_add(1, std::memory_order_acq_rel);

        uint64_t ret = 0;
        if (self.orig_calc_fire_) {
            ret = self.orig_calc_fire_(weapon, fire_params);
        }

        if (self.redirect_enabled_.load(std::memory_order_relaxed) &&
            gta6::ptr_ok(reinterpret_cast<uint64_t>(fire_params))) {

            TargetRedirectSnapshot snap{};
            {
                std::lock_guard<std::mutex> lk(self.target_mtx_);
                snap = self.target_;
            }

            const double age = now_seconds() - snap.source_time_sec;
            uint32_t current_handle = 0;
            uint64_t current_player = 0;
            if (snap.active && age >= 0.0 && age <= 0.180 &&
                gta6::ptr_ok(snap.player_ped) && gta6::ptr_ok(snap.target_ped) &&
                gta6::seh_read_raw(snap.game_base + gta6::RVA_LOCAL_PLAYER, &current_player, sizeof(current_player)) &&
                current_player == snap.player_ped &&
                gta6::seh_read_raw(snap.target_ped + 0x9C, &current_handle, sizeof(current_handle)) &&
                current_handle == snap.target_handle) {
                uint64_t shooter = 0;
                if (gta6::seh_read_raw(reinterpret_cast<uint64_t>(fire_params) + 0x50ULL, &shooter, 8) &&
                    gta6::ptr_ok(shooter)) {

                    // A nearby vehicle is not proof of local ownership. Only the
                    // actual local shooter may use this single-player assist.
                    if (shooter == snap.player_ped &&
                        gta6::seh_can_target_ped(snap.game_base, snap.player_ped, snap.target_ped)) {
                        // Re-resolve the real bone on this game thread. A failed
                        // query must leave the game's original trajectory intact.
                        float live_xyz[3]{};
                        int32_t resolved_idx = -1;
                        float muzzle[4]{};
                        gta6::Vec3 target_origin{};
                        if (gta6::seh_query_ped_bone_inproc(
                                snap.game_base, snap.target_ped, snap.bone_tag, snap.cached_bone_idx, &resolved_idx, live_xyz) &&
                            read_entity_world_pos_raw(snap.target_ped, target_origin) &&
                            gta6::seh_read_raw(reinterpret_cast<uint64_t>(fire_params) + 0x110ULL, muzzle, 16)) {
                            const gta6::Vec3 bone_pt{ live_xyz[0], live_xyz[1], live_xyz[2] };
                            const float ox = bone_pt.x - target_origin.x;
                            const float oy = bone_pt.y - target_origin.y;
                            const float oz = bone_pt.z - target_origin.z;
                            const float bone_distance2 = ox * ox + oy * oy + oz * oz;
                            float dx = bone_pt.x - muzzle[0];
                            float dy = bone_pt.y - muzzle[1];
                            float dz = bone_pt.z - muzzle[2];
                            float len = std::sqrt(dx * dx + dy * dy + dz * dz);
                            if (std::isfinite(bone_distance2) && bone_distance2 <= 12.25f &&
                                std::isfinite(len) && len > 0.05f && len < 1500.0f) {
                                const gta6::Vec3 muzzle_point{muzzle[0], muzzle[1], muzzle[2]};
                                gta6::Vec3 aim_point = bone_pt;
                                ShotAimTelemetry aim{};
                                aim.caller_rva = native_caller >= snap.game_base ? native_caller - snap.game_base : 0;
                                if (snap.sampled_ray.valid && snap.sampled_ray.weapon == reinterpret_cast<uint64_t>(weapon)) {
                                    const double x = double(muzzle[0]) - snap.sampled_ray.origin.x;
                                    const double y = double(muzzle[1]) - snap.sampled_ray.origin.y;
                                    const double z = double(muzzle[2]) - snap.sampled_ray.origin.z;
                                    aim.origin_error_m = std::sqrt(x*x + y*y + z*z);
                                    if (snap.sampled_ray.physical_muzzle_valid) {
                                        const double mx = double(muzzle[0]) - snap.sampled_ray.physical_muzzle.x;
                                        const double my = double(muzzle[1]) - snap.sampled_ray.physical_muzzle.y;
                                        const double mz = double(muzzle[2]) - snap.sampled_ray.physical_muzzle.z;
                                        aim.physical_origin_error_m = std::sqrt(mx*mx + my*my + mz*mz);
                                    }
                                }
                                if (snap.predict_motion) {
                                    aim.speed_known = gta6::seh_query_bullet_speed(snap.game_base,
                                        native_caller, fire_params, aim.bullet_speed);
                                    gta6::Vec3 velocity{};
                                    aim.velocity_known = gta6::seh_query_world_velocity(snap.game_base, snap.target_ped, velocity);
                                    if (aim.velocity_known) aim.target_speed = std::sqrt(
                                        velocity.x*velocity.x + velocity.y*velocity.y + velocity.z*velocity.z);
                                    if (aim.speed_known && aim.velocity_known) {
                                        const auto prediction = gta6::predict_intercept(
                                            muzzle_point, bone_pt, velocity, aim.bullet_speed);
                                        if (prediction.valid) {
                                            aim_point = prediction.point;
                                            aim.flight_seconds = prediction.flight_seconds;
                                            const float x = aim_point.x - bone_pt.x, y = aim_point.y - bone_pt.y,
                                                z = aim_point.z - bone_pt.z;
                                            aim.lead_m = std::sqrt(x*x + y*y + z*z);
                                            aim.predicted = aim.lead_m > 0.01f;
                                        }
                                    }
                                }
                                const double aim_dx = double(aim_point.x) - muzzle[0];
                                const double aim_dy = double(aim_point.y) - muzzle[1];
                                const double aim_dz = double(aim_point.z) - muzzle[2];
                                const double aim_distance_sq = aim_dx*aim_dx + aim_dy*aim_dy + aim_dz*aim_dz;
                                if (!std::isfinite(aim_distance_sq) || aim_distance_sq <= 0.0025 ||
                                    aim_distance_sq >= 2250000.0) {
                                    aim_point = bone_pt;
                                    aim.predicted = false;
                                    aim.lead_m = 0.f;
                                    aim.flight_seconds = 0.0;
                                }
                                bool clear_path = true;
                                if (snap.check_cover) {
                                    gta6::ScriptEntityRef player_ref{};
                                    gta6::CoverResult visibility = gta6::CoverResult::Unknown;
                                    if (gta6::seh_local_player_ref(snap.game_base, snap.player_ped, player_ref)) {
                                        visibility = gta6::seh_trace_cover(snap.game_base,
                                            muzzle_point, bone_pt, player_ref, snap.target_ped);
                                        // Leading into empty space must not create a path through
                                        // a different wall, vehicle or character.
                                        if (visibility == gta6::CoverResult::Clear && aim.predicted)
                                            visibility = gta6::seh_trace_cover(snap.game_base,
                                                muzzle_point, aim_point, player_ref, snap.target_ped);
                                    }
                                    clear_path = visibility == gta6::CoverResult::Clear;
                                    if (visibility == gta6::CoverResult::Blocked)
                                        self.cover_blocked_shots_.fetch_add(1, std::memory_order_relaxed);
                                    else if (!clear_path)
                                        self.cover_unknown_shots_.fetch_add(1, std::memory_order_relaxed);
                                    if (!clear_path) {
                                        std::lock_guard<std::mutex> lock(self.target_mtx_);
                                        self.cover_feedback_ = {snap.target_ped, snap.target_handle, now_seconds()};
                                    }
                                }
                                {
                                    std::lock_guard<std::mutex> lock(self.target_mtx_);
                                    self.aim_telemetry_ = aim;
                                }
                                // A camera-visible target can still be behind the
                                // shooter's cover. Preserve the original shot if
                                // the current muzzle-to-bone ray is not clear.
                                if (clear_path) {
                                    dx = aim_point.x - muzzle[0]; dy = aim_point.y - muzzle[1]; dz = aim_point.z - muzzle[2];
                                    const float aim_distance = std::sqrt(dx*dx + dy*dy + dz*dz);
                                    const float inv = aim_distance > 0.05f ? 1.0f / aim_distance : 0.f;
                                    const float end_xyz[3] = {
                                        aim_point.x + dx * inv * 0.30f,
                                        aim_point.y + dy * inv * 0.30f,
                                        aim_point.z + dz * inv * 0.30f
                                    };
                                    // Verified in the local CalcFireVec: +0x140 is
                                    // the unspread endpoint, +0x150 the final endpoint.
                                    // Keep both native W components unchanged.
                                    alignas(16) float endpoints[8]{};
                                    const uint64_t address = reinterpret_cast<uint64_t>(fire_params) + 0x140ULL;
                                    if (gta6::seh_read_raw(address, endpoints, sizeof(endpoints))) {
                                        std::memcpy(endpoints, end_xyz, sizeof(end_xyz));
                                        std::memcpy(endpoints + 4, end_xyz, sizeof(end_xyz));
                                        if (gta6::seh_write_raw(address, endpoints, sizeof(endpoints))) {
                                            self.shots_count_.fetch_add(1, std::memory_order_relaxed);
                                            if (aim.predicted) self.predicted_shots_.fetch_add(1, std::memory_order_relaxed);
                                            self.record_trace(muzzle_point, aim_point);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        self.in_flight_.fetch_sub(1, std::memory_order_acq_rel);
        return ret;
    }

    static uint64_t __fastcall on_game_frame_tick() {
        auto& self = instance();
        self.in_flight_.fetch_add(1, std::memory_order_acq_rel);
        self.frame_entries_.fetch_add(1, std::memory_order_relaxed);
        // The verified no-argument function flushes this frame's jobs. Sampling
        // before it ran retained the preceding pose during camera movement.
        const uint64_t ret = self.orig_game_frame_ ? self.orig_game_frame_() : 0;
        self.frame_returns_.fetch_add(1, std::memory_order_relaxed);
        FnGameFrameCallback cb = self.frame_cb_.load(std::memory_order_acquire);
        uint64_t base = self.installed_base_.load(std::memory_order_acquire);
        if (cb && base != 0) {
            cb(base);
        }
        self.in_flight_.fetch_sub(1, std::memory_order_acq_rel);
        return ret;
    }

    void record_trace(const gta6::Vec3& from, const gta6::Vec3& to) {
        std::lock_guard<std::mutex> lk(trace_mtx_);
        traces_[trace_cursor_ % traces_.size()] = { from, to, now_seconds(), true };
        ++trace_cursor_;
    }

    void install_weapon_hook(uint64_t base) {
        uint64_t site = base + gta6::RVA_WEAPON_CALC;
        uint64_t cur = 0;
        if (!gta6::seh_read_raw(site, &cur, 8) || cur != kWeaponExpect) return;

        // Layout in tramp_page_ [0x00..0x3F]:
        // [0x00]: original 8 prologue bytes + FF 25 00 00 00 00 + <uint64 site+8> (22 bytes)
        // [0x20]: relay stub FF 25 00 00 00 00 + <uint64 &hook_calc_fire_vec> (14 bytes)
        uint8_t* orig_stub = tramp_page_ + 0x00;
        std::memcpy(orig_stub, &kWeaponExpect, 8);
        orig_stub[8] = 0xFF; orig_stub[9] = 0x25;
        std::memset(orig_stub + 10, 0, 4);
        uint64_t back_addr = site + 8;
        std::memcpy(orig_stub + 14, &back_addr, 8);

        uint8_t* relay_stub = tramp_page_ + 0x20;
        relay_stub[0] = 0xFF; relay_stub[1] = 0x25;
        std::memset(relay_stub + 2, 0, 4);
        uint64_t hk_addr = reinterpret_cast<uint64_t>(&hook_calc_fire_vec);
        std::memcpy(relay_stub + 6, &hk_addr, 8);

        int64_t rel64 = static_cast<int64_t>(reinterpret_cast<uint64_t>(relay_stub)) - static_cast<int64_t>(site + 5);
        if (rel64 < INT32_MIN || rel64 > INT32_MAX) return;
        int32_t rel32 = static_cast<int32_t>(rel64);

        orig_calc_fire_ = reinterpret_cast<FnCalcFireVec>(orig_stub);
        FlushInstructionCache(GetCurrentProcess(), tramp_page_, 0x40);

        uint8_t patch_bytes[8] = { 0xE9, 0, 0, 0, 0, 0x90, 0x90, 0x90 };
        std::memcpy(patch_bytes + 1, &rel32, 4);
        uint64_t patch_u64 = 0;
        std::memcpy(&patch_u64, patch_bytes, 8);

        if (atomic_write_code8(site, patch_u64)) {
            weapon_site_.store(site, std::memory_order_release);
        }
    }

    void install_frame_hook(uint64_t base) {
        uint64_t site = base + gta6::RVA_GAMETHREAD;
        uint64_t cur = 0;
        if (!gta6::seh_read_raw(site, &cur, 8) || cur != kFrameExpect) return;

        uint8_t* original = tramp_page_ + 0x80;
        std::memcpy(original, &kFrameExpect, 8);
        original[8] = 0xFF; original[9] = 0x25;
        std::memset(original + 10, 0, 4);
        uint64_t back_addr = site + 8;
        std::memcpy(original + 14, &back_addr, 8);
        orig_game_frame_ = reinterpret_cast<FnGameFrame>(original);
        uint8_t* p = tramp_page_ + 0xA0;
        p[0] = 0xFF; p[1] = 0x25;
        std::memset(p + 2, 0, 4);
        const uint64_t fn_addr = reinterpret_cast<uint64_t>(&on_game_frame_tick);
        std::memcpy(p + 6, &fn_addr, 8);

        int64_t rel64 = static_cast<int64_t>(reinterpret_cast<uint64_t>(p)) - static_cast<int64_t>(site + 5);
        if (rel64 < INT32_MIN || rel64 > INT32_MAX) return;
        int32_t rel32 = static_cast<int32_t>(rel64);

        FlushInstructionCache(GetCurrentProcess(), original, 0x40);

        uint8_t patch_bytes[8] = { 0xE9, 0, 0, 0, 0, 0x90, 0x90, 0x90 };
        std::memcpy(patch_bytes + 1, &rel32, 4);
        uint64_t patch_u64 = 0;
        std::memcpy(&patch_u64, patch_bytes, 8);

        if (atomic_write_code8(site, patch_u64)) {
            frame_site_.store(site, std::memory_order_release);
        }
    }

    bool uninstall_locked() {
        redirect_enabled_.store(false, std::memory_order_release);
        frame_cb_.store(nullptr, std::memory_order_release);
        uint64_t wsite = weapon_site_.load(std::memory_order_acquire);
        uint64_t fsite = frame_site_.load(std::memory_order_acquire);
        bool restored = true;

        if (wsite != 0) {
            if (atomic_write_code8(wsite, kWeaponExpect)) weapon_site_.store(0, std::memory_order_release);
            else restored = false;
        }
        if (fsite != 0) {
            if (atomic_write_code8(fsite, kFrameExpect)) frame_site_.store(0, std::memory_order_release);
            else restored = false;
        }
        if (wsite != 0 || fsite != 0) {
            Sleep(60);
            for (int i = 0; i < 100 && in_flight_.load(std::memory_order_acquire) != 0; ++i) {
                Sleep(5);
            }
        }
        if (restored) installed_base_.store(0, std::memory_order_release);
        return restored && in_flight_.load(std::memory_order_acquire) == 0;
    }

    std::mutex install_mtx_;
    std::atomic<uint64_t> installed_base_{ 0 };
    uint8_t* tramp_page_ = nullptr;
    FnCalcFireVec orig_calc_fire_ = nullptr;
    FnGameFrame orig_game_frame_ = nullptr;

    std::atomic<uint64_t> weapon_site_{ 0 };
    std::atomic<uint64_t> frame_site_{ 0 };
    std::atomic<uint32_t> in_flight_{ 0 };
    std::atomic<bool> redirect_enabled_{ false };
    std::atomic<FnGameFrameCallback> frame_cb_{ nullptr };
    std::atomic<uint64_t> shots_count_{ 0 };
    std::atomic<uint64_t> frame_entries_{ 0 };
    std::atomic<uint64_t> frame_returns_{ 0 };
    std::atomic<uint64_t> cover_blocked_shots_{ 0 };
    std::atomic<uint64_t> cover_unknown_shots_{ 0 };
    std::atomic<uint64_t> predicted_shots_{ 0 };

    std::mutex target_mtx_;
    TargetRedirectSnapshot target_{};
    TargetCoverFeedback cover_feedback_{};
    ShotAimTelemetry aim_telemetry_{};

    std::mutex trace_mtx_;
    std::array<ShotTraceEntry, 16> traces_{};
    size_t trace_cursor_ = 0;
};

} // namespace gta6_mod
