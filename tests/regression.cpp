#include "gta6_mem.hpp"
#include <cassert>
#include <cstdlib>
#include <limits>
#include <iostream>

template<class T, size_t N>
void put(std::array<uint8_t, N>& data, size_t at, const T& value) {
    assert(at + sizeof(value) <= N);
    std::memcpy(data.data() + at, &value, sizeof(value));
}

void check_target(const gta6::TargetFacts& facts, bool expected, const char* scenario) {
    if (gta6::target_is_eligible(facts) != expected) {
        std::cerr << "Target protection failed: " << scenario << '\n';
        std::abort();
    }
}

void test_target_protection() {
    // An ordinary non-teammate need not have an AI target or be attacking us.
    // Hashes identify factions; they are not numeric hostility attitudes.
    gta6::TargetFacts ordinary{};
    ordinary.known = true;
    ordinary.relationship_hash = 0x11111111U;
    ordinary.player_relationship_hash = 0x22222222U;
    ordinary.damage_query_known = true;
    check_target(ordinary, true, "non-teammate who has not attacked the player");
    assert(!gta6::same_nonzero_relationship(0, 0));

    // Identity wins even when damage rules explicitly allow the player to hurt
    // the friend. AI retaliation cannot override these checks: it is not an
    // input to eligibility.
    struct ProtectedIdentity {
        bool gta6::TargetFacts::* flag;
        const char* scenario;
    };
    for (const auto& identity : {
        ProtectedIdentity{&gta6::TargetFacts::self, "local player"},
        ProtectedIdentity{&gta6::TargetFacts::player_controlled, "another player-controlled ped"},
        ProtectedIdentity{&gta6::TargetFacts::story_partner, "other story protagonist"},
        ProtectedIdentity{&gta6::TargetFacts::same_group, "mission squad member"},
        ProtectedIdentity{&gta6::TargetFacts::same_relationship_group, "same-side partner"}
    }) {
        auto friend_facts = ordinary;
        friend_facts.*(identity.flag) = true;
        friend_facts.damage_group_mode = 2;
        friend_facts.damage_group_hash = ordinary.player_relationship_hash;
        check_target(friend_facts, false, identity.scenario);
    }

    auto candidate = ordinary;
    candidate.relationship_hash = candidate.player_relationship_hash;
    check_target(candidate, false, "equal nonzero hashes protect a teammate without a cached flag");
    candidate = ordinary;
    candidate.relationship_hash = 0;
    check_target(candidate, false, "target relationship hash unavailable");
    candidate = ordinary;
    candidate.player_relationship_hash = 0;
    check_target(candidate, false, "player relationship hash unavailable");
    candidate.relationship_hash = 0;
    check_target(candidate, false, "two zero hashes are unknown, not proof of a shared faction");

    candidate = ordinary;
    candidate.known = false;
    check_target(candidate, false, "incomplete query with stale allowed fields");
    check_target({}, false, "new or recycled entity without query evidence");
    candidate = ordinary;
    candidate.damage_query_known = false;
    check_target(candidate, false, "damage component query failed");
    candidate = ordinary;
    candidate.damage_flags = 0x10;
    check_target(candidate, false, "global invulnerability veto");

    candidate = ordinary;
    candidate.damage_group_mode = 1;
    candidate.damage_group_hash = ordinary.player_relationship_hash;
    check_target(candidate, false, "script denies damage from the player's group");
    candidate.damage_group_hash = 0x33333333U;
    check_target(candidate, true, "script denies another group's damage");
    candidate.damage_group_mode = 2;
    check_target(candidate, false, "script only allows damage from another group");
    candidate.damage_group_hash = ordinary.player_relationship_hash;
    check_target(candidate, true, "script explicitly allows the player's group");
    candidate.damage_flags = 0x10;
    check_target(candidate, false, "global veto wins over an allowing group rule");
    candidate = ordinary;
    candidate.damage_group_mode = 3;
    check_target(candidate, false, "unknown damage restriction mode");
    candidate.damage_group_mode = 1;
    check_target(candidate, false, "missing denied-group hash");
    candidate.damage_group_mode = 2;
    check_target(candidate, false, "missing allowed-group hash");

    // Read the actual verified component layout, including both flag banks.
    std::array<uint8_t, 0x24> damage{};
    candidate = ordinary;
    put(damage, 0x18, uint32_t{1});
    put(damage, 0x1C, ordinary.player_relationship_hash);
    assert(gta6::seh_read_target_damage(reinterpret_cast<uint64_t>(damage.data()), candidate));
    check_target(candidate, false, "component layout reads denied-player rule");
    put(damage, 0x18, uint32_t{2});
    assert(gta6::seh_read_target_damage(reinterpret_cast<uint64_t>(damage.data()), candidate));
    check_target(candidate, true, "component layout reads allowed-player rule");
    put(damage, 0x14, uint32_t{0x10});
    assert(gta6::seh_read_target_damage(reinterpret_cast<uint64_t>(damage.data()), candidate));
    check_target(candidate, false, "runtime flag bank blocks damage");
    put(damage, 0x14, uint32_t{0});
    put(damage, 0x10, uint32_t{0x10});
    assert(gta6::seh_read_target_damage(reinterpret_cast<uint64_t>(damage.data()), candidate));
    check_target(candidate, false, "script flag bank blocks damage");
    assert(gta6::seh_read_target_damage(0, candidate));
    check_target(candidate, true, "absent optional damage component uses native allowed default");
    assert(!gta6::seh_read_target_damage(1, candidate));
    check_target(candidate, false, "invalid non-null component closes eligibility");
    put(damage, 0x10, uint32_t{0});
    put(damage, 0x18, uint32_t{3});
    assert(!gta6::seh_read_target_damage(reinterpret_cast<uint64_t>(damage.data()), candidate));
    check_target(candidate, false, "component with unknown mode closes eligibility");

    // A failed fresh query must erase a previous eligible result, rather than
    // letting the caller reuse its last successful opponent facts.
    gta6::TargetFilterContext unavailable{};
    candidate = ordinary;
    if (gta6::seh_query_target_facts(unavailable, 0, candidate)) std::abort();
    check_target(candidate, false, "lost context clears a formerly eligible target");
    unavailable.valid = true;
    unavailable.relationship_hash = ordinary.player_relationship_hash;
    assert(!gta6::seh_make_target_context(0, 0, unavailable));
    assert(!unavailable.valid && unavailable.relationship_hash == 0);
}

static void test_transient_bone_lookup() {
    gta6::SkeletonView view{};
    view.object = 1; view.definition = 2; view.bone_count = 900;
    gta6::SkeletonBoneCache cache{};
    bool head_ready = false;
    int calls = 0;
    const auto resolve = [&](uint32_t tag, int32_t* index) {
        ++calls;
        if (tag == gta6::kHumanBoneTags[gta6::BONE_HEAD] && !head_ready) return false;
        *index = tag == gta6::kHumanBoneTags[gta6::BONE_HEAD] ? 10 : 20;
        return true;
    };
    gta6::refresh_skeleton_indices(cache, view, 7, 10000, resolve);
    assert(cache.indices[gta6::BONE_HEAD] == -1);
    assert(calls == gta6::HUMAN_BONE_COUNT);
    head_ready = true;
    calls = 0;
    // The next 30 Hz sample must recover, without waiting for the 1-second TTL.
    gta6::refresh_skeleton_indices(cache, view, 7, 10033, resolve);
    assert(cache.indices[gta6::BONE_HEAD] == 10 && calls == 1);
    calls = 0;
    gta6::refresh_skeleton_indices(cache, view, 7, 10066, resolve);
    assert(calls == 0);
    // Recycling an entity or replacing its outfit invalidates successful indices.
    head_ready = false;
    gta6::refresh_skeleton_indices(cache, view, 8, 10099, resolve);
    assert(cache.indices[gta6::BONE_HEAD] == -1 && calls == gta6::HUMAN_BONE_COUNT);
    calls = 0;
    ++view.definition;
    gta6::refresh_skeleton_indices(cache, view, 8, 10132, resolve);
    assert(calls == gta6::HUMAN_BONE_COUNT);
}

int main() {
    test_transient_bone_lookup();
    test_target_protection();
    // A real MetaPed-sized fixture, including a high-index clothing attachment.
    std::array<uint8_t, 0x1E0> object{};
    std::vector<uint8_t> pose((2 * 600 + 1) * 48 + 900 * 2);
    put(object, 0, reinterpret_cast<uint64_t>(pose.data()));
    put(object, 0x1D0, uint32_t{200});
    put(object, 0x1D4, uint32_t{900});
    put(object, 0x1D8, int32_t{600});
    gta6::SkeletonView view{};
    assert(gta6::seh_read_skeleton_view(reinterpret_cast<uint64_t>(object.data()), view));
    assert(view.bone_count == 900);
    assert(gta6::seh_bone_has_pose(view, 899));
    assert(!gta6::seh_bone_has_pose(view, 900));
    assert(!gta6::seh_bone_has_pose(view, -1));
    int16_t missing = -1;
    std::memcpy(pose.data() + (2 * 600 + 1) * 48 + 899 * 2, &missing, 2);
    assert(gta6::seh_bone_has_pose(view, 899)); // native computes this bone on demand
    missing = -2;
    std::memcpy(pose.data() + (2 * 600 + 1) * 48 + 899 * 2, &missing, 2);
    assert(!gta6::seh_bone_has_pose(view, 899));
    put(object, 0x1D4, uint32_t{4097});
    assert(!gta6::seh_read_skeleton_view(reinterpret_cast<uint64_t>(object.data()), view));
    assert(!gta6::seh_read_skeleton_view(0, view));

    gta6::CameraData cam{};
    cam.valid = cam.has_cam_plane = true;
    cam.fwd = {0, 1, 0}; cam.right = {1, 0, 0}; cam.up = {0, 0, 1};
    cam.tan_half_fov = 1; cam.aspect = 2;
    float x = 0, y = 0;
    assert(gta6::GameEngine::project(cam, {0, 10, 0}, 2000, 1000, x, y));
    assert(x == 1000 && y == 500);
    assert(!gta6::GameEngine::project(cam, {0, -1, 0}, 2000, 1000, x, y));
    assert(!gta6::GameEngine::project(cam, {std::numeric_limits<float>::quiet_NaN(), 1, 0}, 2000, 1000, x, y));
    assert(!gta6::GameEngine::project(cam, {0, 10, 0}, 0, 1000, x, y));
    // A newly discovered or recycled entity is never an eligible target by default.
    assert(!gta6::NpcRenderEntry{}.targetable);
    assert(!gta6::NpcRenderEntry{}.bone_ok(gta6::BONE_HEAD));
    std::array<uint8_t, 0x730> viewport{};
    float identity[4][4]{};
    for (int i=0; i<4; ++i) identity[i][i] = 1.f;
    for (size_t at : {size_t{0}, size_t{0x40}, size_t{0x80}, size_t{0x200}})
        std::memcpy(viewport.data()+at, identity, sizeof(identity));
    put(viewport, 0xA0, 0.125f); // temporal jitter in an otherwise identity matrix
    put(viewport, 0xA4, -0.25f);
    viewport[0x714] = 1;
    float cols[4][4]{};
    assert(gta6::build_viewport_cols_copy(viewport.data(), cols));
    assert(cols[2][0] == 0.f && cols[2][1] == 0.f && cols[3][3] == 1.f);
    put(viewport, 0x30, 10.f); // a new camera transform must affect the next projection
    assert(gta6::build_viewport_cols_copy(viewport.data(), cols));
    assert(cols[3][0] == 10.f);
    std::cout << "Skeleton bounds, pose validity, projection, teammate protection and fail-closed defaults passed.\n";
}
