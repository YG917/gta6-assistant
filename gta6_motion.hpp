#pragma once

#include "gta6_visibility.hpp"
#include <limits>

namespace gta6 {
namespace motion_detail {
constexpr uint64_t kPhysicsComponentRva = 0x050BB780;
constexpr uint64_t kWorldVelocityRva = 0x04E40A00;
constexpr uint64_t kCurrentVehicleRva = 0x04DD7510;
using PhysicsFn = uint64_t(__fastcall*)(uint32_t);
using VelocityFn = void(__fastcall*)(uint64_t, float*);
using VehicleFn = uint64_t(__fastcall*)(uint32_t);

// Only called inside the public wrappers' SEH boundary. These are necessary
// identity checks, not a substitute for the owning game/weapon execution phase.
inline bool entity_header_valid(uint64_t base, uint64_t entity) noexcept {
    if (!ptr_ok(entity)) return false;
    const uint64_t table = *reinterpret_cast<const uint64_t*>(entity);
    return table >= base && table < base + EXPECTED_IMAGE_SIZE;
}
} // namespace motion_detail

// Verified 1.0.2.1 GET_ENTITY_SPEED_VECTOR(..., FALSE) inner path.
// Call only from an initialized game/weapon thread: the physics getter uses
// game TLS and physics read locks. It already resolves attachment motion.
// See docs/COMPATIBILITY.md. No carrier velocity is added here.
inline bool seh_query_world_velocity(uint64_t base, uint64_t entity, Vec3& out) noexcept {
    out = {};
    __try {
        if (!visibility_detail::seh_context_available(base) ||
            !motion_detail::entity_header_valid(base, entity)) return false;
        const uint32_t handle = *reinterpret_cast<const uint32_t*>(entity + 0x9C);
        const uint64_t physics = reinterpret_cast<motion_detail::PhysicsFn>(
            base + motion_detail::kPhysicsComponentRva)(handle);
        if (!ptr_ok(physics)) return false;
        // The native getter itself follows this packed owner pointer. Checking
        // it rejects an ECS component that no longer belongs to this entity.
        if ((*reinterpret_cast<const uint64_t*>(physics + 8) & ~uint64_t{0xF}) != entity) return false;
        constexpr float unset = std::numeric_limits<float>::quiet_NaN();
        alignas(16) float velocity[4]{unset, unset, unset, unset};
        reinterpret_cast<motion_detail::VelocityFn>(base + motion_detail::kWorldVelocityRva)(physics, velocity);
        if (!std::isfinite(velocity[0]) || !std::isfinite(velocity[1]) || !std::isfinite(velocity[2]) ||
            *reinterpret_cast<const uint32_t*>(entity + 0x9C) != handle ||
            (*reinterpret_cast<const uint64_t*>(physics + 8) & ~uint64_t{0xF}) != entity) return false;
        // Zero is a legitimate written velocity; magnitude alone says nothing
        // about query validity. The native machine return value is not status.
        out = {velocity[0], velocity[1], velocity[2]};
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = {};
        return false;
    }
}

// True means a validated current type-2 vehicle was found. False also covers
// "not currently in a vehicle"; output is zero on every false return.
// Uses the strict path of IS_PED_IN_ANY_VEHICLE(..., FALSE, FALSE, FALSE),
// rather than GET_VEHICLE_PED_IS_USING's retained/secondary vehicle path.
inline bool seh_current_ped_vehicle(uint64_t base, uint64_t ped, uint64_t& vehicle) noexcept {
    vehicle = 0;
    __try {
        if (!visibility_detail::seh_context_available(base) ||
            !motion_detail::entity_header_valid(base, ped) ||
            *reinterpret_cast<const uint8_t*>(ped + 0x30) != 3) return false;
        const uint32_t handle = *reinterpret_cast<const uint32_t*>(ped + 0x9C);
        const uint64_t candidate = reinterpret_cast<motion_detail::VehicleFn>(
            base + motion_detail::kCurrentVehicleRva)(handle);
        if (candidate == ped || !motion_detail::entity_header_valid(base, candidate) ||
            *reinterpret_cast<const uint8_t*>(candidate + 0x30) != 2 ||
            *reinterpret_cast<const uint32_t*>(ped + 0x9C) != handle) return false;
        vehicle = candidate;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        vehicle = 0;
        return false;
    }
}

} // namespace gta6
