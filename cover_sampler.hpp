#pragma once

#include "gta6_visibility.hpp"
#include <chrono>

namespace gta6 {

struct CoverSamplingSettings {
    bool enabled = true;
    bool colorize = false;
    bool cops_only = false;
    int selection_mode = 0;
    int preferred_bone = 0;
    float fov_px = 240.f; // Radius at 1080p, matching the selection UI.
};

struct CoverSamplingStats {
    uint32_t probes = 0, clear = 0, blocked = 0, unknown = 0;
    uint32_t tracking_probes = 0, color_probes = 0;
    double elapsed_ms = 0;
};

inline double cover_clock_seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

inline bool cover_player_head(uint64_t base, uint64_t player, Vec3& out) {
    float xyz[3]{};
    if (!seh_query_ped_bone_inproc(base, player, BONETAG_HEAD, -1, nullptr, xyz)) return false;
    out = {xyz[0], xyz[1], xyz[2]};
    return true;
}

// Optional test seam. Production defaults invoke game-thread-only helpers.
struct CoverSamplingHooks {
    bool (*player_head)(uint64_t, uint64_t, Vec3&) = &cover_player_head;
    bool (*player_ref)(uint64_t, uint64_t, ScriptEntityRef&) = &seh_local_player_ref;
    CoverResult (*trace)(uint64_t, const Vec3&, const Vec3&, const ScriptEntityRef&, uint64_t) = &seh_trace_cover;
    double (*clock_seconds)() = &cover_clock_seconds;
};

// Budget gaps are not negative visibility observations. Keep the last actual
// observation briefly for color continuity, then fade it out. Target selection
// still uses the separate, strictly fresh cover masks below.
class CoverColorState {
public:
    static constexpr double kHoldSeconds = 0.350;
    static constexpr double kFadeSeconds = 0.080;

    void observe(uint8_t bone, CoverResult result, double now) {
        if (bone >= HUMAN_BONE_COUNT || !std::isfinite(now)) return;
        auto& state = bones_[bone];
        state.known = result != CoverResult::Unknown;
        state.clear = result == CoverResult::Clear;
        state.observed = now;
    }
    std::array<float, HUMAN_BONE_COUNT> advance(uint32_t valid_bones, double now) {
        std::array<float, HUMAN_BONE_COUNT> output{};
        if (!std::isfinite(now) || (last_update_ >= 0 && now < last_update_)) {
            *this = {};
            return output;
        }
        const double elapsed = last_update_ >= 0 ? now - last_update_ : kFadeSeconds;
        const float step = static_cast<float>(std::clamp(elapsed / kFadeSeconds, 0.0, 1.0));
        for (uint8_t bone = 0; bone < HUMAN_BONE_COUNT; ++bone) {
            auto& state = bones_[bone];
            if (!(valid_bones & (1U << bone))) { state = {}; continue; }
            const double age = now - state.observed;
            const float target = state.known && state.clear && age >= 0 && age <= kHoldSeconds ? 1.f : 0.f;
            state.strength = target > state.strength ? std::min(target, state.strength + step)
                : std::max(target, state.strength - step);
            output[bone] = state.strength;
        }
        last_update_ = now;
        return output;
    }
private:
    struct Bone { double observed = 0; float strength = 0; bool known = false, clear = false; };
    std::array<Bone, HUMAN_BONE_COUNT> bones_{};
    double last_update_ = -1;
};

// One owner, called only from the game-frame producer. No worker/Present calls.
class CoverSampler {
public:
    static constexpr uint32_t kMaxProbes = 8;
    static constexpr uint32_t kMaxColorProbes = 64;
    static constexpr double kBudgetSeconds = 0.0008;
    static constexpr double kCacheSeconds = 0.120;
    static constexpr float kPositionToleranceSq = 0.0001f;

    explicit CoverSampler(CoverSamplingHooks hooks = {}) : hooks_(hooks) {}

    CoverSamplingStats update(uint64_t base, uint64_t player, const CameraData& cam,
        std::vector<NpcRenderEntry>& npcs, const CoverSamplingSettings& settings,
        double now, uint64_t locked_ped, uint32_t locked_bone_tag,
        const Vec3* visibility_origin = nullptr) {
        CoverSamplingStats stats{};
        for (auto& npc : npcs) {
            npc.cover_tested_mask = npc.cover_clear_mask = 0;
            npc.cover_color_strength.fill(0.f);
        }
        if (!settings.enabled || !base || !player || !cam.valid || !std::isfinite(now) ||
            !hooks_.player_head || !hooks_.player_ref || !hooks_.trace || !hooks_.clock_seconds) {
            invalidate();
            return stats;
        }
        const double started = hooks_.clock_seconds();
        if (!std::isfinite(started)) { invalidate(); return stats; }
        const auto finish = [&]() {
            stats.elapsed_ms = elapsed(started) * 1000.0;
            return stats;
        };
        Vec3 from{};
        ScriptEntityRef ignore{};
        const bool have_origin = visibility_origin ? (from = *visibility_origin, finite(from))
            : hooks_.player_head(base, player, from);
        if (!have_origin || !finite(from) ||
            !hooks_.player_ref(base, player, ignore)) {
            invalidate();
            return finish();
        }
        if (base_ != base || player_ != player || now < last_now_ ||
            ignore.cells[0] != player_ref_.cells[0] || ignore.cells[1] != player_ref_.cells[1]) {
            invalidate();
        }
        base_ = base; player_ = player; player_ref_ = ignore; last_now_ = now;
        ++frame_;

        float width = static_cast<float>(cam.render_w), height = static_cast<float>(cam.render_h);
        if (cam.has_viewport_cols && std::isfinite(cam.inv_vp_w) && std::isfinite(cam.inv_vp_h) &&
            cam.inv_vp_w > 0.f && cam.inv_vp_h > 0.f) {
            width = 1.f / cam.inv_vp_w;
            height = 1.f / cam.inv_vp_h;
        }
        if (!std::isfinite(width) || !std::isfinite(height) || width <= 0.f || height <= 0.f ||
            !std::isfinite(settings.fov_px) || settings.fov_px < 0.f) return finish();
        const float radius = settings.fov_px * height / 1080.f;
        std::array<Candidate, kCapacity> candidates{};
        size_t count = 0;
        for (auto& npc : npcs) {
            if (count == candidates.size()) break; // Matches the nearest-128 scene limit.
            if (!npc.has_skeleton || !npc.ptr) continue;
            const bool target_allowed = npc.targetable && (!settings.cops_only || npc.is_cop);
            if (!target_allowed && !settings.colorize) continue;
            Candidate candidate{};
            candidate.npc = &npc;
            float nearest = 1e30f;
            uint8_t nearest_bone = kNoBone;
            for (uint8_t bone = 0; bone < HUMAN_BONE_COUNT; ++bone) {
                if (!npc.bone_ok(bone) || !finite(npc.bones[bone])) continue;
                candidate.bones |= 1U << bone;
                float x = 0.f, y = 0.f;
                if (!GameEngine::project(cam, npc.bones[bone], width, height, x, y) ||
                    x < -60.f || x > width + 60.f || y < -60.f || y > height + 60.f) continue;
                if (x >= 0.f && x <= width && y >= 0.f && y <= height)
                    candidate.color_bones |= 1U << bone;
                const float dx = x - width * 0.5f, dy = y - height * 0.5f;
                const float d2 = dx * dx + dy * dy;
                if (d2 < nearest) { nearest = d2; nearest_bone = bone; }
            }
            if (!candidate.bones) continue;
            candidate.tracking = target_allowed && (settings.selection_mode == 1
                ? (std::isfinite(npc.dist) && npc.dist >= 0.f) : nearest <= radius * radius);
            if (!candidate.tracking && !(settings.colorize && candidate.color_bones)) continue;
            candidate.metric = settings.selection_mode == 1 && std::isfinite(npc.dist) && npc.dist >= 0.f
                ? npc.dist : nearest;
            candidate.preferred = preferred(settings.preferred_bone, nearest_bone, candidate.bones);
            candidate.cache = &entry(npc);
            if (candidate.cache->preferred != candidate.preferred) {
                candidate.cache->preferred = candidate.preferred;
                candidate.cache->next_bone = candidate.preferred;
                candidate.cache->preferred_pending = true;
            }
            candidates[count++] = candidate;
        }
        std::sort(candidates.begin(), candidates.begin() + count, [](const Candidate& a, const Candidate& b) {
            if (a.tracking != b.tracking) return a.tracking;
            if (a.cache->last_probe != b.cache->last_probe) return a.cache->last_probe < b.cache->last_probe;
            if (a.metric != b.metric) return a.metric < b.metric;
            return a.npc->ptr < b.npc->ptr;
        });

        const auto can_probe = [&](uint32_t limit) {
            return stats.probes < limit && elapsed(started) < kBudgetSeconds;
        };
        const auto probe = [&](Candidate& candidate, uint8_t bone, bool for_color = false) {
            candidate.attempted |= 1U << bone;
            Sample& sample = candidate.cache->samples[bone];
            // Clear first: an Unknown return may never preserve an earlier Clear.
            sample = {};
            const CoverResult result = hooks_.trace(base, from, candidate.npc->bones[bone], ignore, candidate.npc->ptr);
            sample = {from, candidate.npc->bones[bone], now + elapsed(started), result, true};
            candidate.cache->colors.observe(bone, result, sample.when);
            ++stats.probes;
            if (result == CoverResult::Clear) ++stats.clear;
            else if (result == CoverResult::Blocked) ++stats.blocked;
            else ++stats.unknown;
            if (for_color) {
                ++stats.color_probes;
                candidate.cache->last_color_probe = ++probe_sequence_;
                candidate.cache->next_color_bone = (bone + 1) % HUMAN_BONE_COUNT;
            } else {
                ++stats.tracking_probes;
                candidate.cache->last_probe = ++probe_sequence_;
                candidate.cache->next_bone = (bone + 1) % HUMAN_BONE_COUNT;
            }
            if (bone == candidate.cache->preferred) candidate.cache->preferred_pending = false;
            if (result == CoverResult::Clear) candidate.cache->last_clear = bone;
            else if (candidate.cache->last_clear == bone) candidate.cache->last_clear = kNoBone;
        };

        // Invalidate the locked bone even if this frame has exhausted its budget.
        // Its admission therefore always requires this frame's successful trace.
        Candidate* forced = nullptr;
        Candidate* locked_candidate = nullptr;
        for (size_t i = 0; i < count; ++i) {
            auto& candidate = candidates[i];
            if (!candidate.tracking || candidate.npc->ptr != locked_ped) continue;
            locked_candidate = &candidate;
            for (uint8_t bone = 0; bone < HUMAN_BONE_COUNT; ++bone) {
                if (kHumanBoneTags[bone] != locked_bone_tag || !(candidate.bones & (1U << bone))) continue;
                candidate.cache->samples[bone] = {};
                if (can_probe(kMaxProbes)) { probe(candidate, bone); forced = &candidate; }
                break;
            }
            break;
        }

        // Oldest entity gets its turn first. Only after everyone has had one
        // turn may a blocked entity spend more rays on its remaining joints.
        for (uint8_t round = 0; round < HUMAN_BONE_COUNT && can_probe(kMaxProbes); ++round) {
            bool progressed = round == 0 && forced != nullptr;
            for (size_t i = 0; i < count && can_probe(kMaxProbes); ++i) {
                auto& candidate = candidates[i];
                if (!candidate.tracking) continue;
                if (round == 0 && &candidate == forced) continue;
                const uint8_t bone = next_bone(candidate, from, now + elapsed(started));
                if (bone == kNoBone) continue;
                probe(candidate, bone);
                progressed = true;
            }
            if (!progressed) break;
        }

        if (settings.colorize && can_probe(kMaxColorProbes)) {
            // The same short-lived results serve both selection and coloring.
            // Do not stop at the first exposed joint: complete the locked
            // person's visible skeleton, then rotate fairly among other people.
            if (locked_candidate) {
                for (uint8_t n = 0; n < HUMAN_BONE_COUNT && can_probe(kMaxColorProbes); ++n) {
                    const uint8_t bone = next_color_bone(*locked_candidate, from, now + elapsed(started));
                    if (bone == kNoBone) break;
                    probe(*locked_candidate, bone, true);
                }
            }
            std::array<Candidate*, kCapacity> color_candidates{};
            size_t color_count = 0;
            for (size_t i = 0; i < count; ++i)
                if (candidates[i].color_bones) color_candidates[color_count++] = &candidates[i];
            std::sort(color_candidates.begin(), color_candidates.begin() + color_count,
                [](const Candidate* a, const Candidate* b) {
                    if (a->cache->last_color_probe != b->cache->last_color_probe)
                        return a->cache->last_color_probe < b->cache->last_color_probe;
                    if (a->metric != b->metric) return a->metric < b->metric;
                    return a->npc->ptr < b->npc->ptr;
                });
            for (uint8_t round = 0; round < HUMAN_BONE_COUNT && can_probe(kMaxColorProbes); ++round) {
                bool progressed = false;
                for (size_t i = 0; i < color_count && can_probe(kMaxColorProbes); ++i) {
                    auto& candidate = *color_candidates[i];
                    const uint8_t bone = next_color_bone(candidate, from, now + elapsed(started));
                    if (bone == kNoBone) continue;
                    probe(candidate, bone, true);
                    progressed = true;
                }
                if (!progressed) break;
            }
        }
        const double at = now + elapsed(started);
        for (size_t i = 0; i < count; ++i) {
            auto& candidate = candidates[i];
            candidate.npc->cover_color_strength = candidate.cache->colors.advance(candidate.bones, at);
            for (uint8_t bone = 0; bone < HUMAN_BONE_COUNT; ++bone) {
                const Sample& sample = candidate.cache->samples[bone];
                if (!(candidate.bones & (1U << bone)) || !fresh(sample, from, candidate.npc->bones[bone], at)) continue;
                if (sample.result == CoverResult::Blocked || sample.result == CoverResult::Clear)
                    candidate.npc->cover_tested_mask |= 1U << bone;
                if (sample.result == CoverResult::Clear) candidate.npc->cover_clear_mask |= 1U << bone;
            }
        }
        return finish();
    }

private:
    static constexpr uint8_t kNoBone = 255;
    static constexpr size_t kCapacity = 128;
    struct Sample {
        Vec3 from{}, to{};
        double when = 0;
        CoverResult result = CoverResult::Unknown;
        bool sampled = false;
    };
    struct Entry {
        uint64_t ped = 0, seen_frame = 0, last_probe = 0, last_color_probe = 0;
        uint32_t handle = 0;
        uint8_t next_bone = 0, next_color_bone = 0, preferred = kNoBone, last_clear = kNoBone;
        bool preferred_pending = true;
        std::array<Sample, HUMAN_BONE_COUNT> samples{};
        CoverColorState colors{};
    };
    struct Candidate {
        NpcRenderEntry* npc = nullptr;
        Entry* cache = nullptr;
        uint32_t bones = 0, color_bones = 0, attempted = 0;
        bool tracking = false;
        float metric = 0;
        uint8_t preferred = 0;
    };
    static bool finite(const Vec3& p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }
    static bool stationary(const Vec3& a, const Vec3& b) {
        const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
        return x * x + y * y + z * z <= kPositionToleranceSq;
    }
    static bool fresh(const Sample& sample, const Vec3& from, const Vec3& to, double now) {
        const double age = now - sample.when;
        return sample.sampled && age >= 0 && age <= kCacheSeconds &&
            stationary(from, sample.from) && stationary(to, sample.to);
    }
    static uint8_t preferred(int choice, uint8_t nearest, uint32_t bones) {
        uint8_t bone = choice == 1 ? nearest : choice == 2 ? BONE_NECK :
            choice == 3 ? BONE_SPINE3 : choice == 4 ? BONE_PELVIS : BONE_HEAD;
        if (bone < HUMAN_BONE_COUNT && (bones & (1U << bone))) return bone;
        for (uint8_t fallback : {BONE_HEAD, BONE_NECK, BONE_SPINE3, BONE_PELVIS})
            if (bones & (1U << fallback)) return fallback;
        for (uint8_t i = 0; i < HUMAN_BONE_COUNT; ++i) if (bones & (1U << i)) return i;
        return kNoBone;
    }
    uint8_t next_bone(const Candidate& candidate, const Vec3& from, double now) const {
        const Entry& cache = *candidate.cache;
        if (cache.preferred_pending && !(candidate.attempted & (1U << candidate.preferred))) return candidate.preferred;
        bool has_clear = false;
        for (uint8_t bone = 0; bone < HUMAN_BONE_COUNT; ++bone) {
            if ((candidate.bones & (1U << bone)) && cache.samples[bone].result == CoverResult::Clear &&
                fresh(cache.samples[bone], from, candidate.npc->bones[bone], now)) has_clear = true;
        }
        if (has_clear) {
            // Keep a visible fallback, but periodically recover the user's
            // preferred joint after it emerges from cover. Movement alone does
            // not turn this into an extra preferred-joint ray every frame.
            const Sample& first = cache.samples[candidate.preferred];
            const bool preferred_clear = first.result == CoverResult::Clear &&
                fresh(first, from, candidate.npc->bones[candidate.preferred], now);
            if (!preferred_clear && !(candidate.attempted & (1U << candidate.preferred)) &&
                (!first.sampled || now - first.when >= kCacheSeconds)) return candidate.preferred;
            return kNoBone;
        }
        if (cache.last_clear < HUMAN_BONE_COUNT && (candidate.bones & (1U << cache.last_clear)) &&
            !(candidate.attempted & (1U << cache.last_clear))) return cache.last_clear;
        for (uint8_t n = 0; n < HUMAN_BONE_COUNT; ++n) {
            const uint8_t bone = (cache.next_bone + n) % HUMAN_BONE_COUNT;
            if (!(candidate.bones & (1U << bone)) || (candidate.attempted & (1U << bone))) continue;
            if (!fresh(cache.samples[bone], from, candidate.npc->bones[bone], now)) return bone;
        }
        return kNoBone;
    }
    uint8_t next_color_bone(const Candidate& candidate, const Vec3& from, double now) const {
        const Entry& cache = *candidate.cache;
        for (uint8_t n = 0; n < HUMAN_BONE_COUNT; ++n) {
            const uint8_t bone = (cache.next_color_bone + n) % HUMAN_BONE_COUNT;
            if (!(candidate.color_bones & (1U << bone)) || (candidate.attempted & (1U << bone))) continue;
            if (!fresh(cache.samples[bone], from, candidate.npc->bones[bone], now)) return bone;
        }
        return kNoBone;
    }
    Entry& entry(const NpcRenderEntry& npc) {
        Entry* oldest = &cache_[0];
        for (auto& current : cache_) {
            if (current.ped == npc.ptr) {
                if (current.handle != npc.entity_handle) current = {};
                current.ped = npc.ptr; current.handle = npc.entity_handle; current.seen_frame = frame_;
                return current;
            }
            if (!current.ped || current.seen_frame < oldest->seen_frame) oldest = &current;
        }
        *oldest = {};
        oldest->ped = npc.ptr; oldest->handle = npc.entity_handle; oldest->seen_frame = frame_;
        return *oldest;
    }
    double elapsed(double started) const {
        const double seconds = hooks_.clock_seconds() - started;
        return std::isfinite(seconds) && seconds >= 0 ? seconds : kBudgetSeconds;
    }
    void invalidate() {
        if (base_ || player_) cache_ = {};
        base_ = player_ = frame_ = probe_sequence_ = 0;
        player_ref_ = {}; last_now_ = 0;
    }
    CoverSamplingHooks hooks_;
    std::array<Entry, kCapacity> cache_{};
    uint64_t base_ = 0, player_ = 0, frame_ = 0, probe_sequence_ = 0;
    ScriptEntityRef player_ref_{};
    double last_now_ = 0;
};

} // namespace gta6
