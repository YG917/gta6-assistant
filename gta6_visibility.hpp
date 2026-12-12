#pragma once
// Native synchronous cover probes for the verified LarpCity 1.0.2.1 build.
// Approach: ACDevkit/Kerosene src/weapons.cpp::aimHit, checked in-game upstream.
// https://github.com/ACDevkit/Kerosene/blob/ceb9154eab26385e9837bc8ff809ce5fcecc3049/src/weapons.cpp
// The native inner ABIs and lifetime rules were checked against this local EXE;
// see docs/COMPATIBILITY.md. Call only from an initialized game execution context.
//
// MIT License
// Copyright (c) 2026 ACDevkit and the Kerosene contributors
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
// of the Software, and to permit persons to whom the Software is furnished to
// do so, subject to the following conditions: The above copyright notice and
// this permission notice shall be included in all copies or substantial portions
// of the Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
// EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
// MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO
// EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES
// OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
// ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
// DEALINGS IN THE SOFTWARE.

#include "gta6_mem.hpp"
#include <intrin.h>

namespace gta6 {

enum class CoverResult { Unknown, Blocked, Clear };

struct alignas(16) ScriptEntityRef {
    uint64_t cells[2]{};
};
static_assert(sizeof(ScriptEntityRef) == 16 && alignof(ScriptEntityRef) == 16);

namespace visibility_detail {

constexpr uint64_t kPlayerRefRva = 0x05172940;
constexpr uint64_t kStartSyncRva = 0x0447E110;
constexpr uint64_t kResultRva = 0x01ABA1A0;
constexpr uint32_t kUnknownStatus = 0xFFFFFFFFU;
constexpr size_t kPendingLimit = 4;

using PlayerRefFn = void(__fastcall*)(ScriptEntityRef*);
using ResolvePedFn = uint64_t(__fastcall*)(const ScriptEntityRef*);
using StartSyncFn = uint32_t(__fastcall*)(const float*, const float*, uint32_t,
    const ScriptEntityRef*, uint32_t);
using ResultFn = uint32_t(__fastcall*)(uint32_t, uint32_t*, float*, float*,
    ScriptEntityRef*, bool);

struct alignas(16) ProbeOutput {
    uint32_t hit = 0;
    alignas(16) float end[4]{};
    alignas(16) float normal[4]{};
    ScriptEntityRef entity{};
};

struct PendingProbe {
    uint64_t base = 0;
    uint32_t handle = 0;
};

struct ThreadProbes {
    PendingProbe pending[kPendingLimit]{};
    bool active = false;
    bool start_faulted = false;
};
inline thread_local ThreadProbes thread_probes{};

// This is a necessary context check, not permission to call from a new worker.
// The ray implementation uses game TLS slot 0 for physics lock nesting. A
// non-null TLS slot cannot prove the caller's phase is safe for re-entrancy.
inline bool seh_context_available(uint64_t base) noexcept {
    __try {
        if (!ptr_ok(base)) return false;
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0x40 ||
            dos->e_lfanew > 0x1000) return false;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE ||
            nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
            nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
            nt->OptionalHeader.SizeOfImage != EXPECTED_IMAGE_SIZE) return false;
        const auto* tls = reinterpret_cast<const uint64_t*>(__readgsqword(0x58));
        return tls && ptr_ok(tls[0]);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool finite_point(const Vec3& p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

inline uint32_t seh_poll(uint64_t base, uint32_t handle, ProbeOutput& out) noexcept {
    out = {};
    __try {
        // false preserves a generic hit reference; world geometry may have none.
        return reinterpret_cast<ResultFn>(base + kResultRva)(handle, &out.hit,
            out.end, out.normal, &out.entity, false);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return kUnknownStatus;
    }
}

inline bool seh_start(uint64_t base, const Vec3& from, const Vec3& to,
    const ScriptEntityRef& ignore, uint32_t& handle) noexcept {
    handle = 0;
    __try {
        alignas(16) const float a[4] = { from.x, from.y, from.z, 0.f };
        alignas(16) const float b[4] = { to.x, to.y, to.z, 0.f };
        const ScriptEntityRef aligned_ignore = ignore;
        // 56C3500 masks options with 3, so Kerosene's 7 is identical to 3 here.
        handle = reinterpret_cast<StartSyncFn>(base + kStartSyncRva)(a, b,
            0xFFFFFFFFU, &aligned_ignore, 3U);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool seh_resolve_ped(uint64_t base, const ScriptEntityRef& ref,
    uint64_t& ped) noexcept {
    ped = 0;
    __try {
        if (!(ref.cells[0] || ref.cells[1])) return true;
        const ScriptEntityRef aligned_ref = ref;
        ped = reinterpret_cast<ResolvePedFn>(base + RVA_RESOLVE_PED_REF)(&aligned_ref);
        return !ped || ptr_ok(ped);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The normal synchronous path returns a completed task before the start call
// returns. If that contract is unexpectedly broken, retain a bounded number of
// handles on their originating thread and use ONLY the native result consumer.
// Never free a pending physics task or poll a successfully consumed handle twice.
inline void drain_pending(uint64_t base, ThreadProbes& state) noexcept {
    for (auto& pending : state.pending) {
        if (!pending.handle || pending.base != base) continue;
        ProbeOutput discard{};
        const uint32_t status = seh_poll(base, pending.handle, discard);
        if (status == 0 || status == 2) pending = {};
    }
}

inline CoverResult trace(uint64_t base, const Vec3& from, const Vec3& to,
    const ScriptEntityRef& ignore, uint64_t target_ped, ThreadProbes& state) noexcept {
    drain_pending(base, state);
    if (state.start_faulted) return CoverResult::Unknown;

    PendingProbe* slot = nullptr;
    for (auto& pending : state.pending) {
        if (!pending.handle) { slot = &pending; break; }
    }
    if (!slot) return CoverResult::Unknown;

    uint64_t player = 0, current_player = 0;
    if (!seh_resolve_ped(base, ignore, player) || !ptr_ok(player) ||
        player == target_ped ||
        !seh_read_raw(base + RVA_LOCAL_PLAYER, &current_player, sizeof(current_player)) ||
        player != current_player) return CoverResult::Unknown;

    uint32_t handle = 0;
    if (!seh_start(base, from, to, ignore, handle)) {
        // A fault before the native start returns gives us no owned handle to
        // recover. Do not keep allocating queries in a broken thread context.
        state.start_faulted = true;
        return CoverResult::Unknown;
    }
    if (!handle) return CoverResult::Unknown;

    *slot = { base, handle };
    ProbeOutput out{};
    const uint32_t status = seh_poll(base, handle, out);
    if (status == 0 || status == 2) *slot = {};
    if (status != 2) return CoverResult::Unknown;
    if (!out.hit) return CoverResult::Clear;

    uint64_t hit_ped = 0;
    if (!seh_resolve_ped(base, out.entity, hit_ped)) return CoverResult::Unknown;
    return hit_ped == target_ped ? CoverResult::Clear : CoverResult::Blocked;
}

} // namespace visibility_detail

inline bool seh_local_player_ref(uint64_t base, uint64_t expected_player,
    ScriptEntityRef& out) noexcept {
    out = {};
    __try {
        if (!ptr_ok(expected_player) ||
            !visibility_detail::seh_context_available(base)) return false;
        ScriptEntityRef candidate{};
        reinterpret_cast<visibility_detail::PlayerRefFn>(
            base + visibility_detail::kPlayerRefRva)(&candidate);
        uint64_t resolved = 0;
        if (!visibility_detail::seh_resolve_ped(base, candidate, resolved) ||
            resolved != expected_player) return false;
        out = candidate;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = {};
        return false;
    }
}

inline CoverResult seh_trace_cover(uint64_t base, const Vec3& from, const Vec3& to,
    const ScriptEntityRef& ignore, uint64_t target_ped) noexcept {
    auto& state = visibility_detail::thread_probes;
    if (state.active) return CoverResult::Unknown;
    __try {
        if (!ptr_ok(target_ped) ||
            !visibility_detail::finite_point(from) ||
            !visibility_detail::finite_point(to) ||
            !visibility_detail::seh_context_available(base)) return CoverResult::Unknown;
        const double dx = double(to.x) - from.x;
        const double dy = double(to.y) - from.y;
        const double dz = double(to.z) - from.z;
        const double distance_sq = dx * dx + dy * dy + dz * dz;
        // Upstream's tested trace spans 1000 m. Reject degenerate/unbounded rays.
        if (!std::isfinite(distance_sq) || distance_sq < 1e-8 ||
            distance_sq > 1000.0 * 1000.0) return CoverResult::Unknown;
        state.active = true;
        const CoverResult result = visibility_detail::trace(
            base, from, to, ignore, target_ped, state);
        state.active = false;
        return result;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        state.active = false;
        return CoverResult::Unknown;
    }
}

} // namespace gta6
