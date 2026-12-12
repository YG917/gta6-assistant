#pragma once
// Verified native weapon reads for LarpCity 1.0.2.1.
// ABI, caller restrictions and remaining runtime checks:
// the summarized native-call constraints in docs/COMPATIBILITY.md.
// No projectile constructor is invoked here.

#include "gta6_mem.hpp"
#include <intrin.h>
#include <limits>

namespace gta6 {

struct WeaponAimRay {
    uint64_t weapon = 0;
    Vec3 origin{}, end{};
    bool valid = false;
    // Optional physical muzzle diagnostic; not a replacement for origin.
    Vec3 physical_muzzle{};
    bool physical_muzzle_valid = false;
};

namespace weapon_detail {

constexpr uint64_t kPedWeaponComponentRva = 0x04F3A1D0;
constexpr uint64_t kCurrentWeaponRva = 0x050975B0;
constexpr uint64_t kAimRayRva = 0x0103BA50;
constexpr uint64_t kMuzzlePositionRva = 0x05050780;
constexpr uint64_t kMuzzleCacheOffset = 0xC30;
constexpr uint64_t kMuzzleCacheStride = 0x50;
constexpr uint64_t kWeaponManagerOffset = 5136;
constexpr uint64_t kWeaponEntityOffset = 832;
constexpr uint64_t kOrdinaryBulletReturnRva = 0x025300C2;
constexpr uint64_t kShotSpeedOffset = 0x1D0;

using ComponentFn = uint64_t(__fastcall*)(uint32_t);
using CurrentWeaponFn = uint64_t(__fastcall*)(uint64_t, uint32_t);
using AimRayFn = uint8_t(__fastcall*)(uint64_t, uint64_t, float*, float*, uint16_t);
using MuzzlePositionFn = uint64_t(__fastcall*)(uint64_t, const float*, float*);

inline bool valid_image(uint64_t base) noexcept {
    // The public entry points contain SEH; this helper does not call natives.
    if (!ptr_ok(base)) return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0x40 ||
        dos->e_lfanew > 0x1000) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    return nt->Signature == IMAGE_NT_SIGNATURE &&
        nt->FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 &&
        nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
        nt->OptionalHeader.SizeOfImage == EXPECTED_IMAGE_SIZE;
}

inline bool game_tls_available() noexcept {
    const auto* tls = reinterpret_cast<const uint64_t*>(__readgsqword(0x58));
    return tls && ptr_ok(tls[0]);
}

inline bool finite_xyz(const float* p) noexcept {
    return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]);
}

} // namespace weapon_detail

// Optional game-thread diagnostic. This is the physical muzzle cache, not a
// promise that the final shot request will use exactly this origin. The native
// returns its cache pointer even when it falls back to the supplied matrix.
inline bool seh_query_current_weapon_muzzle(uint64_t base, uint64_t ped,
    uint64_t expected_weapon, Vec3& out) noexcept {
    out = {};
    __try {
        if (!weapon_detail::valid_image(base) || !ptr_ok(ped) ||
            !ptr_ok(expected_weapon) || !weapon_detail::game_tls_available() ||
            *reinterpret_cast<const uint64_t*>(base + RVA_LOCAL_PLAYER) != ped) return false;

        const uint32_t ped_ecs = *reinterpret_cast<const uint32_t*>(ped + 0x9C);
        const auto component_fn = reinterpret_cast<weapon_detail::ComponentFn>(
            base + weapon_detail::kPedWeaponComponentRva);
        const auto weapon_fn = reinterpret_cast<weapon_detail::CurrentWeaponFn>(
            base + weapon_detail::kCurrentWeaponRva);
        const uint64_t component = component_fn(ped_ecs);
        if (!ptr_ok(component) || weapon_fn(component +
                weapon_detail::kWeaponManagerOffset, 0) != expected_weapon) return false;

        const float unwritten = std::numeric_limits<float>::quiet_NaN();
        alignas(16) float fallback[16];
        alignas(16) float position[4] = { unwritten, unwritten, unwritten, unwritten };
        for (float& cell : fallback) cell = unwritten;
        const uint64_t cache = reinterpret_cast<weapon_detail::MuzzlePositionFn>(
            base + weapon_detail::kMuzzlePositionRva)(expected_weapon, fallback, position);
        const uint64_t first_cache = expected_weapon + weapon_detail::kMuzzleCacheOffset;
        if ((cache != first_cache && cache != first_cache + weapon_detail::kMuzzleCacheStride) ||
            *reinterpret_cast<const uint8_t*>(cache + 0x48) != 1 ||
            !weapon_detail::finite_xyz(position) ||
            *reinterpret_cast<const uint64_t*>(base + RVA_LOCAL_PLAYER) != ped ||
            *reinterpret_cast<const uint32_t*>(ped + 0x9C) != ped_ecs) return false;
        const uint64_t final_component = component_fn(ped_ecs);
        if (!ptr_ok(final_component) || weapon_fn(final_component +
                weapon_detail::kWeaponManagerOffset, 0) != expected_weapon) return false;

        out = { position[0], position[1], position[2] };
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = {};
        return false;
    }
}

// Game-frame producer only. The native wrapper reads the current game camera
// and weapon state; a non-null TLS slot alone does not make a worker suitable.
inline bool seh_query_current_weapon_ray(uint64_t base, uint64_t ped,
    WeaponAimRay& out) noexcept {
    out = {};
    __try {
        if (!weapon_detail::valid_image(base) || !ptr_ok(ped) ||
            !weapon_detail::game_tls_available() ||
            *reinterpret_cast<const uint64_t*>(base + RVA_LOCAL_PLAYER) != ped) return false;

        const uint32_t ped_ecs = *reinterpret_cast<const uint32_t*>(ped + 0x9C);
        const uint64_t component = reinterpret_cast<weapon_detail::ComponentFn>(
            base + weapon_detail::kPedWeaponComponentRva)(ped_ecs);
        if (!ptr_ok(component)) return false;
        // The game's own aiming path uses this manager and selector 0.
        const uint64_t weapon = reinterpret_cast<weapon_detail::CurrentWeaponFn>(
            base + weapon_detail::kCurrentWeaponRva)(
                component + weapon_detail::kWeaponManagerOffset, 0);
        if (!ptr_ok(weapon) || !ptr_ok(*reinterpret_cast<const uint64_t*>(
                weapon + weapon_detail::kWeaponEntityOffset))) return false;

        const float unwritten = std::numeric_limits<float>::quiet_NaN();
        alignas(16) float origin[4] = { unwritten, unwritten, unwritten, unwritten };
        alignas(16) float end[4] = { unwritten, unwritten, unwritten, unwritten };
        // Flags=0 is used by native 0x103A6B0 for a current-weapon aim query.
        const uint8_t success = reinterpret_cast<weapon_detail::AimRayFn>(
            base + weapon_detail::kAimRayRva)(ped, weapon, origin, end, 0);
        if (!success || !weapon_detail::finite_xyz(origin) ||
            !weapon_detail::finite_xyz(end)) return false;
        const double dx = double(end[0]) - origin[0];
        const double dy = double(end[1]) - origin[1];
        const double dz = double(end[2]) - origin[2];
        const double distance_sq = dx * dx + dy * dy + dz * dz;
        if (!std::isfinite(distance_sq) || distance_sq <= 1e-8 ||
            *reinterpret_cast<const uint64_t*>(base + RVA_LOCAL_PLAYER) != ped ||
            *reinterpret_cast<const uint32_t*>(ped + 0x9C) != ped_ecs) return false;

        out.weapon = weapon;
        out.origin = { origin[0], origin[1], origin[2] };
        out.end = { end[0], end[1], end[2] };
        out.valid = true;
        // Failure is isolated from the existing aim-ray success/valid contract.
        out.physical_muzzle_valid = seh_query_current_weapon_muzzle(
            base, ped, weapon, out.physical_muzzle);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = {};
        return false;
    }
}

// Capture _ReturnAddress() in hook_calc_fire_vec itself, BEFORE calling the
// trampoline, and pass that saved value here. Capturing it in this helper would
// identify the helper's caller, not the engine call site.
inline bool seh_query_bullet_speed(uint64_t base, uint64_t caller,
    const uint8_t* fire_params, float& out_speed) noexcept {
    out_speed = 0.f;
    __try {
        if (!weapon_detail::valid_image(base) ||
            caller != base + weapon_detail::kOrdinaryBulletReturnRva ||
            !ptr_ok(reinterpret_cast<uint64_t>(fire_params))) return false;

        // Only this verified call site has already initialized +0x1D0 before
        // CalcFireVec. The physical-projectile caller initializes it afterwards.
        // Also reject a modified call instruction rather than trusting an RVA
        // match from an incompatible or differently patched binary.
        if (*reinterpret_cast<const uint8_t*>(caller - 5) != 0xE8) return false;
        const int32_t relative = *reinterpret_cast<const int32_t*>(caller - 4);
        const uint64_t destination = static_cast<uint64_t>(static_cast<int64_t>(caller) + relative);
        if (destination != base + RVA_WEAPON_CALC) return false;

        const float speed = *reinterpret_cast<const float*>(
            fire_params + weapon_detail::kShotSpeedOffset);
        if (!std::isfinite(speed) || speed <= 0.f) return false;
        out_speed = speed;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out_speed = 0.f;
        return false;
    }
}

} // namespace gta6
