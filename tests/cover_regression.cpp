#include "cover_sampler.hpp"
#include <cassert>
#include <functional>
#include <iostream>
#include <limits>

namespace {
using namespace gta6;
struct Call { uint64_t ped; Vec3 from, to; };
struct FakeGame {
    double clock = 10.0, ray_cost = 0.0, head_cost = 0.0;
    Vec3 head{};
    bool head_valid = true, ref_valid = true;
    uint64_t ref_generation = 1;
    std::vector<Call> calls;
    std::function<CoverResult(uint64_t, const Vec3&)> result;
} fake;

bool fake_head(uint64_t, uint64_t, Vec3& out) {
    fake.clock += fake.head_cost; out = fake.head; return fake.head_valid;
}
bool fake_ref(uint64_t, uint64_t player, ScriptEntityRef& out) {
    out.cells[0] = player; out.cells[1] = fake.ref_generation; return fake.ref_valid;
}
CoverResult fake_trace(uint64_t, const Vec3& from, const Vec3& to, const ScriptEntityRef& ignore, uint64_t ped) {
    assert(ignore.cells[0] == 0x10000);
    fake.calls.push_back({ped, from, to});
    fake.clock += fake.ray_cost;
    return fake.result ? fake.result(ped, to) : CoverResult::Clear;
}
double fake_clock() { return fake.clock; }
CoverSamplingHooks hooks() { return {&fake_head, &fake_ref, &fake_trace, &fake_clock}; }
CameraData camera() {
    CameraData c{};
    c.valid = c.has_cam_plane = true;
    c.fwd = {0, 1, 0}; c.right = {1, 0, 0}; c.up = {0, 0, 1};
    c.tan_half_fov = 1.f; c.aspect = 1920.f / 1080.f;
    c.render_w = 1920; c.render_h = 1080;
    return c;
}
NpcRenderEntry npc(uint32_t id = 1, uint32_t mask = 1U << BONE_HEAD) {
    NpcRenderEntry n{};
    n.ptr = 0x20000 + id * 0x1000;
    n.entity_handle = id;
    n.targetable = n.has_skeleton = true;
    n.dist = 10.f + static_cast<float>(id);
    n.bone_valid_mask = mask;
    for (uint8_t b = 0; b < HUMAN_BONE_COUNT; ++b) n.bones[b] = {0, 10, b * 0.01f};
    return n;
}
CoverSamplingStats update(CoverSampler& sampler, std::vector<NpcRenderEntry>& npcs, double now = 1.0,
    uint64_t locked = 0, uint32_t tag = BONETAG_HEAD, CoverSamplingSettings settings = {}, CameraData cam = camera()) {
    return sampler.update(0x140000000, 0x10000, cam, npcs, settings, now, locked, tag);
}

void test_cache_and_unknown() {
    fake = {};
    CoverSampler sampler(hooks());
    std::vector<NpcRenderEntry> npcs{npc()};
    assert(update(sampler, npcs).probes == 1);
    assert(npcs[0].cover_clear_mask == 1);
    assert(update(sampler, npcs, 1.050).probes == 0);
    assert(npcs[0].cover_clear_mask == 1);
    fake.result = [](uint64_t, const Vec3&) { return CoverResult::Unknown; };
    assert(update(sampler, npcs, 1.121).probes == 1);
    assert(npcs[0].cover_clear_mask == 0 && npcs[0].cover_tested_mask == 0);

    fake.result = {};
    npcs[0].entity_handle += 1;
    assert(update(sampler, npcs, 1.122).probes == 1);
    assert(npcs[0].cover_clear_mask == 1);
    fake.result = [](uint64_t, const Vec3&) { return CoverResult::Unknown; };
    npcs[0].entity_handle += 1;
    assert(update(sampler, npcs, 1.123).probes == 1);
    assert(npcs[0].cover_clear_mask == 0);
}

void test_movement_and_identity() {
    fake = {};
    CoverSampler sampler(hooks());
    std::vector<NpcRenderEntry> npcs{npc()};
    update(sampler, npcs);
    npcs[0].bones[BONE_HEAD].x += 0.001f;
    assert(update(sampler, npcs, 1.010).probes == 0); // Floating point noise.
    fake.result = [](uint64_t, const Vec3&) { return CoverResult::Unknown; };
    npcs[0].bones[BONE_HEAD].x += 0.02f;
    assert(update(sampler, npcs, 1.020).probes == 1);
    assert(npcs[0].cover_clear_mask == 0);
    fake.result = {};
    fake.head.x += 0.02f;
    assert(update(sampler, npcs, 1.030).probes == 1);
    assert(fake.calls.back().from.x == fake.head.x);
    fake.result = [](uint64_t, const Vec3&) { return CoverResult::Unknown; };
    ++fake.ref_generation;
    assert(update(sampler, npcs, 1.040).probes == 1);
    assert(npcs[0].cover_clear_mask == 0);
    fake.head_valid = false;
    assert(update(sampler, npcs, 1.050).probes == 0);
    assert(npcs[0].cover_tested_mask == 0);
    fake.head_valid = true; fake.ref_valid = false;
    assert(update(sampler, npcs, 1.060).probes == 0);
    assert(npcs[0].cover_clear_mask == 0);
}

void test_filter_and_field_of_view() {
    fake = {};
    CoverSampler sampler(hooks());
    auto teammate = npc(1); teammate.targetable = false;
    auto no_pose = npc(2); no_pose.bone_valid_mask = 0;
    auto outside = npc(3); outside.bones[0].x = 100;
    std::vector<NpcRenderEntry> npcs{teammate, no_pose, outside, npc(4)};
    assert(update(sampler, npcs).probes == 1);
    assert(fake.calls[0].ped == npcs[3].ptr);
    assert(!npcs[0].cover_clear_mask && !npcs[1].cover_clear_mask && !npcs[2].cover_clear_mask);
    CoverSamplingSettings settings{};
    settings.cops_only = true;
    assert(update(sampler, npcs, 1.010, 0, BONETAG_HEAD, settings).probes == 0);
    assert(npcs[3].cover_clear_mask == 0 && npcs[3].targetable);
    settings.cops_only = false; settings.selection_mode = 1;
    assert(update(sampler, npcs, 1.020, 0, BONETAG_HEAD, settings).probes == 1);
    assert(npcs[2].cover_clear_mask == 1);
    settings.enabled = false;
    assert(update(sampler, npcs, 1.030, 0, BONETAG_HEAD, settings).probes == 0);
    for (const auto& n : npcs) assert(!n.cover_tested_mask && !n.cover_clear_mask);
}

void test_native_viewport_size() {
    fake = {};
    CoverSampler sampler(hooks());
    auto cam = camera();
    cam.has_viewport_cols = true; cam.has_cam_plane = false;
    cam.render_w = 960; // Old gameplay globals disagree with the active viewport.
    cam.inv_vp_w = 1.f / 1920.f; cam.inv_vp_h = 1.f / 1080.f;
    cam.vp_cols[0][0] = 1000.f; cam.vp_cols[1][0] = 960.f;
    cam.vp_cols[2][1] = -1000.f; cam.vp_cols[1][1] = 540.f;
    cam.vp_cols[1][3] = 1.f;
    std::vector<NpcRenderEntry> npcs{npc()};
    npcs[0].bones[0].x = 2.5f; // 250 native pixels, outside the 240 pixel circle.
    assert(update(sampler, npcs, 1.0, 0, BONETAG_HEAD, {}, cam).probes == 0);
    npcs[0].bones[0].x = 2.f;
    assert(update(sampler, npcs, 1.010, 0, BONETAG_HEAD, {}, cam).probes == 1);
}

void test_budget_and_fairness() {
    fake = {};
    fake.result = [](uint64_t, const Vec3&) { return CoverResult::Blocked; };
    CoverSampler sampler(hooks());
    std::vector<NpcRenderEntry> npcs;
    for (uint32_t i = 1; i <= 12; ++i) npcs.push_back(npc(i, (1U << HUMAN_BONE_COUNT) - 1));
    assert(update(sampler, npcs).probes == CoverSampler::kMaxProbes);
    assert(fake.calls.size() == 8);
    for (size_t i = 0; i < 8; ++i) assert(fake.calls[i].ped == npcs[i].ptr);
    fake.calls.clear();
    assert(update(sampler, npcs, 1.016).probes == 8);
    // Previously untested candidates get a turn before blocked-near fallbacks.
    for (size_t i = 0; i < 4; ++i) assert(fake.calls[i].ped == npcs[i + 8].ptr);

    fake = {}; fake.ray_cost = 0.00045;
    CoverSampler slow(hooks());
    assert(update(slow, npcs).probes == 2);
    assert(fake.calls.size() == 2); // The second synchronous call crosses 0.8 ms.
    fake = {}; fake.ray_cost = 0.002;
    CoverSampler very_slow(hooks());
    assert(update(very_slow, npcs).probes == 1);
    assert(fake.calls.size() == 1);
}

void test_locked_recheck_and_preference_recovery() {
    fake = {};
    bool head_exposed = false;
    fake.result = [&](uint64_t, const Vec3& to) {
        return to.z == 0.f && !head_exposed ? CoverResult::Blocked : CoverResult::Clear;
    };
    CoverSampler sampler(hooks());
    std::vector<NpcRenderEntry> npcs{npc(1, (1U << BONE_HEAD) | (1U << BONE_SPINE3))};
    assert(update(sampler, npcs).probes == 2);
    assert(npcs[0].cover_clear_mask == (1U << BONE_SPINE3));
    fake.calls.clear();
    assert(update(sampler, npcs, 1.016, npcs[0].ptr, BONETAG_SPINE3).probes == 1);
    assert(fake.calls[0].to.z == npcs[0].bones[BONE_SPINE3].z);
    head_exposed = true;
    fake.calls.clear();
    assert(update(sampler, npcs, 1.121, npcs[0].ptr, BONETAG_SPINE3).probes == 2);
    assert(fake.calls[0].to.z == npcs[0].bones[BONE_SPINE3].z);
    assert(fake.calls[1].to.z == npcs[0].bones[BONE_HEAD].z);
    assert(npcs[0].cover_clear_mask == ((1U << BONE_HEAD) | (1U << BONE_SPINE3)));

    // An Unknown forced result removes that bone's previous clear immediately.
    fake.result = [](uint64_t, const Vec3&) { return CoverResult::Unknown; };
    update(sampler, npcs, 1.122, npcs[0].ptr, BONETAG_HEAD);
    assert((npcs[0].cover_clear_mask & (1U << BONE_HEAD)) == 0);
    assert((npcs[0].cover_clear_mask & (1U << BONE_SPINE3)) != 0);
}

void test_locked_priority_and_exhausted_budget() {
    fake = {};
    CoverSampler sampler(hooks());
    std::vector<NpcRenderEntry> npcs;
    for (uint32_t i = 1; i <= 12; ++i) npcs.push_back(npc(i));
    assert(update(sampler, npcs, 1.0, npcs.back().ptr).probes == 8);
    assert(fake.calls.front().ped == npcs.back().ptr);
    assert(npcs.back().cover_clear_mask == 1);
    fake.calls.clear(); fake.head_cost = 0.001;
    assert(update(sampler, npcs, 1.016, npcs.back().ptr).probes == 0);
    assert(fake.calls.empty());
    assert(npcs.back().cover_clear_mask == 0); // No stale admission when forced recheck cannot run.
}

void test_blocked_cursor_and_preferences() {
    fake = {};
    fake.result = [](uint64_t, const Vec3&) { return CoverResult::Blocked; };
    CoverSampler sampler(hooks());
    std::vector<NpcRenderEntry> npcs{npc(1, (1U << HUMAN_BONE_COUNT) - 1)};
    assert(update(sampler, npcs).probes == 8);
    fake.calls.clear(); fake.head.x += 0.02f;
    assert(update(sampler, npcs, 1.016).probes == 8);
    assert(fake.calls.front().to.z == npcs[0].bones[8].z);
    assert(npcs[0].cover_clear_mask == 0);

    for (int choice = 0; choice <= 4; ++choice) {
        fake = {};
        CoverSampler preferred_sampler(hooks());
        npcs = {npc(1, (1U << BONE_HEAD) | (1U << BONE_NECK) | (1U << BONE_SPINE3) | (1U << BONE_PELVIS))};
        npcs[0].bones[BONE_HEAD].x = 1;
        npcs[0].bones[BONE_SPINE3].x = 2;
        npcs[0].bones[BONE_PELVIS].x = 3;
        CoverSamplingSettings settings{}; settings.preferred_bone = choice;
        assert(update(preferred_sampler, npcs, 1.0, 0, BONETAG_HEAD, settings).probes == 1);
        const uint8_t expected[] = {BONE_HEAD, BONE_NECK, BONE_NECK, BONE_SPINE3, BONE_PELVIS};
        assert(fake.calls[0].to.z == npcs[0].bones[expected[choice]].z);
    }
}

void test_full_skeleton_colors_and_partial_cover() {
    fake = {};
    CoverSamplingSettings settings{};
    settings.colorize = true;
    CoverSampler sampler(hooks());
    const uint32_t all = (1U << HUMAN_BONE_COUNT) - 1;
    std::vector<NpcRenderEntry> npcs{npc(1, all)};
    auto stats = update(sampler, npcs, 1.0, npcs[0].ptr, BONETAG_HEAD, settings);
    assert(stats.tracking_probes == 1 && stats.color_probes == HUMAN_BONE_COUNT - 1);
    assert(stats.probes == HUMAN_BONE_COUNT && npcs[0].cover_clear_mask == all);
    assert(npcs[0].cover_tested_mask == all); // Finding the head does not stop body coloring.
    assert(fake.calls.front().to.z == npcs[0].bones[BONE_HEAD].z);

    fake.result = [&](uint64_t, const Vec3& to) {
        return to.z == npcs[0].bones[BONE_SPINE3].z ? CoverResult::Blocked : CoverResult::Clear;
    };
    stats = update(sampler, npcs, 1.121, npcs[0].ptr, BONETAG_HEAD, settings);
    assert(stats.probes == HUMAN_BONE_COUNT);
    assert(npcs[0].cover_tested_mask == all);
    assert(npcs[0].cover_clear_mask == (all & ~(1U << BONE_SPINE3)));
    fake.result = [](uint64_t, const Vec3&) { return CoverResult::Unknown; };
    stats = update(sampler, npcs, 1.242, npcs[0].ptr, BONETAG_HEAD, settings);
    assert(stats.probes == HUMAN_BONE_COUNT);
    assert(!npcs[0].cover_tested_mask && !npcs[0].cover_clear_mask);
}

void test_color_only_candidates_and_missing_skeletons() {
    fake = {};
    CoverSamplingSettings settings{};
    settings.colorize = true;
    CoverSampler sampler(hooks());
    const uint32_t all = (1U << HUMAN_BONE_COUNT) - 1;
    auto outside_fov = npc(1, all);
    for (auto& p : outside_fov.bones) p.x = 5.f; // Visible, 270 pixels from center.
    auto teammate = npc(2, all); teammate.targetable = false;
    auto missing_skeleton = npc(3, all); missing_skeleton.has_skeleton = false;
    auto outside_screen = npc(4, all);
    for (auto& p : outside_screen.bones) p.x = 100.f;
    std::vector<NpcRenderEntry> npcs{outside_fov, teammate, missing_skeleton, outside_screen};
    auto stats = update(sampler, npcs, 1.0, teammate.ptr, BONETAG_HEAD, settings);
    assert(stats.tracking_probes == 0 && stats.color_probes == HUMAN_BONE_COUNT * 2);
    assert(npcs[0].cover_clear_mask == all && npcs[0].targetable);
    assert(npcs[1].cover_clear_mask == all && !npcs[1].targetable);
    assert(!npcs[2].cover_tested_mask && !npcs[3].cover_tested_mask);
    for (const auto& call : fake.calls)
        assert(call.ped != missing_skeleton.ptr && call.ped != outside_screen.ptr);

    // An accidentally retained friend lock must not jump ahead of a real
    // candidate; a one-query budget is wholly spent on the selectable target.
    fake = {}; fake.ray_cost = 0.001;
    CoverSampler priority(hooks());
    auto target = npc(5, all);
    npcs = {teammate, target};
    stats = update(priority, npcs, 2.0, teammate.ptr, BONETAG_HEAD, settings);
    assert(stats.probes == 1 && stats.tracking_probes == 1 && !stats.color_probes);
    assert(fake.calls.front().ped == target.ptr);
    assert(!npcs[0].cover_clear_mask && !npcs[0].targetable);
}

void test_color_budget_and_fairness() {
    fake = {};
    CoverSamplingSettings settings{};
    settings.colorize = true;
    CoverSampler sampler(hooks());
    const uint32_t all = (1U << HUMAN_BONE_COUNT) - 1;
    std::vector<NpcRenderEntry> npcs;
    for (uint32_t i = 1; i <= 12; ++i) npcs.push_back(npc(i, all));
    auto stats = update(sampler, npcs, 1.0, 0, BONETAG_HEAD, settings);
    assert(stats.tracking_probes == CoverSampler::kMaxProbes);
    assert(stats.probes == CoverSampler::kMaxColorProbes);
    assert(stats.color_probes == stats.probes - stats.tracking_probes);
    for (size_t i = 0; i < CoverSampler::kMaxProbes; ++i)
        assert(fake.calls[i].ped == npcs[i].ptr);
    for (const auto& n : npcs) assert(n.cover_clear_mask != 0);

    fake = {}; fake.ray_cost = 0.00045;
    CoverSampler slow(hooks());
    npcs = {npc(1, all)};
    stats = update(slow, npcs, 1.0, npcs[0].ptr, BONETAG_HEAD, settings);
    assert(stats.probes == 2 && stats.tracking_probes == 1 && stats.color_probes == 1);
    assert(fake.calls.size() == 2); // Both phases share one budget, not 0.8 ms each.

    fake = {};
    CoverSampler fair(hooks());
    npcs.clear();
    for (uint32_t i = 1; i <= 20; ++i) {
        auto n = npc(i, all);
        for (auto& p : n.bones) p.x = 5.f; // All candidates are color-only.
        npcs.push_back(n);
    }
    stats = update(fair, npcs, 1.0, 0, BONETAG_HEAD, settings);
    assert(!stats.tracking_probes && stats.color_probes == CoverSampler::kMaxColorProbes);
    fake.calls.clear();
    for (auto& n : npcs) for (auto& p : n.bones) p.x += 0.02f;
    stats = update(fair, npcs, 1.016, 0, BONETAG_HEAD, settings);
    assert(stats.probes == CoverSampler::kMaxColorProbes);
    assert(fake.calls.front().ped == npcs[4].ptr); // First four had the extra prior turn.
    for (const auto& n : npcs) assert(n.cover_clear_mask != 0);
}
} // namespace

void test_color_continuity() {
    CoverColorState colors;
    constexpr uint32_t head = 1U << BONE_HEAD;
    colors.observe(BONE_HEAD, CoverResult::Clear, 10.0);
    assert(colors.advance(head, 10.0)[BONE_HEAD] == 1.f);
    // Several budget-limited frames without a new ray must not flip green/gray.
    for (int frame = 1; frame <= 9; ++frame)
        assert(colors.advance(head, 10.0 + frame / 30.0)[BONE_HEAD] == 1.f);
    // A genuine blocked result changes the color with a short bounded fade.
    colors.observe(BONE_HEAD, CoverResult::Blocked, 10.31);
    const float fading = colors.advance(head, 10.32)[BONE_HEAD];
    assert(fading > 0.f && fading < 1.f);
    assert(colors.advance(head, 10.41)[BONE_HEAD] == 0.f);
    colors.observe(BONE_HEAD, CoverResult::Clear, 10.5);
    assert(colors.advance(head, 10.5)[BONE_HEAD] == 1.f);
    // No new observations may keep a green joint indefinitely.
    assert(colors.advance(head, 11.0)[BONE_HEAD] == 0.f);
    colors.observe(BONE_HEAD, CoverResult::Clear, 11.1);
    assert(colors.advance(head, 11.1)[BONE_HEAD] == 1.f);
    assert(colors.advance(0, 11.11)[BONE_HEAD] == 0.f);
    assert(colors.advance(head, 11.2)[BONE_HEAD] == 0.f);
    // An actual Unknown result is different from not scheduling a query.
    colors.observe(BONE_HEAD, CoverResult::Clear, 11.3);
    colors.advance(head, 11.3);
    colors.observe(BONE_HEAD, CoverResult::Unknown, 11.31);
    assert(colors.advance(head, 11.4)[BONE_HEAD] == 0.f);

    // Exercise the actual sampler: movement invalidates firing admission,
    // while a single-ray budget must not erase another joint's display color.
    fake = {};
    fake.ray_cost = 0.0009;
    CoverSampler sampler(hooks());
    CoverSamplingSettings settings{};
    settings.colorize = true;
    std::vector<NpcRenderEntry> npcs{npc(1), npc(2), npc(3)};
    for (auto& n : npcs) n.targetable = false;
    update(sampler, npcs, 20.0, 0, BONETAG_HEAD, settings);
    assert(npcs[0].cover_color_strength[BONE_HEAD] == 1.f);
    fake.head.x += 0.2f;
    update(sampler, npcs, 20.033, 0, BONETAG_HEAD, settings);
    assert(npcs[0].cover_clear_mask == 0);
    assert(npcs[0].cover_color_strength[BONE_HEAD] == 1.f);
    ++npcs[0].entity_handle;
    fake.result = [](uint64_t, const Vec3&) { return CoverResult::Unknown; };
    update(sampler, npcs, 20.066, 0, BONETAG_HEAD, settings);
    assert(npcs[0].cover_color_strength[BONE_HEAD] == 0.f);
}

int main() {
    test_color_continuity();
    test_cache_and_unknown();
    test_movement_and_identity();
    test_filter_and_field_of_view();
    test_native_viewport_size();
    test_budget_and_fairness();
    test_locked_recheck_and_preference_recovery();
    test_locked_priority_and_exhausted_budget();
    test_blocked_cursor_and_preferences();
    test_full_skeleton_colors_and_partial_cover();
    test_color_only_candidates_and_missing_skeletons();
    test_color_budget_and_fairness();
    std::cout << "Cover budget, fairness, fresh cache, identity, teammate, preference and per-bone color checks passed.\n";
}
