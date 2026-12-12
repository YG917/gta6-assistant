// GTA 6 Pure In-Process D3D12 SwapChain Renderer, 17-Bone Skeleton ESP & Bone-Point Trajectory Tracker (LarpCity v1.0.2.1)
// Credits & Attribution:
// - Game RVA/struct research adapted from "worldsmith by worldsmithh" (GPL-3.0-or-later)
//   and ACDevkit/Kerosene (MIT).
// - UI & DirectX 12 DrawList powered by Dear ImGui v1.91.8 by Omar Cornut (MIT).

#include "assistant_core.hpp"
#include "cover_sampler.hpp"

#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "imgui/imgui_impl_dx12.h"
#include "imgui/imgui_impl_win32.h"

#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <sstream>
#include <stdexcept>
#include <thread>

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace gta6_mod {
void NotifyAssistantStarted() noexcept;
namespace {

// --- Recursive Mutex prevents Win32 synchronous WndProc re-entry deadlocks (e.g. ReleaseCapture -> WM_CAPTURECHANGED) ---
std::recursive_mutex g_imgui_mtx;
std::atomic<bool>    g_imgui_ready{ false };
std::atomic<bool>    g_imgui_want_kbd{ false };
std::atomic<bool>    g_dx12_hook_ready{ false };
std::atomic<bool>    g_menu_open{ false };
std::atomic<uint32_t> g_pending_hotkeys{ 0 };

std::atomic<HWND> g_game_hwnd{ nullptr };
HWND    g_subclassed_hwnd = nullptr;
std::atomic<WNDPROC> g_orig_game_wndproc{ nullptr };
constexpr UINT kMsgSyncMenuState = WM_APP + 0x5E;
float   g_dpi_scale = 1.0f;

// --- DirectX 12 Native SwapChain Renderer State ---
constexpr UINT kMaxSwapBuffers = 8;

struct Dx12FrameContext {
    ID3D12CommandAllocator* cmd_alloc = nullptr;
    ID3D12Resource*         back_buffer = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv_handle{};
    UINT64                  fence_value = 0;
};

IDXGISwapChain*             g_bound_swapchain = nullptr;
ID3D12Device*               g_d3d12_device = nullptr;
ID3D12CommandQueue*         g_d3d12_queue = nullptr;
ID3D12DescriptorHeap*       g_rtv_heap = nullptr;
ID3D12DescriptorHeap*       g_srv_heap = nullptr;
ID3D12GraphicsCommandList*  g_cmd_list = nullptr;
ID3D12Fence*                g_fence = nullptr;
HANDLE                      g_fence_event = nullptr;
UINT64                      g_fence_counter = 0;
UINT                        g_num_backbuffers = 0;
DXGI_FORMAT                 g_rtv_format = DXGI_FORMAT_UNKNOWN;
Dx12FrameContext            g_frames[kMaxSwapBuffers]{};
UINT64                      g_imgui_frame_fences[kMaxSwapBuffers]{};
uint64_t                    g_imgui_submission_index = 0;
bool                        g_gpu_submission_failed = false;

// Pending SwapChain captured from IDXGIFactory2::CreateSwapChainForHwnd / CreateSwapChain
std::mutex          g_sc_bind_mtx;
IDXGISwapChain*     g_captured_sc = nullptr;
ID3D12CommandQueue* g_captured_queue = nullptr;
HWND                g_captured_hwnd = nullptr;

// Slot mutexes protect vector storage as well as the sequence number.
// A sequence double-check alone cannot make concurrent vector copies legal C++.
struct SceneFrameData {
    double timestamp_sec = 0.0;
    double scan_ms = 0.0;
    float native_projection_error_px = 0.f;
    uint32_t native_projection_checks = 0, native_projection_rejected = 0;
    gta6::CoverSamplingStats cover{};
    gta6::WeaponAimRay weapon_ray{};
    uint64_t game_base = 0;
    uint64_t player_ped = 0;
    gta6::Vec3 player_pos{};
    gta6::CameraData cam{};
    std::vector<gta6::NpcRenderEntry> npcs;
    std::vector<gta6::VehicleRenderEntry> vehs;
};

struct SceneRingSlot {
    std::mutex mutex;
    uint64_t seq = 0;
    SceneFrameData data;
};

constexpr size_t kSceneRingSize = 8;
SceneRingSlot         g_scene_ring[kSceneRingSize];
std::atomic<uint64_t> g_latest_scene_seq{ 0 };
std::atomic<double>   g_last_gamethread_sec{ 0.0 };
std::atomic<double>   g_ema_game_dt{ 1.0 / 30.0 };
std::atomic<double>   g_ema_present_dt{ 1.0 / 90.0 };
std::mutex           g_scene_producer_mtx;
size_t               g_scene_npc_count = 0;
size_t               g_scene_skeleton_count = 0;
double               g_scene_age_ms = 0.0;
double               g_scene_scan_ms = 0.0;
bool                 g_scene_available = false;
std::atomic<uint64_t> g_render_attempts{0}, g_render_submitted{0}, g_render_busy{0}, g_scene_unavailable{0};
std::atomic<uint64_t> g_camera_capture_failures{0};
std::atomic<uint32_t> g_drawn_npcs{0};

// --- Configuration ---
struct AppConfig {
    std::atomic<bool> running{ true };
    bool show_menu = false;
    bool show_watermark = true;
    int nav_tab = 1;

    // Tab 0: Morality & Relationship
    bool lock_jason = false;
    float locked_jason_val = 4.0f;
    int locked_jason_cond = 0;

    bool lock_lucia = false;
    float locked_lucia_val = -16.0f;
    int locked_lucia_cond = 0;

    bool lock_rel_max = false;

    // Tab 1: Protagonist Fitness (力量训练 / 有氧运动 / 专注力 / 身体&营养) & Workout Cooldowns
    int fitness_char_sel = 0; // 0 = 当前操控角色, 1 = 杰森 (Jason), 2 = 露西娅 (Lucia)
    bool lock_no_workout_cooldown = false;
    int fit_slider[2][4]{ { 65, 60, 75, 55 }, { 65, 60, 75, 55 } };
    bool fit_slider_init[2]{ false, false };

    // Tab 2: Infinite Ammo & Bone-Point Silent Bullet Trajectory Redirect
    std::atomic<bool> inf_ammo{ false };
    bool magic_bullet_enabled = true;
    int target_select_mode = 0; // 0 = FOV Ring, 1 = 360 Nearest
    bool track_cops_only = false;
    bool track_cover = true;
    bool predict_motion = true;
    // 0 = SKEL_Head, 1 = Nearest Skeleton Joint to Crosshair, 2 = SKEL_Neck0, 3 = SKEL_Spine3, 4 = SKEL_Pelvis
    int aim_bone_choice = 0;
    float track_fov_px = 240.0f;
    bool draw_bullet_tracer = true;

    // Tab 2: DX12 Native SwapChain Frame-Synced Skeleton ESP
    bool esp_enabled = true;
    bool esp_skeleton = true;      // Full 17-joint 3D skeleton ("顺手画骨骼")
    bool esp_box = true;           // Skeleton-fitted tactical box
    int esp_box_style = 0;         // 0 = Tactical Corner Box, 1 = Rounded Full Box
    bool esp_fill_bg = false;      // Clean transparent interior so 3D skeleton stands out crisply
    bool esp_hp_bar = true;
    bool esp_head_ring = true;
    bool esp_snapline = true;
    bool esp_vehicles = false;
    bool humans_only = true;
    float esp_range = 160.0f;

    // Optional history interpolation. Present frequency does not identify DLSS-G latency.
    bool esp_auto_fg_sync = false;
    float esp_delay_offset_frames = 0.0f;

    // Tab 3: Survival, Wanted, Money
    std::atomic<bool> god_mode{ false };
    std::atomic<bool> never_wanted{ false };
    bool unlock_wallet_cap = false;
    char custom_bank_buf[32] = "2000000";

    // Tab 4: Bookmarks
    char bm_name_buf[64] = "我的收藏坐标";
    int selected_bm = 0;
};

AppConfig        g_cfg;
gta6::GameEngine g_mem_bg;
gta6::GameEngine g_mem_gt;       // Exclusive to GameThread frame callback

// Non-atomic ImGui settings belong to the render thread. Publish a small value
// snapshot for the worker and game callback instead of racing on AppConfig.
struct RuntimeSettings {
    bool esp_enabled = true;
    bool tracking_enabled = true;
    gta6::CoverSamplingSettings cover{};
    bool include_vehicles = false;
    bool humans_only = true;
    float range = 160.0f;
    bool lock_jason = false;
    float jason_value = 4.0f;
    int jason_condition = 0;
    bool lock_lucia = false;
    float lucia_value = -16.0f;
    int lucia_condition = 0;
    bool lock_relationship = false;
    bool lock_no_workout_cooldown = false;
};
std::mutex g_runtime_settings_mtx;
RuntimeSettings g_runtime_settings;

RuntimeSettings ReadRuntimeSettings() {
    std::lock_guard<std::mutex> lock(g_runtime_settings_mtx);
    return g_runtime_settings;
}

void PublishRuntimeSettings() {
    RuntimeSettings settings;
    settings.esp_enabled = g_cfg.esp_enabled;
    settings.tracking_enabled = g_cfg.magic_bullet_enabled;
    settings.cover.colorize = g_cfg.esp_enabled && g_cfg.esp_skeleton && g_cfg.track_cover;
    settings.cover.enabled = g_cfg.track_cover && (g_cfg.magic_bullet_enabled || settings.cover.colorize);
    settings.cover.cops_only = g_cfg.track_cops_only;
    settings.cover.selection_mode = g_cfg.target_select_mode;
    settings.cover.preferred_bone = g_cfg.aim_bone_choice;
    settings.cover.fov_px = g_cfg.track_fov_px;
    settings.include_vehicles = g_cfg.esp_enabled && g_cfg.esp_vehicles;
    settings.humans_only = g_cfg.humans_only;
    settings.range = g_cfg.esp_range;
    settings.lock_jason = g_cfg.lock_jason;
    settings.jason_value = g_cfg.locked_jason_val;
    settings.jason_condition = g_cfg.locked_jason_cond;
    settings.lock_lucia = g_cfg.lock_lucia;
    settings.lucia_value = g_cfg.locked_lucia_val;
    settings.lucia_condition = g_cfg.locked_lucia_cond;
    settings.lock_relationship = g_cfg.lock_rel_max;
    settings.lock_no_workout_cooldown = g_cfg.lock_no_workout_cooldown;
    std::lock_guard<std::mutex> lock(g_runtime_settings_mtx);
    g_runtime_settings = settings;
}

std::mutex              g_snap_mtx;
gta6::TelemetrySnapshot g_snap;

std::mutex g_action_mtx;
std::mutex g_worker_iteration_mtx;
std::vector<std::function<void(gta6::GameEngine&)>> g_pending_actions;

std::mutex g_gt_action_mtx;
std::atomic<bool> g_has_gt_actions{ false };
std::vector<std::function<void(gta6::GameEngine&)>> g_pending_gt_actions;

std::string g_toast_msg = "按 [Insert] 或 [F4] 打开菜单；状态栏显示骨骼读取结果与数据年龄";
float       g_toast_timer = 9.0f;

std::vector<gta6::Bookmark> g_bookmarks;
std::filesystem::path g_bookmarks_file;
std::string g_imgui_ini_file;
std::string g_font_file;
std::string g_symbol_font_file;
std::wstring g_diagnostics_file;

// Paths are initialized once before any game/render callback is installed.
// Larp supplies LARP_DATA_DIR after loading user.ps1; use its profile location.
void InitializeStoragePaths() {
    namespace fs = std::filesystem;
    wchar_t executable[32768]{};
    const DWORD size = GetModuleFileNameW(nullptr, executable, 32768);
    if (!size || size >= 32768) throw std::runtime_error("Cannot locate Larp executable");
    fs::path root = fs::path(executable).parent_path();
    if (root.filename() == L"bin") root = root.parent_path();
    wchar_t configured[32768]{};
    const DWORD count = GetEnvironmentVariableW(L"LARP_DATA_DIR", configured, 32768);
    if (count >= 32768) throw std::runtime_error("LARP_DATA_DIR is too long");
    fs::path data = count ? fs::path(configured) : root / L"data";
    if (data.is_relative()) data = root / data;
    fs::create_directories(data);
    fs::create_directories(root / L"logs");
    g_bookmarks_file = data / L"assistant-bookmarks.tsv";
    const auto ini = (data / L"assistant-imgui.ini").u8string();
    g_imgui_ini_file.assign(ini.begin(), ini.end());
    g_diagnostics_file = (root / L"logs" / L"assistant-diagnostics.log").wstring();
    wchar_t windows[32768]{};
    const UINT windows_size = GetWindowsDirectoryW(windows, 32768);
    if (windows_size && windows_size < 32768) {
        const fs::path font = fs::path(windows) / L"Fonts" / L"msyh.ttc";
        if (fs::exists(font)) {
            const auto utf8 = font.u8string();
            g_font_file.assign(utf8.begin(), utf8.end());
        }
        const fs::path symbol_font = fs::path(windows) / L"Fonts" / L"seguisym.ttf";
        if (fs::exists(symbol_font)) {
            const auto utf8 = symbol_font.u8string();
            g_symbol_font_file.assign(utf8.begin(), utf8.end());
        }
    }
}

void PushToast(const std::string& msg) {
    g_toast_msg = msg;
    g_toast_timer = 4.5f;
}

template <typename Fn>
void EnqueueAction(Fn&& fn) {
    std::lock_guard<std::mutex> lk(g_action_mtx);
    g_pending_actions.emplace_back(std::forward<Fn>(fn));
}

template <typename Fn>
void EnqueueGameThreadAction(Fn&& fn) {
    std::lock_guard<std::mutex> lk(g_gt_action_mtx);
    g_pending_gt_actions.emplace_back(std::forward<Fn>(fn));
    g_has_gt_actions.store(true, std::memory_order_release);
}

void DispatchFitnessCategoryWrite(uint32_t lead_hash, int cat_idx, int rank) {
    if (TrajectoryAndFrameSync::instance().frame_hook_active()) {
        EnqueueGameThreadAction([lead_hash, cat_idx, rank](gta6::GameEngine& m) {
            m.set_fitness_category_gt(lead_hash, cat_idx, rank);
        });
    } else {
        EnqueueAction([lead_hash, cat_idx, rank](gta6::GameEngine& m) {
            m.set_fitness_category_direct(lead_hash, cat_idx, rank);
        });
    }
}

void DispatchClearWanted() {
    if (TrajectoryAndFrameSync::instance().frame_hook_active()) {
        EnqueueGameThreadAction([](gta6::GameEngine& m) { m.clear_wanted_gt(); });
    } else {
        EnqueueAction([](gta6::GameEngine& m) { m.clear_wanted(); });
    }
}

void DispatchSetNeverWanted(bool enabled) {
    if (TrajectoryAndFrameSync::instance().frame_hook_active()) {
        EnqueueGameThreadAction([enabled](gta6::GameEngine& m) {
            m.set_never_wanted(enabled);
            if (enabled) m.clear_wanted_gt();
        });
    } else {
        EnqueueAction([enabled](gta6::GameEngine& m) { m.set_never_wanted(enabled); });
    }
}

void ApplyPendingHotkeys() {
    const uint32_t keys = g_pending_hotkeys.exchange(0, std::memory_order_acq_rel);
    if (keys & 1U) {
        g_cfg.show_menu = !g_cfg.show_menu;
        g_menu_open.store(g_cfg.show_menu, std::memory_order_release);
        if (g_game_hwnd) PostMessageW(g_game_hwnd, kMsgSyncMenuState, g_cfg.show_menu ? 1 : 0, 0);
    }
    if (keys & (1U << 1)) {
        bool enabled = !g_cfg.inf_ammo.load();
        g_cfg.inf_ammo.store(enabled);
        EnqueueAction([enabled](gta6::GameEngine& m) { m.set_infinite_ammo(enabled); });
        PushToast(enabled ? "快捷键: 已开启无限弹药" : "快捷键: 已关闭无限弹药");
    }
    if (keys & (1U << 2)) {
        g_cfg.esp_enabled = !g_cfg.esp_enabled;
        PushToast(g_cfg.esp_enabled ? "快捷键: 已开启骨骼绘制" : "快捷键: 已关闭骨骼绘制");
    }
    if (keys & (1U << 3)) {
        g_cfg.magic_bullet_enabled = !g_cfg.magic_bullet_enabled;
        TrajectoryAndFrameSync::instance().set_redirect_enabled(g_cfg.magic_bullet_enabled);
        PushToast(g_cfg.magic_bullet_enabled ? "快捷键: 已开启骨骼追踪" : "快捷键: 已关闭骨骼追踪");
    }
    if (keys & (1U << 4)) {
        bool enabled = !g_cfg.god_mode.load();
        g_cfg.god_mode.store(enabled);
        EnqueueAction([enabled](gta6::GameEngine& m) { m.set_god_mode(enabled); });
        PushToast(enabled ? "快捷键: 已开启角色无敌" : "快捷键: 已关闭角色无敌");
    }
    if (keys & (1U << 5)) {
        bool enabled = !g_cfg.never_wanted.load();
        g_cfg.never_wanted.store(enabled);
        DispatchSetNeverWanted(enabled);
        PushToast(enabled ? "快捷键: 已开启永不通缉（星级与热度搜捕全免疫）" : "快捷键: 已关闭永不通缉");
    }
    if (keys & (1U << 6)) {
        DispatchClearWanted();
        PushToast("快捷键: 已清除全部通缉星级、热度搜索区与外貌识别");
    }
    if (keys & (1U << 7)) {
        EnqueueAction([](gta6::GameEngine& m) {
            m.clear_workout_cooldowns(0, gta6::LEAD_JASON);
            m.clear_workout_cooldowns(1, gta6::LEAD_LUCIA);
        });
        PushToast("快捷键: 已立即解除双主角“锻炼结束 · 休息并恢复”冷却");
    }
    PublishRuntimeSettings();
}

void LoadBookmarks() {
    g_bookmarks.clear();
    std::ifstream f(g_bookmarks_file);
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        std::istringstream iss(line);
        std::string name;
        float x = 0.f, y = 0.f, z = 0.f;
        if (std::getline(iss, name, '\t') && (iss >> x >> y >> z)) {
            g_bookmarks.push_back({ name, x, y, z });
        }
    }
    if (g_bookmarks.empty()) {
        g_bookmarks.push_back({ "默认示例 (点击上方保存当前位置)", 0.f, 0.f, 72.f });
    }
}

void SaveBookmarks() {
    std::ofstream f(g_bookmarks_file, std::ios::trunc);
    for (const auto& b : g_bookmarks) {
        f << b.name << '\t' << b.x << '\t' << b.y << '\t' << b.z << '\n';
    }
}

DXGI_FORMAT NormalizeRtvFormat(DXGI_FORMAT fmt) noexcept {
    switch (fmt) {
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM;
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8A8_UNORM;
        default: return fmt;
    }
}

// --- GameThread Synchronous Frame Snapshot Producer (0x051F20F0) ---
void OnGameThreadFrameTick(uint64_t game_base) {
    if (!g_cfg.running.load(std::memory_order_relaxed)) return;
    if (g_has_gt_actions.load(std::memory_order_acquire)) {
        std::vector<std::function<void(gta6::GameEngine&)>> gt_jobs;
        {
            std::lock_guard<std::mutex> lk(g_gt_action_mtx);
            gt_jobs.swap(g_pending_gt_actions);
            g_has_gt_actions.store(false, std::memory_order_release);
        }
        if (!gt_jobs.empty()) {
            gta6::GameEngine gt_writer;
            gt_writer.bind_known_base(game_base, false);
            for (auto& job : gt_jobs) {
                job(gt_writer);
            }
        }
    }
    if (g_cfg.never_wanted.load(std::memory_order_relaxed)) {
        gta6::GameEngine gt_nw;
        gt_nw.bind_known_base(game_base, false);
        gt_nw.enforce_never_wanted_gt();
    }
    const RuntimeSettings settings = ReadRuntimeSettings();
    if (!settings.esp_enabled && !settings.tracking_enabled) return;
    std::unique_lock<std::mutex> producer_lock(g_scene_producer_mtx, std::try_to_lock);
    if (!producer_lock.owns_lock()) return;

    double now_s = TrajectoryAndFrameSync::now_seconds();
    double prev_s = g_last_gamethread_sec.exchange(now_s, std::memory_order_relaxed);
    if (prev_s > 0.0) {
        double dt = now_s - prev_s;
        if (dt >= 0.005 && dt <= 0.120) {
            double old_ema = g_ema_game_dt.load(std::memory_order_relaxed);
            g_ema_game_dt.store(old_ema * 0.85 + dt * 0.15, std::memory_order_relaxed);
        }
    }

    g_mem_gt.bind_known_base(game_base, true);
    gta6::CameraData cam = g_mem_gt.read_camera();
    if (!cam.valid) {
        g_camera_capture_failures.fetch_add(1, std::memory_order_relaxed);
        return;
    }

    static std::vector<gta6::NpcRenderEntry> tmp_npcs;
    static std::vector<gta6::VehicleRenderEntry> tmp_vehs;
    tmp_npcs.reserve(72);
    tmp_vehs.reserve(48);

    uint64_t player_ped = 0;
    gta6::Vec3 player_pos{};
    g_mem_gt.scan_scene_skeletons(
        settings.range,
        settings.include_vehicles,
        settings.humans_only,
        player_ped,
        player_pos,
        tmp_npcs,
        tmp_vehs
    );

    static gta6::CoverSampler cover_sampler;
    gta6::WeaponAimRay weapon_ray{};
    gta6::seh_query_current_weapon_ray(game_base, player_ped, weapon_ray);
    const auto current_target = TrajectoryAndFrameSync::instance().target_snapshot();
    const auto cover_stats = cover_sampler.update(game_base, player_ped, cam, tmp_npcs,
        settings.cover, now_s, current_target.active ? current_target.target_ped : 0,
        current_target.bone_tag, weapon_ray.physical_muzzle_valid ? &weapon_ray.physical_muzzle :
            (weapon_ray.valid ? &weapon_ray.origin : nullptr));

    // Compare a bounded set against GET_SCREEN_COORD's actual inner function.
    // Both paths run on this game thread before publication; this checks the
    // projection ABI/math without claiming correspondence to a displayed frame.
    float native_error_px = 0.f;
    uint32_t native_checks = 0, native_rejected = 0, probed = 0;
    for (const auto& npc : tmp_npcs) {
        if (!npc.bone_ok(gta6::BONE_HEAD)) continue;
        if (++probed > 12) break;
        float nx = 0.f, ny = 0.f, cx = 0.f, cy = 0.f;
        const auto& head = npc.bones[gta6::BONE_HEAD];
        if (!gta6::seh_project_current_native(game_base, head, nx, ny)) continue;
        ++native_checks;
        if (!gta6::GameEngine::project(cam, head, 1.f, 1.f, cx, cy)) {
            ++native_rejected;
            continue;
        }
        const float dx = (nx - cx) / cam.inv_vp_w;
        const float dy = (ny - cy) / cam.inv_vp_h;
        native_error_px = std::max(native_error_px, std::sqrt(dx * dx + dy * dy));
    }

    uint64_t next_seq = g_latest_scene_seq.load(std::memory_order_relaxed) + 1;
    SceneRingSlot& slot = g_scene_ring[next_seq % kSceneRingSize];
    std::lock_guard<std::mutex> slot_lock(slot.mutex);

    slot.data.timestamp_sec = now_s;
    slot.data.scan_ms       = (TrajectoryAndFrameSync::now_seconds() - now_s) * 1000.0;
    slot.data.native_projection_error_px = native_error_px;
    slot.data.native_projection_checks = native_checks;
    slot.data.native_projection_rejected = native_rejected;
    slot.data.cover = cover_stats;
    slot.data.weapon_ray = weapon_ray;
    slot.data.game_base     = game_base;
    slot.data.player_ped    = player_ped;
    slot.data.player_pos    = player_pos;
    slot.data.cam           = cam;
    slot.data.npcs          = tmp_npcs;
    slot.data.vehs          = tmp_vehs;

    slot.seq = next_seq;
    g_latest_scene_seq.store(next_seq, std::memory_order_release);
}

bool ReadRingSlotCopy(uint64_t target_seq, SceneFrameData& out) {
    if (target_seq == 0) return false;
    SceneRingSlot& slot = g_scene_ring[target_seq % kSceneRingSize];
    std::lock_guard<std::mutex> slot_lock(slot.mutex);
    if (slot.seq != target_seq) return false;
    out = slot.data;
    return true;
}

// Sample the coherent game snapshot; optional history is an explicit user
// setting, not a claim that Present frequency identifies DLSS-G display time.
bool SampleSynchronizedScenes(
    double now_s,
    SceneFrameData& out_display_scene,
    SceneFrameData& out_live_scene,
    float& out_fg_ratio,
    float& out_applied_delay_frames
) {
    double game_dt = std::clamp(g_ema_game_dt.load(std::memory_order_relaxed), 0.008, 0.080);
    double pres_dt = std::clamp(g_ema_present_dt.load(std::memory_order_relaxed), 0.003, 0.080);
    float fg_ratio = static_cast<float>(std::clamp(game_dt / pres_dt, 1.0, 5.0));
    out_fg_ratio = fg_ratio;

    // A swapchain Present hook sees title submissions, not necessarily generated
    // display frames. Never infer a frame-generation delay from this ratio.
    float total_delay_frames = g_cfg.esp_auto_fg_sync
        ? std::clamp(g_cfg.esp_delay_offset_frames, 0.0f, 3.0f) : 0.0f;
    out_applied_delay_frames = total_delay_frames;

    uint64_t latest = g_latest_scene_seq.load(std::memory_order_acquire);
    double last_gt = g_last_gamethread_sec.load(std::memory_order_relaxed);

    // Engine-native bone calls require the game thread. On pause/load, withhold
    // stale data; scanning here would call the engine from the Present thread.
    if (latest == 0 || (now_s - last_gt) > 0.180) {
        return false;
    }

    if (total_delay_frames <= 0.01f) {
        if (!ReadRingSlotCopy(latest, out_live_scene)) return false;
        if (now_s - out_live_scene.timestamp_sec > 0.180) return false;
        out_display_scene = out_live_scene;
        return true;
    }

    static std::array<SceneFrameData, 6> history;
    int count = 0;
    for (uint64_t k = 0; k < 6 && latest > k; ++k) {
        if (ReadRingSlotCopy(latest - k, history[count])) {
            ++count;
        }
    }
    if (count == 0) return false;

    // history[0] is newest (live GameThread), history[count-1] is oldest
    out_live_scene = history[0];
    if (now_s - out_live_scene.timestamp_sec > 0.180) return false;

    if (count == 1 || total_delay_frames <= 0.01f) {
        out_display_scene = history[0];
        return true;
    }

    double target_t = now_s - static_cast<double>(total_delay_frames) * game_dt;
    if (target_t >= history[0].timestamp_sec) {
        out_display_scene = history[0];
        return true;
    }
    if (target_t <= history[count - 1].timestamp_sec) {
        out_display_scene = history[count - 1];
        return true;
    }

    // Find bracketing pair: older = history[idx_old], newer = history[idx_new]
    int idx_new = 0;
    for (int i = 0; i < count - 1; ++i) {
        if (history[i].timestamp_sec >= target_t && history[i + 1].timestamp_sec <= target_t) {
            idx_new = i;
            break;
        }
    }
    const SceneFrameData& newer = history[idx_new];
    const SceneFrameData& older = history[idx_new + 1];
    double span = newer.timestamp_sec - older.timestamp_sec;
    float alpha = (span > 1e-5) ? static_cast<float>(std::clamp((target_t - older.timestamp_sec) / span, 0.0, 1.0)) : 1.0f;

    if (newer.cam.native_game_base || older.cam.native_game_base) {
        // Keep the camera, poses and timestamp from the same actual frame.
        // Interpolated poses with a quantized native camera break alignment.
        out_display_scene = alpha < 0.5f ? older : newer;
        return true;
    }

    out_display_scene.timestamp_sec = target_t;
    out_display_scene.scan_ms       = newer.scan_ms;
    out_display_scene.game_base     = newer.game_base;
    out_display_scene.player_ped    = newer.player_ped;
    out_display_scene.player_pos    = gta6::lerp_vec3(older.player_pos, newer.player_pos, alpha);
    out_display_scene.cam           = gta6::CameraData::lerp(older.cam, newer.cam, alpha);
    out_display_scene.vehs          = newer.vehs;

    out_display_scene.npcs.clear();
    out_display_scene.npcs.reserve(newer.npcs.size());
    for (const auto& nb : newer.npcs) {
        const gta6::NpcRenderEntry* match_old = nullptr;
        for (const auto& oa : older.npcs) {
            if (oa.ptr == nb.ptr && oa.entity_handle == nb.entity_handle) {
                match_old = &oa;
                break;
            }
        }
        if (match_old) {
            out_display_scene.npcs.push_back(gta6::NpcRenderEntry::lerp(*match_old, nb, alpha));
        } else {
            out_display_scene.npcs.push_back(nb);
        }
    }
    return true;
}

// --- Background Telemetry & Hook Installer Worker ---
void BackgroundWorker() {
    uint64_t tick = 0;
    int64_t last_wa = 0, last_wb = 0, last_bank = 0, last_family = 0;
    auto& hook_mgr = TrajectoryAndFrameSync::instance();
    hook_mgr.set_frame_callback(&OnGameThreadFrameTick);

    while (g_cfg.running.load()) {
        std::unique_lock<std::mutex> worker_lock(g_worker_iteration_mtx);
        if (!g_cfg.running.load(std::memory_order_acquire)) break;
        const RuntimeSettings settings = ReadRuntimeSettings();
        bool ok = g_mem_bg.ensure_connected(false);

        {
            std::vector<std::function<void(gta6::GameEngine&)>> jobs;
            {
                std::lock_guard<std::mutex> lk(g_action_mtx);
                jobs.swap(g_pending_actions);
            }
            if (ok) {
                for (auto& j : jobs) j(g_mem_bg);
            }
        }

        gta6::TelemetrySnapshot snap{};
        snap.connected    = ok;
        snap.dx12_hook_ok = g_dx12_hook_ready.load(std::memory_order_relaxed);
        if (ok) {
            snap.pid  = g_mem_bg.pid();
            snap.base = g_mem_bg.base();

            hook_mgr.ensure_installed(snap.base);
            hook_mgr.set_redirect_enabled(settings.tracking_enabled);
            snap.bullet_hook_ok = hook_mgr.weapon_hook_active();
            snap.frame_hook_ok  = hook_mgr.frame_hook_active();

            if (settings.lock_jason) {
                g_mem_bg.set_morality(gta6::LEAD_JASON, settings.jason_value, settings.jason_condition);
            }
            if (settings.lock_lucia) {
                g_mem_bg.set_morality(gta6::LEAD_LUCIA, settings.lucia_value, settings.lucia_condition);
            }
            if (settings.lock_relationship) {
                g_mem_bg.set_relationship(3, 100);
            }
            if (g_cfg.inf_ammo.load()) {
                g_mem_bg.set_infinite_ammo(true);
            }
            if (g_cfg.god_mode.load()) {
                g_mem_bg.set_god_mode(true);
            }
            if (g_cfg.never_wanted.load()) {
                g_mem_bg.set_never_wanted(true);
            }
            if (settings.lock_no_workout_cooldown) {
                g_mem_bg.clear_workout_cooldowns(0, gta6::LEAD_JASON);
                g_mem_bg.clear_workout_cooldowns(1, gta6::LEAD_LUCIA);
            }

            g_mem_bg.read_morality(gta6::LEAD_JASON, snap.jason_val, snap.jason_cond);
            g_mem_bg.read_morality(gta6::LEAD_LUCIA, snap.lucia_val, snap.lucia_cond);
            g_mem_bg.read_relationship(snap.rel_val, snap.rel_state);

            g_mem_bg.read_fitness_state(0, gta6::LEAD_JASON, snap.fitness[0]);
            g_mem_bg.read_fitness_state(1, gta6::LEAD_LUCIA, snap.fitness[1]);
            snap.active_protag = snap.fitness[1].is_active ? 1 : 0;

            uint64_t ped = g_mem_bg.get_player_ped();
            if (ped) {
                g_mem_bg.get_world_pos(ped, snap.player_pos);
                uint32_t ecs_h = g_mem_bg.read_or<uint32_t>(ped + 0x9C);
                g_mem_bg.get_ped_health(ecs_h, snap.hp_cur, snap.hp_max);
                uint64_t c4a = g_mem_bg.get_ped_ecs(ecs_h, 0x4A);
                if (gta6::ptr_ok(c4a)) {
                    snap.wanted_stars = g_mem_bg.read_or<int32_t>(c4a + 0x5F2C);
                }
            }
            snap.max_wanted = g_mem_bg.read_or<int32_t>(snap.base + gta6::RVA_MAX_WANTED, 6);
            snap.clock_h    = g_mem_bg.read_or<int32_t>(snap.base + gta6::RVA_CLOCK_HOUR, 0);
            snap.clock_m    = g_mem_bg.read_or<int32_t>(snap.base + gta6::RVA_CLOCK_MIN, 0);

            if (tick % 10 == 0) {
                gta6::GameEngine::MoneyInfo mi;
                if (g_mem_bg.scan_money(mi)) {
                    last_wa = mi.wallet[0];
                    last_wb = mi.wallet[1];
                    last_bank = mi.bank;
                    last_family = mi.family_savings;
                }
            }
            snap.wallet_a       = last_wa;
            snap.wallet_b       = last_wb;
            snap.bank           = last_bank;
            snap.family_savings = last_family;
        }

        {
            std::lock_guard<std::mutex> lk(g_snap_mtx);
            g_snap = snap;
        }

        // Low-frequency local diagnostics stay off the game/render threads.
        if (tick % 100 == 0 && !g_diagnostics_file.empty()) {
            SceneFrameData scene;
            const bool have_scene = ReadRingSlotCopy(g_latest_scene_seq.load(std::memory_order_acquire), scene);
            std::ofstream log(g_diagnostics_file.c_str(), std::ios::app);
            if (log) {
                const auto aim = hook_mgr.aim_telemetry();
                size_t skeletons = 0, eligible = 0, unknown = 0;
                for (const auto& npc : scene.npcs) {
                    skeletons += npc.has_skeleton;
                    eligible += npc.targetable;
                    unknown += !npc.relationship_known;
                }
                log << "tick=" << GetTickCount64() << " connected=" << ok
                    << " base=" << std::hex << snap.base << std::dec << " dx12=" << snap.dx12_hook_ok
                    << " frame_hook=" << snap.frame_hook_ok << " shot_hook=" << snap.bullet_hook_ok
                    << " tick_calls=" << hook_mgr.frame_entries() << '/' << hook_mgr.frame_returns()
                    << " last_tick=" << g_last_gamethread_sec.load(std::memory_order_relaxed)
                    << " render=" << g_render_attempts.load() << '/' << g_render_submitted.load()
                    << " gpu_busy=" << g_render_busy.load() << " scene_misses=" << g_scene_unavailable.load()
                    << " camera_fail=" << g_camera_capture_failures.load() << " drawn=" << g_drawn_npcs.load()
                    << " viewport=" << scene.cam.render_buf_idx
                    << " native_check=" << scene.native_projection_checks << '/' << scene.native_projection_rejected
                    << " native_error_px=" << scene.native_projection_error_px
                    << " cover=" << scene.cover.probes << '/' << scene.cover.clear << '/'
                    << scene.cover.blocked << '/' << scene.cover.unknown << " cover_ms=" << scene.cover.elapsed_ms
                    << " cover_work=" << scene.cover.tracking_probes << '/' << scene.cover.color_probes
                    << " aim_ready=" << scene.weapon_ray.valid << " origin_error=" << aim.origin_error_m
                    << " muzzle_ready=" << scene.weapon_ray.physical_muzzle_valid
                    << " muzzle_error=" << aim.physical_origin_error_m
                    << " bullet_caller=" << std::hex << aim.caller_rva << std::dec
                    << " speed=" << aim.bullet_speed << '/' << aim.speed_known
                    << " motion=" << aim.target_speed << '/' << aim.velocity_known
                    << " lead=" << aim.lead_m << '/' << aim.flight_seconds
                    << " predicted_shots=" << hook_mgr.predicted_shots()
                    << " blocked_shots=" << hook_mgr.cover_blocked_shots()
                    << " unknown_shots=" << hook_mgr.cover_unknown_shots()
                    << " scene=" << have_scene << " npcs=" << scene.npcs.size()
                    << " skeletons=" << skeletons << " eligible=" << eligible << " unknown=" << unknown
                    << " age_ms=" << (have_scene ? (TrajectoryAndFrameSync::now_seconds() - scene.timestamp_sec) * 1000.0 : -1.0)
                    << " scan_ms=" << scene.scan_ms << " shots=" << hook_mgr.redirected_shots() << '\n';
                for (size_t i = 0; i < scene.npcs.size(); ++i) {
                    const auto& npc = scene.npcs[i];
                    if (i >= 8 && !npc.is_cop && npc.friendly_flags == 0) continue;
                    log << "  entity=" << npc.entity_handle << " bones=" << npc.skeleton_bone_count
                        << " bone_reason=" << npc.skeleton_failure_flags << " distance=" << npc.dist
                        << " mask=" << npc.bone_valid_mask << " side=" << std::hex << npc.relationship_hash
                        << '/' << npc.player_relationship_hash << " damage_flags=" << npc.damage_flags
                        << " damage_group=" << npc.damage_group_hash << std::dec
                        << " damage_mode=" << npc.damage_group_mode << " friendly=" << int(npc.friendly_flags)
                        << " damage_known=" << npc.damage_query_known << " damageable=" << npc.can_be_damaged
                        << " player_damage=" << npc.player_damage_allowed
                        << " cover_mask=" << npc.cover_clear_mask << '/' << npc.cover_tested_mask
                        << " cop=" << npc.is_cop
                        << " targetable=" << npc.targetable << '\n';
                }
            }
        }

        ++tick;
        worker_lock.unlock();
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

// --- Modern Dark-Glass Theme & Custom Controls ---
void ApplyModernTheme(float scale) {
    ImGuiStyle& s = ImGui::GetStyle();
    s = ImGuiStyle();
    s.WindowPadding     = ImVec2(14.f, 14.f);
    s.FramePadding      = ImVec2(10.f, 6.f);
    s.ItemSpacing       = ImVec2(10.f, 9.f);
    s.ItemInnerSpacing  = ImVec2(8.f, 6.f);
    s.ScrollbarSize     = 11.f;
    s.GrabMinSize       = 12.f;

    s.WindowRounding    = 13.f;
    s.ChildRounding     = 10.f;
    s.FrameRounding     = 7.f;
    s.PopupRounding     = 9.f;
    s.ScrollbarRounding = 9.f;
    s.GrabRounding      = 7.f;
    s.TabRounding       = 8.f;
    s.WindowBorderSize  = 1.0f;
    s.ChildBorderSize   = 1.0f;
    s.FrameBorderSize   = 0.0f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text]                 = ImVec4(0.95f, 0.97f, 1.00f, 1.00f);
    c[ImGuiCol_TextDisabled]         = ImVec4(0.55f, 0.62f, 0.73f, 1.00f);
    c[ImGuiCol_WindowBg]             = ImVec4(0.06f, 0.08f, 0.12f, 0.95f);
    c[ImGuiCol_ChildBg]              = ImVec4(0.09f, 0.12f, 0.18f, 0.88f);
    c[ImGuiCol_PopupBg]              = ImVec4(0.08f, 0.10f, 0.15f, 0.97f);
    c[ImGuiCol_Border]               = ImVec4(0.24f, 0.36f, 0.58f, 0.36f);
    c[ImGuiCol_FrameBg]              = ImVec4(0.13f, 0.17f, 0.25f, 0.90f);
    c[ImGuiCol_FrameBgHovered]       = ImVec4(0.18f, 0.23f, 0.34f, 1.00f);
    c[ImGuiCol_FrameBgActive]        = ImVec4(0.22f, 0.29f, 0.44f, 1.00f);
    c[ImGuiCol_TitleBg]              = ImVec4(0.05f, 0.07f, 0.11f, 0.98f);
    c[ImGuiCol_TitleBgActive]        = ImVec4(0.07f, 0.10f, 0.16f, 0.98f);
    c[ImGuiCol_CheckMark]            = ImVec4(0.25f, 0.68f, 1.00f, 1.00f);
    c[ImGuiCol_SliderGrab]           = ImVec4(0.24f, 0.62f, 0.98f, 1.00f);
    c[ImGuiCol_SliderGrabActive]     = ImVec4(0.38f, 0.74f, 1.00f, 1.00f);
    c[ImGuiCol_Button]               = ImVec4(0.15f, 0.20f, 0.30f, 0.95f);
    c[ImGuiCol_ButtonHovered]        = ImVec4(0.22f, 0.32f, 0.48f, 1.00f);
    c[ImGuiCol_ButtonActive]         = ImVec4(0.18f, 0.46f, 0.85f, 1.00f);
    c[ImGuiCol_Header]               = ImVec4(0.18f, 0.36f, 0.68f, 0.55f);
    c[ImGuiCol_HeaderHovered]        = ImVec4(0.24f, 0.45f, 0.82f, 0.75f);
    c[ImGuiCol_HeaderActive]         = ImVec4(0.26f, 0.52f, 0.94f, 0.95f);
    c[ImGuiCol_Separator]            = ImVec4(0.24f, 0.33f, 0.48f, 0.35f);

    s.ScaleAllSizes(scale);
}

bool ToggleSwitch(const char* label, bool* v) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;

    ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const ImGuiID id = window->GetID(label);
    const ImVec2 label_size = ImGui::CalcTextSize(label, nullptr, true);

    float height = ImGui::GetFrameHeight() * 0.88f;
    float width  = height * 1.82f;
    float radius = height * 0.50f;

    ImVec2 p = window->DC.CursorPos;
    ImRect total_bb(p, ImVec2(p.x + width + (label_size.x > 0.0f ? style.ItemInnerSpacing.x + label_size.x : 0.0f), p.y + std::max(height, label_size.y) + 2.0f));
    ImGui::ItemSize(total_bb, style.FramePadding.y);
    if (!ImGui::ItemAdd(total_bb, id)) return false;

    bool hovered, held;
    bool pressed = ImGui::ButtonBehavior(total_bb, id, &hovered, &held);
    if (pressed) {
        *v = !(*v);
        ImGui::MarkItemEdited(id);
    }

    static std::unordered_map<ImGuiID, float> anim_map;
    float& t = anim_map[id];
    float target = *v ? 1.0f : 0.0f;
    t = std::clamp(t + (target - t) * std::min(1.0f, g.IO.DeltaTime * 16.0f), 0.0f, 1.0f);

    ImU32 col_off = hovered ? IM_COL32(55, 68, 92, 255) : IM_COL32(40, 50, 70, 240);
    ImU32 col_on  = hovered ? IM_COL32(56, 152, 255, 255) : IM_COL32(37, 130, 246, 255);
    ImVec4 c0 = ImGui::ColorConvertU32ToFloat4(col_off);
    ImVec4 c1 = ImGui::ColorConvertU32ToFloat4(col_on);
    ImVec4 cm(c0.x + (c1.x - c0.x) * t, c0.y + (c1.y - c0.y) * t, c0.z + (c1.z - c0.z) * t, 1.0f);

    float y_off = (total_bb.GetHeight() - height) * 0.5f;
    ImVec2 sw_min(p.x, p.y + y_off);
    ImVec2 sw_max(p.x + width, p.y + y_off + height);

    window->DrawList->AddRectFilled(sw_min, sw_max, ImGui::ColorConvertFloat4ToU32(cm), radius);
    float pad = 2.5f * g_dpi_scale;
    float knob_r = radius - pad;
    float knob_x = sw_min.x + radius + t * (width - 2.0f * radius);
    window->DrawList->AddCircleFilled(ImVec2(knob_x, sw_min.y + radius), knob_r, IM_COL32(250, 252, 255, 255), 24);

    if (label_size.x > 0.0f) {
        ImGui::RenderText(ImVec2(sw_max.x + style.ItemInnerSpacing.x, p.y + (total_bb.GetHeight() - label_size.y) * 0.5f), label);
    }
    return pressed;
}

bool AccentButton(const char* label, const ImVec2& size = ImVec2(0, 0), ImU32 base_col = IM_COL32(37, 118, 238, 245)) {
    ImVec4 c = ImGui::ColorConvertU32ToFloat4(base_col);
    ImGui::PushStyleColor(ImGuiCol_Button, c);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(std::min(1.f, c.x + 0.10f), std::min(1.f, c.y + 0.10f), std::min(1.f, c.z + 0.10f), 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(std::max(0.f, c.x - 0.06f), std::max(0.f, c.y - 0.06f), std::max(0.f, c.z - 0.06f), 1.0f));
    bool r = ImGui::Button(label, size);
    ImGui::PopStyleColor(3);
    return r;
}

ImU32 MoralityTierColor(int idx) {
    switch (idx) {
        case 0: return IM_COL32(250, 204, 21, 255);
        case 1: return IM_COL32(249, 115, 22, 255);
        case 2: return IM_COL32(192, 108, 255, 255);
        case 3: return IM_COL32(165, 178, 196, 255);
        default: return IM_COL32(244, 63, 94, 255);
    }
}

void DrawCornerBox(ImDrawList* dl, float x1, float y1, float x2, float y2, ImU32 col, float thickness) {
    float w = x2 - x1;
    float h = y2 - y1;
    float cw = std::max(5.0f, w * 0.26f);
    float ch = std::max(5.0f, h * 0.22f);
    ImU32 shadow = IM_COL32(0, 0, 0, 175);
    float st = thickness + 1.4f;

    auto seg = [&](float ax, float ay, float bx, float by) {
        dl->AddLine(ImVec2(ax, ay), ImVec2(bx, by), shadow, st);
        dl->AddLine(ImVec2(ax, ay), ImVec2(bx, by), col, thickness);
    };
    seg(x1, y1, x1 + cw, y1); seg(x1, y1, x1, y1 + ch);
    seg(x2, y1, x2 - cw, y1); seg(x2, y1, x2, y1 + ch);
    seg(x1, y2, x1 + cw, y2); seg(x1, y2, x1, y2 - ch);
    seg(x2, y2, x2 - cw, y2); seg(x2, y2, x2, y2 - ch);
}

void DrawTagPill(ImDrawList* dl, float cx, float top_y, const char* text, ImU32 text_col, ImU32 border_col = 0) {
    ImVec2 tsz = ImGui::CalcTextSize(text);
    float px = 6.0f * g_dpi_scale;
    float py = 2.5f * g_dpi_scale;
    ImVec2 bmin(cx - tsz.x * 0.5f - px, top_y);
    ImVec2 bmax(cx + tsz.x * 0.5f + px, top_y + tsz.y + py * 2.0f);
    dl->AddRectFilled(bmin, bmax, IM_COL32(10, 14, 22, 205), 5.0f * g_dpi_scale);
    if (border_col) {
        dl->AddRect(bmin, bmax, border_col, 5.0f * g_dpi_scale, 0, 1.0f);
    }
    dl->AddText(ImVec2(bmin.x + px, bmin.y + py), text_col, text);
}

// Determine which bone ID [0..16] to lock on a given NPC based on aim_bone_choice and crosshair proximity
uint8_t ResolvePreferredBoneId(
    const gta6::NpcRenderEntry& npc,
    const std::array<ImVec2, gta6::HUMAN_BONE_COUNT>& scr_pts,
    uint32_t scr_mask,
    float cx_scr,
    float cy_scr,
    uint32_t allowed_mask
) noexcept {
    auto allowed = [&](uint8_t bone) {
        return npc.bone_ok(bone) && (allowed_mask & (1U << bone)) != 0;
    };
    auto pick_or_fallback = [&](uint8_t preferred) -> uint8_t {
        if (allowed(preferred)) return preferred;
        if (allowed(gta6::BONE_HEAD)) return gta6::BONE_HEAD;
        if (allowed(gta6::BONE_SPINE3)) return gta6::BONE_SPINE3;
        for (uint8_t bone = 0; bone < gta6::HUMAN_BONE_COUNT; ++bone) {
            if (allowed(bone)) return bone;
        }
        return gta6::HUMAN_BONE_COUNT;
    };

    switch (g_cfg.aim_bone_choice) {
        case 0: // 头骨节点 (SKEL_Head)
            return pick_or_fallback(gta6::BONE_HEAD);
        case 1: { // 最近准星骨骼点 (自动锁离准星最近的骨骼关节)
            uint8_t best_b = pick_or_fallback(gta6::BONE_HEAD);
            float best_d2 = 1e18f;
            for (uint8_t b = 0; b < gta6::HUMAN_BONE_COUNT; ++b) {
                if ((scr_mask & (1U << b)) == 0 || !allowed(b)) continue;
                float dx = scr_pts[b].x - cx_scr;
                float dy = scr_pts[b].y - cy_scr;
                float d2 = dx * dx + dy * dy;
                if (d2 < best_d2) {
                    best_d2 = d2;
                    best_b = b;
                }
            }
            return best_b;
        }
        case 2: // 颈椎咽喉 (SKEL_Neck0)
            return pick_or_fallback(gta6::BONE_NECK);
        case 3: // 上胸脊柱 (SKEL_Spine3)
            return pick_or_fallback(gta6::BONE_SPINE3);
        case 4: // 腰腹盆骨 (SKEL_Pelvis)
            return pick_or_fallback(gta6::BONE_PELVIS);
        default:
            return pick_or_fallback(gta6::BONE_HEAD);
    }
}

// --- Frame-Synced 17-Bone Skeleton ESP + Bone-Point Trajectory Target Publisher ---
void RenderSkeletonEspAndPublishTarget(
    float screen_w,
    float screen_h,
    double now_s,
    std::string& out_lock_status,
    float& out_fg_ratio,
    float& out_delay_frames
) {
    static SceneFrameData disp_scene;
    static SceneFrameData live_scene;
    auto& hook_mgr = TrajectoryAndFrameSync::instance();

    out_lock_status = "未锁定";
    g_scene_available = false;
    g_scene_npc_count = 0;
    g_scene_skeleton_count = 0;
    g_drawn_npcs.store(0, std::memory_order_relaxed);
    if (!g_cfg.esp_enabled && !g_cfg.magic_bullet_enabled) {
        hook_mgr.publish_target(false, 0, 0, {}, 0, gta6::BONETAG_HEAD, -1, {});
        return;
    }

    if (!SampleSynchronizedScenes(now_s, disp_scene, live_scene, out_fg_ratio, out_delay_frames)) {
        g_scene_unavailable.fetch_add(1, std::memory_order_relaxed);
        out_lock_status = "等待游戏帧数据";
        hook_mgr.publish_target(false, 0, 0, {}, 0, gta6::BONETAG_HEAD, -1, {});
        return;
    }

    // Camera and joints are captured together by the game thread. Present only
    // calls the pure native projection routine on that immutable viewport copy.

    g_scene_available = true;
    g_scene_age_ms = std::max(0.0, (now_s - live_scene.timestamp_sec) * 1000.0);
    g_scene_scan_ms = live_scene.scan_ms;
    g_scene_npc_count = live_scene.npcs.size();
    for (const auto& npc : live_scene.npcs) {
        if (npc.has_skeleton) ++g_scene_skeleton_count;
    }

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float cx_scr = screen_w * 0.5f;
    const float cy_scr = screen_h * 0.5f;
    const float fov_r  = g_cfg.track_fov_px * (screen_h / 1080.0f);
    const float fov_r2 = fov_r * fov_r;

    // 1. Live 0-ms Bone-Point Target Selection (evaluated on latest GameThread snapshot for instant bullet hit)
    uint64_t locked_ped_ptr = 0;
    uint32_t locked_entity_handle = 0;
    uint8_t  locked_bone_id = gta6::BONE_HEAD;
    bool     locked_on_screen = false;
    float    locked_dist = 0.f;
    bool     locked_is_cop = false;
    bool     waiting_for_exposed_part = false;
    const auto cover_feedback = hook_mgr.cover_feedback();

    if (g_cfg.magic_bullet_enabled && live_scene.player_ped != 0 && live_scene.cam.valid &&
        (!g_cfg.track_cover || live_scene.weapon_ray.physical_muzzle_valid)) {
        int best_fov_i = -1;
        uint8_t best_fov_bone = gta6::BONE_HEAD;
        float best_fov_d2 = fov_r2;

        int best_360_i = -1;
        uint8_t best_360_bone = gta6::BONE_HEAD;
        float best_360_dist = 1e9f;

        for (int i = 0; i < static_cast<int>(live_scene.npcs.size()); ++i) {
            const auto& n = live_scene.npcs[i];
            if (!n.targetable || !n.has_skeleton) continue;
            if (g_cfg.track_cops_only && !n.is_cop) continue;
            if (g_cfg.track_cover && cover_feedback.target_ped == n.ptr &&
                cover_feedback.target_handle == n.entity_handle &&
                live_scene.timestamp_sec <= cover_feedback.rejected_at) {
                waiting_for_exposed_part = true;
                continue;
            }
            const uint32_t allowed_mask = n.bone_valid_mask &
                (g_cfg.track_cover ? n.cover_clear_mask : UINT32_MAX);
            if (!allowed_mask) {
                waiting_for_exposed_part |= g_cfg.track_cover && n.cover_tested_mask != 0;
                continue;
            }

            std::array<ImVec2, gta6::HUMAN_BONE_COUNT> lpts{};
            uint32_t lmask = 0;
            float nearest_joint_d2 = 1e18f;

            for (uint8_t b = 0; b < gta6::HUMAN_BONE_COUNT; ++b) {
                if ((allowed_mask & (1U << b)) == 0) continue;
                float sx = 0.f, sy = 0.f;
                if (gta6::GameEngine::project(live_scene.cam, n.bones[b], screen_w, screen_h, sx, sy)) {
                    if (sx >= -60.f && sx <= screen_w + 60.f && sy >= -60.f && sy <= screen_h + 60.f) {
                        lpts[b] = ImVec2(sx, sy);
                        lmask |= (1U << b);
                        float dx = sx - cx_scr, dy = sy - cy_scr;
                        nearest_joint_d2 = std::min(nearest_joint_d2, dx * dx + dy * dy);
                    }
                }
            }

            uint8_t chosen_b = ResolvePreferredBoneId(n, lpts, lmask, cx_scr, cy_scr, allowed_mask);
            if (chosen_b >= gta6::HUMAN_BONE_COUNT || !n.bone_ok(chosen_b)) continue;
            // Measure FOV eligibility using nearest skeleton joint so aiming anywhere on body enters FOV lock!
            float metric_d2 = nearest_joint_d2;
            if (g_cfg.aim_bone_choice != 1 && (lmask & (1U << chosen_b))) {
                float dx = lpts[chosen_b].x - cx_scr;
                float dy = lpts[chosen_b].y - cy_scr;
                metric_d2 = std::min(nearest_joint_d2, dx * dx + dy * dy);
            }

            if (lmask != 0 && metric_d2 <= best_fov_d2) {
                best_fov_d2   = metric_d2;
                best_fov_i    = i;
                best_fov_bone = chosen_b;
            }
            if (n.dist < best_360_dist) {
                best_360_dist = n.dist;
                best_360_i    = i;
                best_360_bone = chosen_b;
            }
        }

        int pick_i = (g_cfg.target_select_mode == 1)
            ? ((best_fov_i >= 0) ? best_fov_i : best_360_i)
            : best_fov_i;
        uint8_t pick_bone = (pick_i == best_fov_i && best_fov_i >= 0) ? best_fov_bone : best_360_bone;

        if (pick_i >= 0) {
            const auto& tgt = live_scene.npcs[pick_i];
            locked_ped_ptr   = tgt.ptr;
            locked_entity_handle = tgt.entity_handle;
            locked_bone_id   = pick_bone;
            locked_on_screen = (best_fov_i == pick_i);
            locked_dist      = tgt.dist;
            locked_is_cop    = tgt.is_cop;

            uint32_t btag = gta6::kHumanBoneTags[pick_bone];
            int32_t  bidx = tgt.bone_indices[pick_bone];
            gta6::Vec3 bpos = tgt.bones[pick_bone];

            hook_mgr.publish_target(
                true,
                live_scene.game_base,
                live_scene.player_ped,
                live_scene.player_pos,
                tgt.ptr,
                btag,
                bidx,
                bpos,
                tgt.entity_handle,
                live_scene.timestamp_sec,
                g_cfg.track_cover,
                g_cfg.predict_motion,
                live_scene.weapon_ray
            );

            char buf[80];
            std::snprintf(buf, sizeof(buf), "%s[%s] · %.0fm%s",
                locked_is_cop ? "警察" : "NPC",
                gta6::kHumanBoneNames[pick_bone],
                locked_dist,
                locked_on_screen ? "" : " [360°]");
            out_lock_status = buf;
        } else {
            out_lock_status = live_scene.npcs.empty() ? "范围内无人"
                : (g_scene_skeleton_count == 0 ? "骨骼未就绪"
                : (waiting_for_exposed_part ? "等待可命中的部位" : "范围内没有可锁定目标"));
            hook_mgr.publish_target(false, 0, 0, {}, 0, gta6::BONETAG_HEAD, -1, {});
        }
    } else {
        if (g_cfg.magic_bullet_enabled && g_cfg.track_cover && !live_scene.weapon_ray.physical_muzzle_valid)
            out_lock_status = "等待武器就绪";
        hook_mgr.publish_target(false, 0, 0, {}, 0, gta6::BONETAG_HEAD, -1, {});
    }

    // 2. Draw FOV Ring
    if (g_cfg.magic_bullet_enabled && g_cfg.target_select_mode == 0) {
        dl->AddCircle(ImVec2(cx_scr, cy_scr), fov_r + 1.0f, IM_COL32(0, 0, 0, 105), 96, 2.2f);
        ImU32 ring_col = (locked_ped_ptr != 0) ? IM_COL32(255, 78, 106, 220) : IM_COL32(250, 204, 55, 160);
        dl->AddCircle(ImVec2(cx_scr, cy_scr), fov_r, ring_col, 96, 1.4f);
    }

    const gta6::CameraData& dcam = disp_scene.cam;
    if (!dcam.valid) return;

    // 3. Draw Vehicles (aligned to displayed frame)
    if (g_cfg.esp_enabled && g_cfg.esp_vehicles) {
        for (const auto& v : disp_scene.vehs) {
            float vx, vy;
            if (!gta6::GameEngine::project(dcam, v.pos, screen_w, screen_h, vx, vy)) continue;
            if (vx < 0.f || vx > screen_w || vy < 0.f || vy > screen_h) continue;
            char vtxt[48];
            std::snprintf(vtxt, sizeof(vtxt), "载具 %.0fm", v.dist);
            dl->AddCircleFilled(ImVec2(vx, vy), 3.5f * g_dpi_scale, IM_COL32(251, 191, 36, 235), 16);
            DrawTagPill(dl, vx, vy + 6.0f * g_dpi_scale, vtxt, IM_COL32(253, 212, 88, 255));
        }
    }

    // 4. Draw Bullet Trajectory Lines (projected through display-aligned camera)
    if (g_cfg.draw_bullet_tracer) {
        std::array<ShotTraceEntry, 16> traces{};
        hook_mgr.copy_traces(traces);
        for (const auto& tr : traces) {
            if (!tr.valid) continue;
            double age = now_s - tr.timestamp_sec;
            if (age < 0.0 || age > 0.45) continue;
            float sx0, sy0, sx1, sy1;
            if (!gta6::GameEngine::project(dcam, tr.from, screen_w, screen_h, sx0, sy0)) continue;
            if (!gta6::GameEngine::project(dcam, tr.to,   screen_w, screen_h, sx1, sy1)) continue;
            float alpha = static_cast<float>(1.0 - (age / 0.45));
            int a_glow = static_cast<int>(130.f * alpha);
            int a_core = static_cast<int>(250.f * alpha);
            dl->AddLine(ImVec2(sx0, sy0), ImVec2(sx1, sy1), IM_COL32(255, 65, 105, a_glow), 4.5f * g_dpi_scale);
            dl->AddLine(ImVec2(sx0, sy0), ImVec2(sx1, sy1), IM_COL32(255, 235, 120, a_core), 1.9f * g_dpi_scale);
            dl->AddCircleFilled(ImVec2(sx1, sy1), 4.2f * g_dpi_scale, IM_COL32(255, 85, 115, a_core), 16);
        }
    }

    // 5. Draw 17-Bone 3D Human Skeletons, Form-Fitting Tactical Boxes & Locked Bone Joint Reticle
    float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(now_s) * 7.5f);

    for (const auto& n : disp_scene.npcs) {
        if (!n.has_skeleton) continue;
        bool locked = (n.ptr == locked_ped_ptr) && (n.entity_handle == locked_entity_handle) &&
            g_cfg.magic_bullet_enabled && (!g_cfg.track_cover ||
            (n.cover_clear_mask & (1U << locked_bone_id)) != 0);
        if (!g_cfg.esp_enabled && !locked) continue;

        std::array<ImVec2, gta6::HUMAN_BONE_COUNT> bscr{};
        uint32_t bproj_mask = 0;
        float min_x =  1e9f, min_y =  1e9f;
        float max_x = -1e9f, max_y = -1e9f;
        int proj_count = 0;

        for (uint8_t b = 0; b < gta6::HUMAN_BONE_COUNT; ++b) {
            if (!n.bone_ok(b)) continue;
            float sx = 0.f, sy = 0.f;
            if (gta6::GameEngine::project(dcam, n.bones[b], screen_w, screen_h, sx, sy)) {
                bscr[b] = ImVec2(sx, sy);
                bproj_mask |= (1U << b);
                min_x = std::min(min_x, sx);
                max_x = std::max(max_x, sx);
                min_y = std::min(min_y, sy);
                max_y = std::max(max_y, sy);
                ++proj_count;
            }
        }
        // Never move a lock decoration to the head merely because the actually
        // selected joint is absent from this display snapshot.
        if ((bproj_mask & (1U << locked_bone_id)) == 0) locked = false;
        if (!g_cfg.esp_enabled && !locked) continue;

        float fx = 0.f, fy = 0.f, tx = 0.f, ty = 0.f;
        bool f_ok = gta6::GameEngine::project(dcam, n.feet, screen_w, screen_h, fx, fy);
        bool t_ok = gta6::GameEngine::project(dcam, n.top,  screen_w, screen_h, tx, ty);
        if (!f_ok && !t_ok && proj_count == 0) continue;

        float x1 = 0.f, y1 = 0.f, x2 = 0.f, y2 = 0.f;
        if (proj_count >= 5) {
            if (t_ok) min_y = std::min(min_y, ty);
            if (f_ok) max_y = std::max(max_y, fy);
            float bh = std::max(14.0f, max_y - min_y);
            float pad_x = std::max(4.0f * g_dpi_scale, bh * 0.08f);
            float pad_y = std::max(2.0f * g_dpi_scale, bh * 0.03f);
            float min_half_w = bh * 0.19f;
            float mid_x = (min_x + max_x) * 0.5f;
            x1 = std::min(min_x - pad_x, mid_x - min_half_w);
            x2 = std::max(max_x + pad_x, mid_x + min_half_w);
            y1 = min_y - pad_y;
            y2 = max_y + pad_y;
        } else if (f_ok && t_ok) {
            float bh = std::max(14.0f, std::fabs(fy - ty));
            y1 = std::min(ty, fy);
            y2 = y1 + bh;
            float bw = bh * 0.46f;
            float center_x = (tx + fx) * 0.5f;
            x1 = center_x - bw * 0.5f;
            x2 = center_x + bw * 0.5f;
        } else {
            continue;
        }

        if (x2 < -50.f || x1 > screen_w + 50.f || y2 < -50.f || y1 > screen_h + 50.f) continue;
        g_drawn_npcs.fetch_add(1, std::memory_order_relaxed);

        ImU32 box_col = locked
            ? IM_COL32(255, 62, 96, 255)
            : (n.is_cop ? IM_COL32(74, 158, 255, 245) : IM_COL32(56, 218, 248, 230));

        ImU32 skel_col = locked
            ? IM_COL32(255, 218, 92, 255)
            : (n.is_cop ? IM_COL32(130, 195, 255, 248) : IM_COL32(115, 252, 222, 242));
        const auto cover_color = [](float exposed) {
            const float t = std::clamp(exposed, 0.f, 1.f);
            return IM_COL32(static_cast<int>(106 + (78 - 106) * t),
                static_cast<int>(120 + (255 - 120) * t),
                static_cast<int>(135 + (133 - 135) * t), static_cast<int>(185 + (250 - 185) * t));
        };
        const auto joint_color = [&](uint8_t bone) {
            return g_cfg.track_cover
                ? cover_color(n.cover_color_strength[bone])
                : skel_col;
        };

        if (g_cfg.esp_enabled && g_cfg.esp_box && g_cfg.esp_fill_bg) {
            ImU32 fill_col = locked
                ? IM_COL32(255, 48, 85, 24)
                : (n.is_cop ? IM_COL32(59, 130, 246, 18) : IM_COL32(56, 189, 248, 14));
            dl->AddRectFilled(ImVec2(x1, y1), ImVec2(x2, y2), fill_col, 3.0f);
        }

        // Draw 16-segment 3D Human Skeleton ("顺手画骨骼")
        if ((g_cfg.esp_enabled && g_cfg.esp_skeleton) || locked) {
            float sk_thick = (locked ? 2.1f : 1.55f) * g_dpi_scale;
            ImU32 sk_shadow = IM_COL32(0, 0, 0, 185);
            for (const auto& edge : gta6::kSkeletonEdges) {
                uint32_t need = (1U << edge.a) | (1U << edge.b);
                if ((bproj_mask & need) == need) {
                    dl->AddLine(bscr[edge.a], bscr[edge.b], sk_shadow, sk_thick + 1.4f);
                    const ImU32 edge_color = g_cfg.track_cover
                        ? cover_color(std::min(n.cover_color_strength[edge.a], n.cover_color_strength[edge.b])) : skel_col;
                    dl->AddLine(bscr[edge.a], bscr[edge.b], edge_color, sk_thick);
                }
            }
            // Mark each confirmed exposed joint even when the adjacent segment
            // still has an untested or blocked endpoint.
            for (uint8_t jb = 0; jb < gta6::HUMAN_BONE_COUNT; ++jb) {
                if (bproj_mask & (1U << jb)) {
                    dl->AddCircleFilled(bscr[jb], 1.9f * g_dpi_scale, joint_color(jb), 8);
                }
            }
        }

        // Draw Tactical Box
        if (g_cfg.esp_enabled && g_cfg.esp_box) {
            float thick = (locked ? 2.2f : 1.5f) * g_dpi_scale;
            if (g_cfg.esp_box_style == 0) {
                DrawCornerBox(dl, x1, y1, x2, y2, box_col, thick);
            } else {
                dl->AddRect(ImVec2(x1, y1), ImVec2(x2, y2), IM_COL32(0, 0, 0, 170), 4.0f, 0, thick + 1.4f);
                dl->AddRect(ImVec2(x1, y1), ImVec2(x2, y2), box_col, 4.0f, 0, thick);
            }
        }

        // Draw Left Dynamic Health Bar
        if (g_cfg.esp_enabled && g_cfg.esp_hp_bar && n.hp_max > 0.f) {
            float ratio = std::clamp(n.hp_cur / n.hp_max, 0.0f, 1.0f);
            float bw_hp = 3.5f * g_dpi_scale;
            float bx = x1 - 6.5f * g_dpi_scale;
            dl->AddRectFilled(ImVec2(bx - 1.f, y1 - 1.f), ImVec2(bx + bw_hp + 1.f, y2 + 1.f), IM_COL32(10, 12, 18, 210), 2.f);
            float fill_top = y2 - (y2 - y1) * ratio;
            ImU32 hp_col = (ratio > 0.55f)
                ? IM_COL32(52, 235, 119, 255)
                : ((ratio > 0.25f) ? IM_COL32(250, 190, 40, 255) : IM_COL32(248, 72, 72, 255));
            dl->AddRectFilled(ImVec2(bx, fill_top), ImVec2(bx + bw_hp, y2), hp_col, 2.f);
        }

        // Draw Head Skull Circle
        if ((g_cfg.esp_enabled && g_cfg.esp_head_ring) && (bproj_mask & (1U << gta6::BONE_HEAD))) {
            float hr = std::clamp((y2 - y1) * 0.088f, 3.8f * g_dpi_scale, 14.0f * g_dpi_scale);
            dl->AddCircle(bscr[gta6::BONE_HEAD], hr, IM_COL32(0, 0, 0, 180), 24, 2.4f);
            dl->AddCircle(bscr[gta6::BONE_HEAD], hr, joint_color(gta6::BONE_HEAD), 24, 1.5f);
        }

        // Highlight Exact Locked Bone Joint & Snapline
        if (locked) {
            const uint8_t lb = locked_bone_id;
            if (bproj_mask & (1U << lb)) {
                ImVec2 lp = bscr[lb];
                float lr = std::clamp((y2 - y1) * 0.085f, 5.0f * g_dpi_scale, 13.0f * g_dpi_scale);
                dl->AddCircle(lp, lr, IM_COL32(0, 0, 0, 200), 28, 2.8f);
                dl->AddCircle(lp, lr, IM_COL32(255, 62, 96, 255), 28, 1.8f);
                dl->AddCircleFilled(lp, 2.8f * g_dpi_scale, IM_COL32(255, 240, 95, 255), 12);
                float pr = lr + (3.0f + 4.5f * pulse) * g_dpi_scale;
                dl->AddCircle(lp, pr, IM_COL32(255, 80, 110, static_cast<int>(195 * (1.f - pulse * 0.5f))), 32, 1.5f);

                if (g_cfg.esp_snapline) {
                    dl->AddLine(ImVec2(cx_scr, cy_scr), lp, IM_COL32(0, 0, 0, 145), 3.0f);
                    dl->AddLine(ImVec2(cx_scr, cy_scr), lp, IM_COL32(255, 72, 104, 240), 1.8f);
                }
            }
        }

        char lbl[96];
        if (locked) {
            std::snprintf(lbl, sizeof(lbl), "锁定[%s] · %s %.0fm",
                gta6::kHumanBoneNames[locked_bone_id],
                n.is_cop ? "警察" : "NPC",
                n.dist);
            DrawTagPill(dl, (x1 + x2) * 0.5f, y2 + 4.0f * g_dpi_scale, lbl, IM_COL32(255, 120, 140, 255), IM_COL32(255, 65, 95, 170));
        } else if (g_cfg.esp_enabled) {
            std::snprintf(lbl, sizeof(lbl), "%s %.0fm%s", n.is_cop ? "警察" : "NPC", n.dist,
                n.has_skeleton ? "" : " [骨骼不可用]");
            DrawTagPill(dl, (x1 + x2) * 0.5f, y2 + 4.0f * g_dpi_scale, lbl, box_col);
        }
    }
}

void RenderWatermark(const gta6::TelemetrySnapshot& snap, const std::string& lock_status, float fg_ratio) {
    if (!g_cfg.show_watermark) return;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();

    char fg_buf[96];
    if (g_scene_available) {
        std::snprintf(fg_buf, sizeof(fg_buf), "DX12 · 骨骼 %zu/%zu · 数据 %.0fms",
            g_scene_skeleton_count, g_scene_npc_count, g_scene_age_ms);
    } else {
        std::snprintf(fg_buf, sizeof(fg_buf), "DX12 · 等待游戏帧数据");
    }

    std::string line = std::string("GTA 6 助手 · ") + fg_buf;
    line += g_cfg.show_menu ? "  |  [Insert/F4] 隐藏菜单" : "  |  [Insert/F4] 呼出菜单";

    if (g_cfg.inf_ammo.load())       line += "  • 无限弹药";
    if (g_cfg.esp_enabled)           line += g_cfg.esp_skeleton ? "  • 骨骼透视" : "  • 方框透视";
    if (g_cfg.magic_bullet_enabled)  line += "  • 骨骼追踪(" + lock_status + ")";
    if (g_cfg.god_mode.load())       line += "  • 无敌";
    if (g_cfg.never_wanted.load())   line += "  • 永不通缉";
    if (g_cfg.lock_no_workout_cooldown) line += "  • 免锻炼冷却";

    ImVec2 tsz = ImGui::CalcTextSize(line.c_str());
    float pad_x = 12.f * g_dpi_scale;
    float pad_y = 7.f * g_dpi_scale;
    ImVec2 p0(18.f * g_dpi_scale, 16.f * g_dpi_scale);
    ImVec2 p1(p0.x + tsz.x + pad_x * 2.f + 10.f * g_dpi_scale, p0.y + tsz.y + pad_y * 2.f);

    dl->AddRectFilled(p0, p1, IM_COL32(11, 15, 24, 220), 8.f * g_dpi_scale);
    dl->AddRect(p0, p1, IM_COL32(68, 130, 235, 115), 8.f * g_dpi_scale, 0, 1.0f);
    ImU32 dot_col = (snap.connected && snap.bullet_hook_ok) ? IM_COL32(34, 197, 94, 255) : IM_COL32(245, 158, 11, 255);
    dl->AddCircleFilled(ImVec2(p0.x + pad_x, (p0.y + p1.y) * 0.5f), 4.2f * g_dpi_scale, dot_col, 16);
    dl->AddText(ImVec2(p0.x + pad_x + 10.f * g_dpi_scale, p0.y + pad_y), IM_COL32(236, 244, 255, 255), line.c_str());
}

void RenderMenuUI(const gta6::TelemetrySnapshot& snap, const std::string& lock_status, float fg_ratio, float applied_delay) {
    ImGui::SetNextWindowSize(ImVec2(890.f * g_dpi_scale, 625.f * g_dpi_scale), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(90.f * g_dpi_scale, 75.f * g_dpi_scale), ImGuiCond_FirstUseEver);

    ImGuiWindowFlags wflags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar;
    if (!ImGui::Begin("##GTA6AssistantDX12Main", nullptr, wflags)) {
        ImGui::End();
        return;
    }

    const float side_w = 205.f * g_dpi_scale;
    ImGui::BeginChild("##Sidebar", ImVec2(side_w, 0), true);
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.38f, 0.72f, 1.0f, 1.0f));
        ImGui::TextUnformatted("GTA 6 全能助手");
        ImGui::PopStyleColor();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.36f, 0.88f, 0.62f, 1.0f));
        ImGui::TextUnformatted("DX12 原生同帧 · 骨骼版");
        ImGui::PopStyleColor();
        ImGui::TextDisabled("worldsmith by worldsmithh");
        ImGui::TextDisabled("Kerosene / Dear ImGui");

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        if (snap.connected) {
            ImGui::TextColored(ImVec4(0.20f, 0.86f, 0.48f, 1.0f), "● DX12 已同步 (PID %lu)", snap.pid);
            ImGui::TextDisabled("HP %.0f/%.0f | %d星 | %02d:%02d", snap.hp_cur, snap.hp_max, snap.wanted_stars, snap.clock_h, snap.clock_m);
        } else {
            ImGui::TextColored(ImVec4(0.98f, 0.68f, 0.18f, 1.0f), "● 正在初始化游戏镜像...");
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        const char* tabs[6] = {
            "  道德值与感情",
            "  体能锻炼与体型",
            "  骨骼追踪与弹药",
            "  3D骨骼同帧透视",
            "  无敌 / 通缉 / 金钱",
            "  坐标收藏与瞬移"
        };
        for (int i = 0; i < 6; ++i) {
            bool active = (g_cfg.nav_tab == i);
            if (active) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.44f, 0.88f, 0.92f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.50f, 0.95f, 1.00f));
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.11f, 0.15f, 0.22f, 0.65f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.17f, 0.23f, 0.34f, 0.90f));
            }
            ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.06f, 0.5f));
            if (ImGui::Button(tabs[i], ImVec2(-1.f, 34.f * g_dpi_scale))) {
                g_cfg.nav_tab = i;
            }
            ImGui::PopStyleVar();
            ImGui::PopStyleColor(2);
        }

        ImGui::Dummy(ImVec2(0, std::max(6.f, ImGui::GetContentRegionAvail().y - 98.f * g_dpi_scale)));
        ToggleSwitch("左上角状态栏", &g_cfg.show_watermark);
        if (AccentButton("返回游戏 (Insert / F4)", ImVec2(-1.f, 32.f * g_dpi_scale))) {
            g_cfg.show_menu = false;
            if (g_game_hwnd) {
                PostMessageW(g_game_hwnd, kMsgSyncMenuState, 0, 0);
            }
        }
        if (ImGui::Button("关闭全部开关", ImVec2(-1.f, 28.f * g_dpi_scale))) {
            g_cfg.magic_bullet_enabled = false;
            g_cfg.esp_enabled = false;
            g_cfg.lock_jason = false;
            g_cfg.lock_lucia = false;
            g_cfg.lock_rel_max = false;
            g_cfg.lock_no_workout_cooldown = false;
            g_cfg.inf_ammo.store(false);
            g_cfg.god_mode.store(false);
            g_cfg.never_wanted.store(false);
            g_cfg.unlock_wallet_cap = false;
            TrajectoryAndFrameSync::instance().set_redirect_enabled(false);
            EnqueueAction([](gta6::GameEngine& m) {
                m.set_infinite_ammo(false);
                m.set_god_mode(false);
                m.set_never_wanted(false);
                m.set_wallet_cap_unlocked(false);
            });
            PushToast("已关闭开关；已写入的金钱、体能、道德和位置数值保持不变");
        }
    }
    ImGui::EndChild();

    ImGui::SameLine();

    ImGui::BeginChild("##ContentArea", ImVec2(0, 0), false);
    {
        ImGui::BeginChild("##Banner", ImVec2(0, 36.f * g_dpi_scale), true, ImGuiWindowFlags_NoScrollbar);
        if (g_toast_timer > 0.f) {
            g_toast_timer -= ImGui::GetIO().DeltaTime;
            ImGui::TextColored(ImVec4(0.35f, 0.78f, 1.0f, 1.0f), "%s", g_toast_msg.c_str());
        } else {
            ImGui::TextDisabled("快捷键: Insert/F4 菜单 | Alt+1 弹药 | Alt+2 透视 | Alt+3 追踪 | Alt+4 无敌 | Alt+5 免通缉 | Alt+6 消星 | Alt+7 解锻炼冷却");
        }
        ImGui::EndChild();

        // === TAB 0: MORALITY & RELATIONSHIP ===
        if (g_cfg.nav_tab == 0) {
            ImGui::BeginChild("##DualQuick", ImVec2(0, 82.f * g_dpi_scale), true);
            ImGui::TextColored(ImVec4(0.45f, 0.76f, 1.0f, 1.0f), "双主角一键道德洗白（好结局保护）");
            if (AccentButton("一键双人设为 1档亮黄 (职业老手)", ImVec2(215.f * g_dpi_scale, 0), IM_COL32(210, 150, 16, 240))) {
                g_cfg.locked_jason_val = g_cfg.locked_lucia_val = 4.0f;
                g_cfg.locked_jason_cond = g_cfg.locked_lucia_cond = 0;
                EnqueueAction([](gta6::GameEngine& m) {
                    m.set_morality(gta6::LEAD_JASON, 4.0f, 0);
                    m.set_morality(gta6::LEAD_LUCIA, 4.0f, 0);
                });
                PushToast("已将杰森与露西娅同步设为【1档亮黄 · 职业老手】");
            }
            ImGui::SameLine();
            if (AccentButton("一键双人设为 2档橙色 (默认好结局档)", ImVec2(225.f * g_dpi_scale, 0), IM_COL32(215, 98, 22, 240))) {
                g_cfg.locked_jason_val = g_cfg.locked_lucia_val = -16.0f;
                g_cfg.locked_jason_cond = g_cfg.locked_lucia_cond = 0;
                EnqueueAction([](gta6::GameEngine& m) {
                    m.set_morality(gta6::LEAD_JASON, -16.0f, 0);
                    m.set_morality(gta6::LEAD_LUCIA, -16.0f, 0);
                });
                PushToast("已将杰森与露西娅同步设为【2档橙色 · 冷酷惯犯】");
            }
            ImGui::SameLine();
            if (ImGui::Button("解除双人黑化碎裂锁", ImVec2(-1.f, 0))) {
                EnqueueAction([](gta6::GameEngine& m) {
                    m.unlock_shatter(gta6::LEAD_JASON);
                    m.unlock_shatter(gta6::LEAD_LUCIA);
                });
                PushToast("已解除双主角第 5 档永久黑化碎裂锁定");
            }
            ImGui::EndChild();

            struct Preset { const char* btn; float val; int cond; };
            static const Preset presets[5] = {
                { "1档 亮黄·职业老手",  4.0f, 0 },
                { "2档 橙色·冷酷惯犯", -16.0f, 0 },
                { "3档 紫色·暴力狂徒", -56.0f, 0 },
                { "4档 浅灰·失控疯子", -86.0f, 0 },
                { "5档 深黑·无可救药", -95.0f, 3 },
            };

            auto draw_char_card = [&](const char* id, const char* title, uint32_t lead, float cur_val, int cur_cond, bool& lock_flag, float& lock_v, int& lock_c) {
                ImGui::BeginChild(id, ImVec2(0, 128.f * g_dpi_scale), true);
                int tidx = gta6::morality_tier_index(cur_val, cur_cond);
                ImVec4 tcol = ImGui::ColorConvertU32ToFloat4(MoralityTierColor(tidx));
                ImGui::Text("%s", title);
                ImGui::SameLine();
                ImGui::TextColored(tcol, "  [%s]   (分值: %+.2f | 碎裂码: %d)", gta6::morality_tier_name(cur_val, cur_cond), cur_val, cur_cond);

                for (int i = 0; i < 5; ++i) {
                    if (i > 0) ImGui::SameLine();
                    if (ImGui::Button(presets[i].btn, ImVec2(114.f * g_dpi_scale, 0))) {
                        float v = presets[i].val;
                        int c = presets[i].cond;
                        lock_v = v; lock_c = c;
                        EnqueueAction([lead, v, c](gta6::GameEngine& m) { m.set_morality(lead, v, c); });
                        PushToast(std::string(title) + " 已切换至 " + presets[i].btn);
                    }
                }

                ImGui::Spacing();
                ToggleSwitch("锁定当前设定的道德档位（交火不掉档）", &lock_flag);
                ImGui::SameLine(340.f * g_dpi_scale);
                if (ImGui::Button("单独解除永久黑化碎裂锁", ImVec2(-1.f, 0))) {
                    lock_c = 0;
                    EnqueueAction([lead](gta6::GameEngine& m) { m.unlock_shatter(lead); });
                    PushToast(std::string("已解除 ") + title + " 的黑化碎裂锁");
                }
                ImGui::EndChild();
            };

            draw_char_card("##JasonCard", "杰森 (Jason)", gta6::LEAD_JASON, snap.jason_val, snap.jason_cond, g_cfg.lock_jason, g_cfg.locked_jason_val, g_cfg.locked_jason_cond);
            draw_char_card("##LuciaCard", "露西娅 (Lucia)", gta6::LEAD_LUCIA, snap.lucia_val, snap.lucia_cond, g_cfg.lock_lucia, g_cfg.locked_lucia_val, g_cfg.locked_lucia_cond);

            ImGui::BeginChild("##RelCard", ImVec2(0, 118.f * g_dpi_scale), true);
            ImGui::Text("两人感情值 (中间爱心)");
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.42f, 0.62f, 1.0f), "  [%s · %d/100]", gta6::relationship_stage_name(snap.rel_state), snap.rel_val);

            struct RelPreset { const char* lbl; int st; int val; };
            static const RelPreset rpresets[4] = {
                { "3档 · 烈焰热恋 (满级)", 3, 100 },
                { "2档 · 疯狂热恋", 2, 70 },
                { "1档 · 犯罪搭档", 1, 35 },
                { "0档 · 濒临破裂", 0, 5 },
            };
            for (int i = 0; i < 4; ++i) {
                if (i > 0) ImGui::SameLine();
                bool clicked = (i == 0)
                    ? AccentButton(rpresets[i].lbl, ImVec2(143.f * g_dpi_scale, 0), IM_COL32(225, 48, 108, 240))
                    : ImGui::Button(rpresets[i].lbl, ImVec2(143.f * g_dpi_scale, 0));
                if (clicked) {
                    int s = rpresets[i].st, v = rpresets[i].val;
                    EnqueueAction([s, v](gta6::GameEngine& m) { m.set_relationship(s, v); });
                    PushToast(std::string("感情状态已设为: ") + rpresets[i].lbl);
                }
            }
            ImGui::Spacing();
            ToggleSwitch("始终锁定满级【3档 · 烈焰热恋 (100/100)】", &g_cfg.lock_rel_max);
            ImGui::EndChild();
        }

        // === TAB 1: FITNESS (力量训练 / 有氧运动 / 专注力 / 身体&营养) & WORKOUT COOLDOWNS ===
        else if (g_cfg.nav_tab == 1) {
            ImGui::BeginChild("##FitnessScroll", ImVec2(0, 0), false);

            int who = (g_cfg.fitness_char_sel == 0)
                ? std::clamp(snap.active_protag, 0, 1)
                : (g_cfg.fitness_char_sel - 1);
            uint32_t target_lead = (who == 0) ? gta6::LEAD_JASON : gta6::LEAD_LUCIA;
            const char* target_name = (who == 0) ? "杰森 (Jason)" : "露西娅 (Lucia)";
            const gta6::ProtagonistFitnessInfo& fi = snap.fitness[who];

            static double s_last_edit_t[2][4]{};
            static double s_last_send_t[2][4]{};
            static bool   s_slider_active[2][4]{};
            const double  ui_now = ImGui::GetTime();

            const int live_vals[4] = { fi.strength, fi.cardio, fi.focus, fi.body };
            if (fi.valid && !g_cfg.fit_slider_init[who]) {
                for (int c = 0; c < 4; ++c) g_cfg.fit_slider[who][c] = live_vals[c];
                g_cfg.fit_slider_init[who] = true;
            }

            // Top Control Card: Character Selector, One-Click Max, and Workout Cooldown Clear/Lock
            ImGui::BeginChild("##FitTopCard", ImVec2(0, 96.f * g_dpi_scale), true);
            {
                char auto_lbl[64];
                std::snprintf(auto_lbl, sizeof(auto_lbl), "当前操控 (%s)", snap.active_protag == 1 ? "露西娅" : "杰森");
                ImGui::TextColored(ImVec4(0.45f, 0.78f, 1.0f, 1.0f), "调节对象:");
                ImGui::SameLine();
                ImGui::RadioButton(auto_lbl, &g_cfg.fitness_char_sel, 0);
                ImGui::SameLine();
                ImGui::RadioButton("杰森 (Jason)", &g_cfg.fitness_char_sel, 1);
                ImGui::SameLine();
                ImGui::RadioButton("露西娅 (Lucia)", &g_cfg.fitness_char_sel, 2);

                ImGui::SameLine();
                if (AccentButton("当前角色四项全满", ImVec2(126.f * g_dpi_scale, 0), IM_COL32(142, 68, 225, 240))) {
                    for (int c = 0; c < 4; ++c) {
                        g_cfg.fit_slider[who][c] = 100;
                        s_last_edit_t[who][c] = ui_now;
                        DispatchFitnessCategoryWrite(target_lead, c, 100);
                    }
                    PushToast(std::string(target_name) + " 的力量 / 有氧 / 专注力 / 身体&营养 已全部设为 4/4 满级 (100)");
                }
                ImGui::SameLine();
                if (ImGui::Button("双人全满", ImVec2(-1.f, 0))) {
                    for (int p = 0; p < 2; ++p) {
                        uint32_t lh = (p == 0) ? gta6::LEAD_JASON : gta6::LEAD_LUCIA;
                        for (int c = 0; c < 4; ++c) {
                            g_cfg.fit_slider[p][c] = 100;
                            s_last_edit_t[p][c] = ui_now;
                            DispatchFitnessCategoryWrite(lh, c, 100);
                        }
                    }
                    PushToast("杰森与露西娅双主角全部体能与体型已设为 4/4 满级 (100)");
                }

                // Second row: Workout Cooldown ("锻炼结束 · 休息并恢复") controls
                if (AccentButton("立即解除“锻炼结束 · 休息并恢复”冷却 [Alt+7]", ImVec2(288.f * g_dpi_scale, 0), IM_COL32(18, 165, 132, 245))) {
                    EnqueueAction([](gta6::GameEngine& m) {
                        m.clear_workout_cooldowns(0, gta6::LEAD_JASON);
                        m.clear_workout_cooldowns(1, gta6::LEAD_LUCIA);
                    });
                    PushToast("已立即解除双主角“锻炼结束 · 休息并恢复”冷却，可继续连续锻炼");
                }
                ImGui::SameLine();
                ToggleSwitch("锁定零锻炼冷却 (无限连续锻炼)", &g_cfg.lock_no_workout_cooldown);
                ImGui::SameLine();
                if (ImGui::Button("时间+12h", ImVec2(-1.f, 0))) {
                    if (TrajectoryAndFrameSync::instance().frame_hook_active()) {
                        EnqueueGameThreadAction([](gta6::GameEngine& m) { m.advance_clock_hours_gt(12); });
                        PushToast("已将游戏内时间快进 +12 小时");
                    } else {
                        PushToast("正在等待游戏主线程同步，请稍后再试");
                    }
                }
            }
            ImGui::EndChild();

            auto draw_workout_card = [&](
                int cat_idx,
                const char* card_id,
                const char* title,
                const char* effect_desc,
                const ImVec4& accent_col,
                ImU32 active_btn_col,
                int cur_rank,
                int cd_sec
            ) {
                ImGui::BeginChild(card_id, ImVec2(0, 96.f * g_dpi_scale), true);
                int cur_tier = gta6::fitness_rank_to_tier(cur_rank);
                ImGui::TextColored(accent_col, "%s", title);
                ImGui::SameLine();
                ImGui::Text("  等级 %d/4  (%d/100)", cur_tier, cur_rank);
                ImGui::SameLine();
                ImGui::TextDisabled("· %s", effect_desc);

                if (cd_sec > 0) {
                    int rem_h = cd_sec / 3600;
                    int rem_m = (cd_sec % 3600) / 60;
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(1.0f, 0.68f, 0.22f, 1.0f),
                        "  [锻炼结束·休息并恢复 剩%d小时%02d分]", rem_h, rem_m);
                    ImGui::SameLine();
                    char clr_id[32];
                    std::snprintf(clr_id, sizeof(clr_id), "解除##cd%d", cat_idx);
                    if (ImGui::SmallButton(clr_id)) {
                        EnqueueAction([who, target_lead](gta6::GameEngine& m) {
                            m.clear_workout_cooldowns(who, target_lead);
                        });
                        PushToast(std::string("已解除 ") + target_name + " 的锻炼休息冷却");
                    }
                } else {
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(0.24f, 0.90f, 0.56f, 1.0f), "  [● 可正常锻炼]");
                }

                static const char* kTierBtns[4] = { "等级 1/4", "等级 2/4", "等级 3/4", "等级 4/4 满级" };
                for (int t = 1; t <= 4; ++t) {
                    if (t > 1) ImGui::SameLine();
                    char bid[48];
                    std::snprintf(bid, sizeof(bid), "%s##fit_%d_%d", kTierBtns[t - 1], cat_idx, t);
                    float bw = (t == 4 ? 104.f : 76.f) * g_dpi_scale;
                    bool clicked = (cur_tier == t)
                        ? AccentButton(bid, ImVec2(bw, 0), active_btn_col)
                        : ImGui::Button(bid, ImVec2(bw, 0));
                    if (clicked) {
                        int nr = gta6::fitness_tier_to_rank(t);
                        g_cfg.fit_slider[who][cat_idx] = nr;
                        s_last_edit_t[who][cat_idx] = ui_now;
                        DispatchFitnessCategoryWrite(target_lead, cat_idx, nr);
                        PushToast(std::string(target_name) + " " + title + " 已设为 " + kTierBtns[t - 1] + " (" + std::to_string(nr) + "/100)");
                    }
                }

                if (fi.valid && !s_slider_active[who][cat_idx] && (ui_now - s_last_edit_t[who][cat_idx] > 0.45)) {
                    g_cfg.fit_slider[who][cat_idx] = cur_rank;
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(-1.f);
                char sid[32];
                std::snprintf(sid, sizeof(sid), "##fslider_%d", cat_idx);
                bool changed = ImGui::SliderInt(sid, &g_cfg.fit_slider[who][cat_idx], 25, 100, "精确值 %d / 100");
                bool active  = ImGui::IsItemActive();
                s_slider_active[who][cat_idx] = active;
                if (active || changed) {
                    s_last_edit_t[who][cat_idx] = ui_now;
                }
                if ((changed && (ui_now - s_last_send_t[who][cat_idx] > 0.08)) || ImGui::IsItemDeactivatedAfterEdit()) {
                    s_last_send_t[who][cat_idx] = ui_now;
                    DispatchFitnessCategoryWrite(target_lead, cat_idx, g_cfg.fit_slider[who][cat_idx]);
                }
                ImGui::EndChild();
            };

            draw_workout_card(
                0, "##FitStrength", "♥ 力量训练", "永久提高最大生命上限与近战爆发",
                ImVec4(1.00f, 0.46f, 0.66f, 1.0f), IM_COL32(218, 62, 118, 240),
                fi.strength, fi.strength_cd_sec
            );
            draw_workout_card(
                1, "##FitCardio", "⚡ 有氧运动", "永久提高冲刺游泳耐力上限",
                ImVec4(0.24f, 0.91f, 0.80f, 1.0f), IM_COL32(22, 168, 148, 240),
                fi.cardio, fi.cardio_cd_sec
            );
            draw_workout_card(
                2, "##FitFocus", "◉ 专注力", "延长特殊专注技能持续时长",
                ImVec4(0.70f, 0.48f, 1.00f, 1.0f), IM_COL32(128, 72, 225, 240),
                fi.focus, fi.focus_cd_sec
            );

            // Card 4: Body & Nutrition (身体&营养 10..100)
            ImGui::BeginChild("##FitBody", ImVec2(0, 96.f * g_dpi_scale), true);
            {
                ImGui::TextColored(ImVec4(0.98f, 0.76f, 0.28f, 1.0f), "★ 身体&营养");
                ImGui::SameLine();
                ImGui::Text("  当前: %d/100  [%s]", fi.body, gta6::body_nutrition_stage_name(fi.body));
                ImGui::SameLine();
                ImGui::TextDisabled("· 控制角色肌肉线条、体型维度与营养状态");

                struct BodyPreset { const char* lbl; int val; };
                static const BodyPreset bpresets[4] = {
                    { "偏瘦 30", 30 },
                    { "标准 55", 55 },
                    { "健美 80", 80 },
                    { "巅峰 100", 100 },
                };
                for (int i = 0; i < 4; ++i) {
                    if (i > 0) ImGui::SameLine();
                    float bw = (i == 3 ? 92.f : 78.f) * g_dpi_scale;
                    bool near_cur = std::abs(fi.body - bpresets[i].val) <= 6;
                    bool clicked = near_cur
                        ? AccentButton(bpresets[i].lbl, ImVec2(bw, 0), IM_COL32(205, 138, 24, 240))
                        : ImGui::Button(bpresets[i].lbl, ImVec2(bw, 0));
                    if (clicked) {
                        int nr = bpresets[i].val;
                        g_cfg.fit_slider[who][3] = nr;
                        s_last_edit_t[who][3] = ui_now;
                        DispatchFitnessCategoryWrite(target_lead, 3, nr);
                        PushToast(std::string(target_name) + " 身体&营养已设为 " + std::to_string(nr) + "/100");
                    }
                }

                if (fi.valid && !s_slider_active[who][3] && (ui_now - s_last_edit_t[who][3] > 0.45)) {
                    g_cfg.fit_slider[who][3] = fi.body;
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(-1.f);
                bool changed = ImGui::SliderInt("##fslider_3", &g_cfg.fit_slider[who][3], 10, 100, "精确值 %d / 100");
                bool active  = ImGui::IsItemActive();
                s_slider_active[who][3] = active;
                if (active || changed) {
                    s_last_edit_t[who][3] = ui_now;
                }
                if ((changed && (ui_now - s_last_send_t[who][3] > 0.08)) || ImGui::IsItemDeactivatedAfterEdit()) {
                    s_last_send_t[who][3] = ui_now;
                    DispatchFitnessCategoryWrite(target_lead, 3, g_cfg.fit_slider[who][3]);
                }
            }
            ImGui::EndChild();

            ImGui::TextDisabled("提示：若游戏内手机正停留在【健身】页面，按 Ctrl 返回上一页再点进【健身】即可立即刷新手机圆环与冷却文字。");
            ImGui::EndChild();
        }

        // === TAB 2: BONE-POINT TRAJECTORY TRACKING & INFINITE AMMO ===
        else if (g_cfg.nav_tab == 2) {
            ImGui::BeginChild("##AmmoCard", ImVec2(0, 88.f * g_dpi_scale), true);
            ImGui::TextColored(ImVec4(0.45f, 0.76f, 1.0f, 1.0f), "武器弹药强化");
            bool ammo_b = g_cfg.inf_ammo.load();
            if (ToggleSwitch("开启不消耗子弹 & 弹匣免换弹   [快捷键 Alt + 1]", &ammo_b)) {
                g_cfg.inf_ammo.store(ammo_b);
                EnqueueAction([ammo_b](gta6::GameEngine& m) { m.set_infinite_ammo(ammo_b); });
                PushToast(ammo_b ? "已开启：不消耗子弹 & 免换弹" : "已关闭：恢复原版弹药消耗");
            }
            ImGui::TextDisabled("直接控制引擎原生无限弹匣与备弹标志位，随时开关。");
            ImGui::EndChild();

            ImGui::BeginChild("##MagicBulletCard", ImVec2(0, 0), true);
            auto& hook_mgr = TrajectoryAndFrameSync::instance();
            ImGui::TextColored(ImVec4(1.0f, 0.42f, 0.55f, 1.0f), "骨骼点弹道追踪");
            ImGui::SameLine();
            ImGui::TextDisabled("  锁定: %s  |  已处理弹道: %llu 发",
                lock_status.c_str(), static_cast<unsigned long long>(hook_mgr.redirected_shots()));

            if (snap.bullet_hook_ok) {
                ImGui::TextColored(ImVec4(0.24f, 0.88f, 0.52f, 1.0f), "● 弹道回调已连接；仅使用读取成功的骨骼节点");
            } else {
                ImGui::TextColored(ImVec4(0.98f, 0.70f, 0.20f, 1.0f), "● 正在等待游戏载入武器系统...");
            }

            if (ToggleSwitch("开启骨骼点弹道追踪   [Alt + 3]", &g_cfg.magic_bullet_enabled)) {
                hook_mgr.set_redirect_enabled(g_cfg.magic_bullet_enabled);
            }
            ToggleSwitch("仅追踪警察（排除同伴及不可伤害角色）", &g_cfg.track_cops_only);
            ToggleSwitch("掩体判断（只锁定露出的部位）", &g_cfg.track_cover);
            ImGui::TextDisabled("遮挡或检测未完成时不锁定；开枪时会再次检查枪口前方。");
            ImGui::TextDisabled("骨骼：亮绿为已确认露出，暗色为遮挡或尚未确认。");
            ToggleSwitch("移动目标预判（普通子弹）", &g_cfg.predict_motion);
            ToggleSwitch("绘制开火发光弹道轨迹线", &g_cfg.draw_bullet_tracer);

            ImGui::Spacing();
            ImGui::TextUnformatted("索敌范围模式:");
            ImGui::SameLine();
            ImGui::RadioButton("FOV 圈内任意骨骼入圈即锁 (推荐)", &g_cfg.target_select_mode, 0);
            ImGui::SameLine();
            ImGui::RadioButton("360° 全向自动索敌", &g_cfg.target_select_mode, 1);

            ImGui::TextUnformatted("追踪骨骼关节:");
            ImGui::RadioButton("头骨节点 (SKEL_Head · 爆头)", &g_cfg.aim_bone_choice, 0);
            ImGui::SameLine();
            ImGui::RadioButton("最近准星骨骼点 (全身17关节指哪锁哪)", &g_cfg.aim_bone_choice, 1);
            ImGui::RadioButton("颈椎节点 (SKEL_Neck0)", &g_cfg.aim_bone_choice, 2);
            ImGui::SameLine();
            ImGui::RadioButton("上胸脊柱 (SKEL_Spine3)", &g_cfg.aim_bone_choice, 3);
            ImGui::SameLine();
            ImGui::RadioButton("腰腹盆骨 (SKEL_Pelvis)", &g_cfg.aim_bone_choice, 4);

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            if (g_cfg.target_select_mode == 0) {
                ImGui::SliderFloat("骨骼索敌圈半径 (FOV)", &g_cfg.track_fov_px, 60.0f, 650.0f, "%.0f px");
            }
            ImGui::SliderFloat("最大追踪与扫描距离", &g_cfg.esp_range, 40.0f, 350.0f, "%.0f 米");
            ImGui::EndChild();
        }

        // === TAB 3: DX12 NATIVE SWAPCHAIN 17-BONE SKELETON ESP ===
        else if (g_cfg.nav_tab == 3) {
            ImGui::BeginChild("##EspCard", ImVec2(0, 0), true);
            ImGui::TextColored(ImVec4(0.35f, 0.85f, 0.98f, 1.0f), "DX12 原生交换链同帧直绘 · 17 节点完整 3D 骨骼透视");
            ImGui::TextColored(ImVec4(0.24f, 0.88f, 0.52f, 1.0f),
                "● DX12 后备缓冲绘制 | 提交/采样频率比: %.1fx | 手动历史延迟: %.2f 帧",
                fg_ratio, applied_delay);
            ImGui::TextDisabled("骨骼有效: %zu / %zu | 数据年龄: %.1f ms | 本次扫描: %.2f ms",
                g_scene_skeleton_count, g_scene_npc_count, g_scene_age_ms, g_scene_scan_ms);

            ToggleSwitch("开启 NPC / 警察 同帧透视绘制   [快捷键 Alt + 2]", &g_cfg.esp_enabled);
            ToggleSwitch("绘制 17 节点完整三维人体骨骼连线 (Head/Spine/Pelvis/四肢关节)", &g_cfg.esp_skeleton);
            ToggleSwitch("绘制贴合骨骼姿态的战术边界框", &g_cfg.esp_box);

            if (g_cfg.esp_box) {
                ImGui::TextUnformatted("方框样式:");
                ImGui::SameLine();
                ImGui::RadioButton("战术四角框 (推荐)", &g_cfg.esp_box_style, 0);
                ImGui::SameLine();
                ImGui::RadioButton("圆角完整框", &g_cfg.esp_box_style, 1);
                ImGui::SameLine();
                ImGui::Checkbox("方框微光底色", &g_cfg.esp_fill_bg);
            }

            ToggleSwitch("绘制左侧动态渐变生命血条", &g_cfg.esp_hp_bar);
            ToggleSwitch("绘制头骨圆环标记", &g_cfg.esp_head_ring);
            ToggleSwitch("绘制准星 → 当前锁定骨骼节点连线", &g_cfg.esp_snapline);
            ToggleSwitch("同时绘制附近载具标签", &g_cfg.esp_vehicles);
            ToggleSwitch("仅显示人类 NPC（自动过滤飞鸟/老鼠等小动物）", &g_cfg.humans_only);

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            ToggleSwitch("手动调整绘制延迟（默认关闭）", &g_cfg.esp_auto_fg_sync);
            if (g_cfg.esp_auto_fg_sync) {
                ImGui::SliderFloat("历史帧延迟", &g_cfg.esp_delay_offset_frames, 0.0f, 3.0f, "%.2f 帧");
            }
            ImGui::SliderFloat("最大绘制距离", &g_cfg.esp_range, 40.0f, 350.0f, "%.0f 米");
            ImGui::EndChild();
        }

        // === TAB 4: SURVIVAL, WANTED & MONEY ===
        else if (g_cfg.nav_tab == 4) {
            ImGui::BeginChild("##SurvCard", ImVec2(0, 150.f * g_dpi_scale), true);
            ImGui::TextColored(ImVec4(0.30f, 0.88f, 0.55f, 1.0f), "角色生存与警察通缉控制");

            bool god_b = g_cfg.god_mode.load();
            if (ToggleSwitch("开启角色无敌 (全 19 类伤害系数归零免疫)   [Alt + 4]", &god_b)) {
                g_cfg.god_mode.store(god_b);
                EnqueueAction([god_b](gta6::GameEngine& m) { m.set_god_mode(god_b); });
                PushToast(god_b ? "角色无敌：已开启" : "角色无敌：已关闭");
            }

            bool nw_b = g_cfg.never_wanted.load();
            if (ToggleSwitch("开启永不通缉 (锁定最高通缉分值/星级为 0 且免疫热度搜捕)   [Alt + 5]", &nw_b)) {
                g_cfg.never_wanted.store(nw_b);
                DispatchSetNeverWanted(nw_b);
                PushToast(nw_b ? "永不通缉：已开启（星级与热度搜捕全免疫）" : "永不通缉：已恢复原版");
            }

            ImGui::SameLine(460.f * g_dpi_scale);
            if (AccentButton("立即消星 & 清热度识别 [Alt+6]", ImVec2(-1.f, 0))) {
                DispatchClearWanted();
                PushToast("已立即清除当前通缉星级、热度搜索区与身份识别");
            }
            ImGui::EndChild();

            ImGui::BeginChild("##MoneyCard", ImVec2(0, 0), true);
            ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.25f, 1.0f), "随身钱包现金 & 元交银行 (BuckMe Bank)");
            ImGui::Text("随身钱包 A: $%lld    |    随身钱包 B: $%lld    |    元交活期存款: $%lld",
                static_cast<long long>(snap.wallet_a),
                static_cast<long long>(snap.wallet_b),
                static_cast<long long>(snap.bank));
            const bool fam_full = (snap.family_savings >= 2'000'000LL);
            ImGui::TextColored(
                fam_full ? ImVec4(0.25f, 0.92f, 0.52f, 1.0f) : ImVec4(0.98f, 0.68f, 0.28f, 1.0f),
                "元交：家庭储蓄（完美结局目标）: $%lld / $2,000,000 %s",
                static_cast<long long>(snap.family_savings),
                fam_full ? "（已满额 · 达成真结局要求）" : "（原版上限 $2,000,000，请在手机元交 App 转入补满）");

            ImGui::Spacing();
            if (ToggleSwitch("解除随身钱包 $20,000 默认携带上限", &g_cfg.unlock_wallet_cap)) {
                bool u = g_cfg.unlock_wallet_cap;
                EnqueueAction([u](gta6::GameEngine& m) { m.set_wallet_cap_unlocked(u); });
                PushToast(u ? "已解除随身钱包 $20,000 携带上限" : "已恢复随身钱包 $20,000 上限");
            }

            ImGui::Spacing();
            if (ImGui::Button("双人钱包设满 $20,000")) {
                EnqueueAction([](gta6::GameEngine& m) {
                    m.set_wallet_cash(0, 20000);
                    m.set_wallet_cash(1, 20000);
                });
                PushToast("已将双主角随身钱包现金均设为原版上限 $20,000");
            }
            ImGui::SameLine();
            if (ImGui::Button("元交活期 +$100,000")) {
                int64_t target = snap.bank + 100000;
                EnqueueAction([target](gta6::GameEngine& m) { m.set_bank_balance(target); });
                PushToast("元交活期已增加 $100,000");
            }
            ImGui::SameLine();
            if (AccentButton("设为原版满额 $2,000,000")) {
                EnqueueAction([](gta6::GameEngine& m) { m.set_bank_balance(2000000); });
                PushToast("元交活期余额已设为原版铂金上限 $2,000,000");
            }
            ImGui::SameLine();
            if (ImGui::Button("元交活期 +$1,000,000")) {
                int64_t target = snap.bank + 1000000;
                EnqueueAction([target](gta6::GameEngine& m) { m.set_bank_balance(target); });
                PushToast("元交活期已增加 $1,000,000");
            }

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::SetNextItemWidth(200.f * g_dpi_scale);
            ImGui::InputText("自定义银行金额 ($)", g_cfg.custom_bank_buf, sizeof(g_cfg.custom_bank_buf), ImGuiInputTextFlags_CharsDecimal);
            ImGui::SameLine();
            if (AccentButton("写入元交银行")) {
                int64_t v = std::atoll(g_cfg.custom_bank_buf);
                if (v > 0) {
                    EnqueueAction([v](gta6::GameEngine& m) { m.set_bank_balance(v); });
                    PushToast("已写入自定义元交银行余额");
                }
            }
            ImGui::EndChild();
        }

        // === TAB 5: TELEPORT & BOOKMARKS ===
        else if (g_cfg.nav_tab == 5) {
            ImGui::BeginChild("##TpCard", ImVec2(0, 0), true);
            ImGui::TextColored(ImVec4(0.55f, 0.78f, 1.0f, 1.0f), "实时世界坐标与收藏夹瞬移");
            ImGui::Text("当前三维世界坐标:   X = %.2f     Y = %.2f     Z = %.2f",
                snap.player_pos.x, snap.player_pos.y, snap.player_pos.z);

            ImGui::Spacing();
            ImGui::SetNextItemWidth(220.f * g_dpi_scale);
            ImGui::InputText("##BMName", g_cfg.bm_name_buf, sizeof(g_cfg.bm_name_buf));
            ImGui::SameLine();
            if (ImGui::Button("保存当前位置")) {
                if (snap.connected) {
                    std::string nm = g_cfg.bm_name_buf[0] ? g_cfg.bm_name_buf : "收藏位置";
                    g_bookmarks.push_back({ nm, snap.player_pos.x, snap.player_pos.y, snap.player_pos.z });
                    SaveBookmarks();
                    g_cfg.selected_bm = static_cast<int>(g_bookmarks.size()) - 1;
                    PushToast("已保存收藏点: " + nm);
                }
            }
            ImGui::SameLine();
            if (AccentButton("瞬移到选中收藏点")) {
                if (g_cfg.selected_bm >= 0 && g_cfg.selected_bm < static_cast<int>(g_bookmarks.size())) {
                    auto bm = g_bookmarks[g_cfg.selected_bm];
                    if (TrajectoryAndFrameSync::instance().frame_hook_active()) {
                        EnqueueGameThreadAction([bm](gta6::GameEngine& m) {
                            m.teleport_player_gt(bm.x, bm.y, bm.z + 0.55f);
                        });
                    } else {
                        EnqueueAction([bm](gta6::GameEngine& m) {
                            uint64_t ped = m.get_player_ped();
                            if (ped) m.set_world_pos_direct(ped, bm.x, bm.y, bm.z + 0.55f);
                        });
                    }
                    PushToast("已瞬移至: " + bm.name);
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("删除选中")) {
                if (g_cfg.selected_bm >= 0 && g_cfg.selected_bm < static_cast<int>(g_bookmarks.size())) {
                    g_bookmarks.erase(g_bookmarks.begin() + g_cfg.selected_bm);
                    SaveBookmarks();
                    g_cfg.selected_bm = std::max(0, g_cfg.selected_bm - 1);
                }
            }

            ImGui::Spacing();
            ImGui::BeginChild("##BMList", ImVec2(0, 0), true);
            for (int i = 0; i < static_cast<int>(g_bookmarks.size()); ++i) {
                char row[160];
                std::snprintf(row, sizeof(row), "%s    (X: %.1f,  Y: %.1f,  Z: %.1f)##bm%d",
                    g_bookmarks[i].name.c_str(), g_bookmarks[i].x, g_bookmarks[i].y, g_bookmarks[i].z, i);
                if (ImGui::Selectable(row, g_cfg.selected_bm == i)) {
                    g_cfg.selected_bm = i;
                }
            }
            ImGui::EndChild();
            ImGui::EndChild();
        }
    }
    ImGui::EndChild();

    ImGui::End();
}

// --- Deadlock-Free Game Window Subclass (std::recursive_mutex + exception guard) ---
LRESULT WINAPI GameSubclassWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WNDPROC orig = g_orig_game_wndproc.load(std::memory_order_acquire);
    if (!orig) return DefWindowProcW(hwnd, msg, wParam, lParam);

    try {
        if (msg == kMsgSyncMenuState) {
            if (wParam != 0) {
                CallWindowProcW(orig, hwnd, WM_KILLFOCUS, 0, 0);
                ClipCursor(nullptr);
                SetCursor(LoadCursor(nullptr, IDC_ARROW));
            } else {
                CallWindowProcW(orig, hwnd, WM_SETFOCUS, 0, 0);
            }
            return 0;
        }
        if (!g_cfg.running.load(std::memory_order_acquire)) {
            return CallWindowProcW(orig, hwnd, msg, wParam, lParam);
        }

        // Always pass Alt+Enter straight to larp.exe so fullscreen/windowed toggle works natively
        if ((msg == WM_SYSKEYDOWN || msg == WM_SYSCHAR || msg == WM_SYSKEYUP) &&
            (wParam == VK_RETURN || wParam == '\r')) {
            return CallWindowProcW(orig, hwnd, msg, wParam, lParam);
        }

        // Queue UI mutations for the render thread; WndProc never races with
        // ImGui controls or the toast string.
        if (msg == WM_KEYDOWN && (wParam == VK_INSERT || wParam == VK_F4) && ((lParam & (1LL << 30)) == 0)) {
            g_pending_hotkeys.fetch_xor(1U, std::memory_order_release);
            return 0;
        }
        if (msg == WM_SYSKEYDOWN && ((lParam & (1LL << 30)) == 0) && wParam >= '1' && wParam <= '7') {
            uint32_t bit = 1U << static_cast<unsigned>(wParam - '0');
            if (wParam == '6' || wParam == '7') g_pending_hotkeys.fetch_or(bit, std::memory_order_release);
            else g_pending_hotkeys.fetch_xor(bit, std::memory_order_release);
            return 0;
        }

        if (g_menu_open.load(std::memory_order_acquire) && g_imgui_ready.load(std::memory_order_acquire)) {
            if (msg != WM_KILLFOCUS && msg != WM_ACTIVATE && msg != WM_ACTIVATEAPP) {
                std::lock_guard<std::recursive_mutex> lk(g_imgui_mtx);
                if (g_imgui_ready.load(std::memory_order_acquire) && ImGui::GetCurrentContext()) {
                    ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);
                }
            }

            switch (msg) {
                case WM_INPUT:
                    return DefWindowProcW(hwnd, msg, wParam, lParam);
                case WM_SETCURSOR:
                    if (LOWORD(lParam) == HTCLIENT) {
                        SetCursor(LoadCursor(nullptr, IDC_ARROW));
                        return TRUE;
                    }
                    break;
                case WM_MOUSEMOVE:
                case WM_LBUTTONDOWN:
                case WM_LBUTTONUP:
                case WM_LBUTTONDBLCLK:
                case WM_RBUTTONDOWN:
                case WM_RBUTTONUP:
                case WM_RBUTTONDBLCLK:
                case WM_MBUTTONDOWN:
                case WM_MBUTTONUP:
                case WM_MBUTTONDBLCLK:
                case WM_XBUTTONDOWN:
                case WM_XBUTTONUP:
                case WM_MOUSEWHEEL:
                case WM_MOUSEHWHEEL:
                    ClipCursor(nullptr);
                    return 0;
                case WM_KEYDOWN:
                case WM_KEYUP:
                case WM_CHAR:
                    if (g_imgui_want_kbd.load(std::memory_order_relaxed)) {
                        return 0;
                    }
                    break;
            }
        }
    } catch (...) {
        // Never allow any C++ exception to cross Win32 WndProc ABI boundary
    }

    return CallWindowProcW(orig, hwnd, msg, wParam, lParam);
}

void EnsureGameWindowSubclass(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || g_subclassed_hwnd == hwnd) return;
    if (g_subclassed_hwnd && g_orig_game_wndproc && IsWindow(g_subclassed_hwnd)) {
        if (reinterpret_cast<WNDPROC>(GetWindowLongPtrW(g_subclassed_hwnd, GWLP_WNDPROC)) == &GameSubclassWndProc) {
            SetWindowLongPtrW(g_subclassed_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_orig_game_wndproc.load(std::memory_order_acquire)));
        }
    }
    WNDPROC prev = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&GameSubclassWndProc))
    );
    if (prev && prev != &GameSubclassWndProc) {
        g_orig_game_wndproc = prev;
        g_subclassed_hwnd = hwnd;
    }
}

void RemoveGameWindowSubclass() {
    if (g_subclassed_hwnd && g_orig_game_wndproc && IsWindow(g_subclassed_hwnd)) {
        if (reinterpret_cast<WNDPROC>(GetWindowLongPtrW(g_subclassed_hwnd, GWLP_WNDPROC)) == &GameSubclassWndProc) {
            SetWindowLongPtrW(g_subclassed_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_orig_game_wndproc.load(std::memory_order_acquire)));
        }
    }
    g_subclassed_hwnd = nullptr;
    g_orig_game_wndproc = nullptr;
}

// --- DirectX 12 SwapChain Resource Management ---
bool WaitForDx12GpuIdle() {
    if (!g_d3d12_queue || !g_fence || !g_fence_event) return true;
    if (g_d3d12_device && FAILED(g_d3d12_device->GetDeviceRemovedReason())) return true;
    UINT64 fv = ++g_fence_counter;
    if (FAILED(g_d3d12_queue->Signal(g_fence, fv))) return false;
    if (g_fence->GetCompletedValue() < fv) {
        if (FAILED(g_fence->SetEventOnCompletion(fv, g_fence_event))) return false;
        if (WaitForSingleObject(g_fence_event, 2000) != WAIT_OBJECT_0) return false;
    }
    return g_fence->GetCompletedValue() >= fv;
}

bool ReleaseSwapChainRenderTargets() {
    if (!WaitForDx12GpuIdle()) return false;
    for (UINT i = 0; i < kMaxSwapBuffers; ++i) {
        if (g_frames[i].back_buffer) {
            g_frames[i].back_buffer->Release();
            g_frames[i].back_buffer = nullptr;
        }
        g_frames[i].fence_value = 0;
    }
    if (g_rtv_heap) {
        g_rtv_heap->Release();
        g_rtv_heap = nullptr;
    }
    g_num_backbuffers = 0;
    return true;
}

bool ShutdownDx12Backend() {
    // Never release a command allocator or resource merely because a timeout
    // expired: a healthy GPU may still be using it.
    if (!ReleaseSwapChainRenderTargets()) return false;
    g_imgui_ready.store(false, std::memory_order_release);
    g_dx12_hook_ready.store(false, std::memory_order_release);

    if (ImGui::GetCurrentContext()) {
        ImGuiIO& io = ImGui::GetIO();
        if (io.BackendRendererUserData) ImGui_ImplDX12_Shutdown();
        if (io.BackendPlatformUserData) ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
    }

    for (UINT i = 0; i < kMaxSwapBuffers; ++i) {
        if (g_frames[i].cmd_alloc) {
            g_frames[i].cmd_alloc->Release();
            g_frames[i].cmd_alloc = nullptr;
        }
    }
    if (g_cmd_list) { g_cmd_list->Release(); g_cmd_list = nullptr; }
    if (g_srv_heap) { g_srv_heap->Release(); g_srv_heap = nullptr; }
    if (g_fence) { g_fence->Release(); g_fence = nullptr; }
    if (g_fence_event) { CloseHandle(g_fence_event); g_fence_event = nullptr; }
    if (g_d3d12_queue) { g_d3d12_queue->Release(); g_d3d12_queue = nullptr; }
    if (g_d3d12_device) { g_d3d12_device->Release(); g_d3d12_device = nullptr; }
    g_bound_swapchain = nullptr;
    g_rtv_format = DXGI_FORMAT_UNKNOWN;
    g_fence_counter = 0;
    std::fill(std::begin(g_imgui_frame_fences), std::end(g_imgui_frame_fences), 0);
    g_imgui_submission_index = 0;
    g_gpu_submission_failed = false;
    return true;
}

bool CreateSwapChainRenderTargets(IDXGISwapChain3* sc3) {
    DXGI_SWAP_CHAIN_DESC sd{};
    if (FAILED(sc3->GetDesc(&sd))) return false;
    if (sd.BufferCount == 0 || sd.BufferCount > kMaxSwapBuffers) return false;
    UINT buf_count = sd.BufferCount;
    DXGI_FORMAT rtv_fmt = NormalizeRtvFormat(sd.BufferDesc.Format);

    D3D12_DESCRIPTOR_HEAP_DESC rtv_hd{};
    rtv_hd.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtv_hd.NumDescriptors = buf_count;
    rtv_hd.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    rtv_hd.NodeMask       = 1;
    if (FAILED(g_d3d12_device->CreateDescriptorHeap(&rtv_hd, IID_PPV_ARGS(&g_rtv_heap)))) {
        return false;
    }

    SIZE_T rtv_step = g_d3d12_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_CPU_DESCRIPTOR_HANDLE rtv_ptr = g_rtv_heap->GetCPUDescriptorHandleForHeapStart();

    D3D12_RENDER_TARGET_VIEW_DESC rtv_desc{};
    rtv_desc.Format        = rtv_fmt;
    rtv_desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;

    for (UINT i = 0; i < buf_count; ++i) {
        if (!g_frames[i].cmd_alloc) {
            if (FAILED(g_d3d12_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g_frames[i].cmd_alloc)))) {
                ReleaseSwapChainRenderTargets();
                return false;
            }
        }
        ID3D12Resource* back = nullptr;
        if (FAILED(sc3->GetBuffer(i, IID_PPV_ARGS(&back))) || !back) {
            ReleaseSwapChainRenderTargets();
            return false;
        }
        g_d3d12_device->CreateRenderTargetView(back, &rtv_desc, rtv_ptr);
        g_frames[i].back_buffer = back;
        g_frames[i].rtv_handle  = rtv_ptr;
        g_frames[i].fence_value = 0;
        rtv_ptr.ptr += rtv_step;
    }

    g_num_backbuffers = buf_count;
    return true;
}

bool EnsureDx12Initialized(IDXGISwapChain3* sc3) {
    IDXGISwapChain* cap_sc = nullptr;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> cap_q;
    HWND cap_hwnd = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_sc_bind_mtx);
        cap_sc   = g_captured_sc;
        cap_q    = g_captured_queue;
        cap_hwnd = g_captured_hwnd;
    }
    if (!cap_sc || !cap_q || sc3 != cap_sc) return false;

    DXGI_SWAP_CHAIN_DESC sd{};
    if (FAILED(sc3->GetDesc(&sd))) return false;
    HWND hwnd = sd.OutputWindow ? sd.OutputWindow : cap_hwnd;
    if (!hwnd || !IsWindow(hwnd)) return false;

    DXGI_FORMAT desired_fmt = NormalizeRtvFormat(sd.BufferDesc.Format);

    // Rebuild full backend if SwapChain pointer or RTV format changed
    if (g_gpu_submission_failed) return false;
    if (g_bound_swapchain != cap_sc || g_d3d12_queue != cap_q.Get() ||
        g_game_hwnd != hwnd || g_num_backbuffers != sd.BufferCount ||
        !g_imgui_ready.load(std::memory_order_acquire) ||
        (g_rtv_format != DXGI_FORMAT_UNKNOWN && g_rtv_format != desired_fmt)) {
        if (!ShutdownDx12Backend()) return false;

        ID3D12Device* dev = nullptr;
        if (FAILED(cap_q->GetDevice(IID_PPV_ARGS(&dev))) || !dev) {
            return false;
        }
        g_d3d12_device = dev;
        g_d3d12_queue  = cap_q.Get();
        g_d3d12_queue->AddRef();
        g_bound_swapchain = cap_sc;
        g_rtv_format      = desired_fmt;
        g_game_hwnd       = hwnd;

        D3D12_DESCRIPTOR_HEAP_DESC srv_hd{};
        srv_hd.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        srv_hd.NumDescriptors = 8;
        srv_hd.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (FAILED(g_d3d12_device->CreateDescriptorHeap(&srv_hd, IID_PPV_ARGS(&g_srv_heap)))) {
            ShutdownDx12Backend();
            return false;
        }

        if (FAILED(g_d3d12_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence)))) {
            ShutdownDx12Backend();
            return false;
        }
        g_fence_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!g_fence_event) {
            ShutdownDx12Backend();
            return false;
        }

        if (!CreateSwapChainRenderTargets(sc3)) {
            ShutdownDx12Backend();
            return false;
        }

        if (FAILED(g_d3d12_device->CreateCommandList(
                0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_frames[0].cmd_alloc, nullptr, IID_PPV_ARGS(&g_cmd_list)))) {
            ShutdownDx12Backend();
            return false;
        }
        g_cmd_list->Close();

        UINT dpi = GetDpiForWindow(hwnd);
        if (!dpi) dpi = GetDpiForSystem();
        g_dpi_scale = std::clamp(static_cast<float>(dpi) / 96.0f, 1.0f, 2.25f);

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = g_imgui_ini_file.c_str();

        ImFontConfig fcfg;
        fcfg.OversampleH = 2;
        fcfg.OversampleV = 2;
        const char* font_path = g_font_file.c_str();
        if (!g_font_file.empty()) {
            static ImVector<ImWchar> s_cjk_ranges;
            if (s_cjk_ranges.empty()) {
                ImFontGlyphRangesBuilder builder;
                builder.AddRanges(io.Fonts->GetGlyphRangesChineseFull());
                builder.AddText("•●◉◆★♥⚡→");
                builder.BuildRanges(&s_cjk_ranges);
            }
            const float font_px = std::round(16.5f * g_dpi_scale);
            io.Fonts->AddFontFromFileTTF(font_path, font_px, &fcfg, s_cjk_ranges.Data);

            const char* sym_font_path = g_symbol_font_file.c_str();
            if (!g_symbol_font_file.empty()) {
                static const ImWchar s_sym_ranges[] = { 0x2190, 0x27BF, 0 };
                ImFontConfig sym_cfg;
                sym_cfg.MergeMode = true;
                sym_cfg.OversampleH = 2;
                sym_cfg.OversampleV = 2;
                io.Fonts->AddFontFromFileTTF(sym_font_path, font_px, &sym_cfg, s_sym_ranges);
            }
        } else {
            io.Fonts->AddFontDefault();
        }

        ApplyModernTheme(g_dpi_scale);
        if (!ImGui_ImplWin32_Init(hwnd)) {
            ShutdownDx12Backend();
            return false;
        }

        ImGui_ImplDX12_InitInfo dx12_info{};
        dx12_info.Device            = g_d3d12_device;
        dx12_info.CommandQueue      = g_d3d12_queue;
        dx12_info.NumFramesInFlight = static_cast<int>(g_num_backbuffers);
        dx12_info.RTVFormat         = g_rtv_format;
        dx12_info.DSVFormat         = DXGI_FORMAT_UNKNOWN;
        dx12_info.SrvDescriptorHeap = g_srv_heap;
        dx12_info.LegacySingleSrvCpuDescriptor = g_srv_heap->GetCPUDescriptorHandleForHeapStart();
        dx12_info.LegacySingleSrvGpuDescriptor = g_srv_heap->GetGPUDescriptorHandleForHeapStart();

        if (!ImGui_ImplDX12_Init(&dx12_info)) {
            ShutdownDx12Backend();
            return false;
        }

        EnsureGameWindowSubclass(hwnd);
        g_imgui_ready.store(true, std::memory_order_release);
        g_dx12_hook_ready.store(true, std::memory_order_release);
        return true;
    }

    if (g_game_hwnd != hwnd) {
        g_game_hwnd = hwnd;
        EnsureGameWindowSubclass(hwnd);
    }

    if (g_num_backbuffers == 0 || !g_rtv_heap) {
        if (!CreateSwapChainRenderTargets(sc3)) {
            return false;
        }
    }
    return true;
}

void RenderOnDx12Present(IDXGISwapChain* raw_sc) {
    if (!g_cfg.running.load(std::memory_order_acquire) || !raw_sc) return;
    g_render_attempts.fetch_add(1, std::memory_order_relaxed);

    Microsoft::WRL::ComPtr<IDXGISwapChain3> sc3;
    if (FAILED(raw_sc->QueryInterface(IID_PPV_ARGS(sc3.GetAddressOf())))) return;

    try {
        std::lock_guard<std::recursive_mutex> lock(g_imgui_mtx);
        if (!g_cfg.running.load(std::memory_order_acquire)) return;
        if (!EnsureDx12Initialized(sc3.Get()) || g_num_backbuffers == 0) return;

        static double last_present_sec = 0.0;
        double now_s = TrajectoryAndFrameSync::now_seconds();
        if (last_present_sec > 0.0) {
            double dt = now_s - last_present_sec;
            if (dt >= 0.002 && dt <= 0.120) {
                double previous = g_ema_present_dt.load(std::memory_order_relaxed);
                g_ema_present_dt.store(previous * 0.90 + dt * 0.10, std::memory_order_relaxed);
            }
        }
        last_present_sec = now_s;

        const UINT back_idx = sc3->GetCurrentBackBufferIndex();
        if (back_idx >= g_num_backbuffers) return;
        Dx12FrameContext& frame = g_frames[back_idx];
        if (!frame.back_buffer || !frame.cmd_alloc || !g_fence) return;
        const UINT imgui_frame = static_cast<UINT>(g_imgui_submission_index % g_num_backbuffers);
        const UINT64 complete = g_fence->GetCompletedValue();
        if (complete == UINT64_MAX) return; // device removed
        if (complete < frame.fence_value || complete < g_imgui_frame_fences[imgui_frame]) {
            g_render_busy.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        // Skip only this overlay submission when its GPU storage is busy. Never
        // stall Present for 500 ms or reset an allocator still in GPU use.

        ApplyPendingHotkeys();
        const D3D12_RESOURCE_DESC buffer_desc = frame.back_buffer->GetDesc();
        const float width = static_cast<float>(buffer_desc.Width);
        const float height = static_cast<float>(buffer_desc.Height);
        if (width <= 0.0f || height <= 0.0f) return;

        ImGuiIO& io = ImGui::GetIO();
        ImGui_ImplDX12_NewFrame();
        ImGui_ImplWin32_NewFrame();
        io.DisplaySize = ImVec2(width, height);
        io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
        RECT client{};
        if (g_cfg.show_menu && g_game_hwnd && GetClientRect(g_game_hwnd, &client)) {
            const float client_w = static_cast<float>(std::max<LONG>(client.right - client.left, 1));
            const float client_h = static_cast<float>(std::max<LONG>(client.bottom - client.top, 1));
            POINT mouse{};
            if (GetCursorPos(&mouse) && ScreenToClient(g_game_hwnd, &mouse)) {
                io.AddMousePosEvent(static_cast<float>(mouse.x) * width / client_w,
                                    static_cast<float>(mouse.y) * height / client_h);
            }
        }
        io.MouseDrawCursor = g_cfg.show_menu;
        ImGui::NewFrame();

        gta6::TelemetrySnapshot snapshot;
        {
            std::lock_guard<std::mutex> snapshot_lock(g_snap_mtx);
            snapshot = g_snap;
        }
        std::string lock_status = "未锁定";
        float rate_ratio = 1.0f, applied_delay = 0.0f;
        RenderSkeletonEspAndPublishTarget(width, height, now_s, lock_status, rate_ratio, applied_delay);
        RenderWatermark(snapshot, lock_status, rate_ratio);
        if (g_cfg.show_menu) RenderMenuUI(snapshot, lock_status, rate_ratio, applied_delay);
        PublishRuntimeSettings();
        g_menu_open.store(g_cfg.show_menu, std::memory_order_release);
        g_imgui_want_kbd.store(g_cfg.show_menu && io.WantCaptureKeyboard, std::memory_order_relaxed);
        ImGui::Render();

        ImDrawData* draw_data = ImGui::GetDrawData();
        if (!draw_data || FAILED(frame.cmd_alloc->Reset()) ||
            FAILED(g_cmd_list->Reset(frame.cmd_alloc, nullptr))) return;

        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = frame.back_buffer;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        g_cmd_list->ResourceBarrier(1, &barrier);
        g_cmd_list->OMSetRenderTargets(1, &frame.rtv_handle, FALSE, nullptr);
        ID3D12DescriptorHeap* heaps[] = { g_srv_heap };
        g_cmd_list->SetDescriptorHeaps(1, heaps);
        ImGui_ImplDX12_RenderDrawData(draw_data, g_cmd_list);
        ++g_imgui_submission_index;
        // ImGui rotates upload buffers per RenderDrawData call, independently
        // of the swapchain's backbuffer index; track both lifetimes.
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        g_cmd_list->ResourceBarrier(1, &barrier);
        if (FAILED(g_cmd_list->Close())) return;

        ID3D12CommandList* lists[] = { g_cmd_list };
        g_d3d12_queue->ExecuteCommandLists(1, lists);
        const UINT64 fence_value = ++g_fence_counter;
        if (FAILED(g_d3d12_queue->Signal(g_fence, fence_value))) {
            g_gpu_submission_failed = true;
            g_dx12_hook_ready.store(false, std::memory_order_release);
            return;
        }
        frame.fence_value = fence_value;
        g_render_submitted.fetch_add(1, std::memory_order_relaxed);
        g_imgui_frame_fences[imgui_frame] = fence_value;
    } catch (...) {
        OutputDebugStringA("GTA6Assistant: exception in overlay render; frame skipped.\n");
    }
}

// --- DXGI Native VTable Callbacks ---
using FnCreateSwapChain        = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
using FnCreateSwapChainForHwnd = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
using FnPresent                = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using FnPresent1               = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using FnResizeBuffers          = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using FnResizeBuffers1         = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT, const UINT*, IUnknown* const*);

FnCreateSwapChain        g_orig_CreateSwapChain = nullptr;
FnCreateSwapChainForHwnd g_orig_CreateSwapChainForHwnd = nullptr;
FnPresent                g_orig_Present = nullptr;
FnPresent1               g_orig_Present1 = nullptr;
FnResizeBuffers          g_orig_ResizeBuffers = nullptr;
FnResizeBuffers1         g_orig_ResizeBuffers1 = nullptr;

bool ReplaceVtableSlot(void** vtbl, size_t idx, void* detour, void** out_orig) noexcept {
    DWORD old_prot = 0;
    if (!VirtualProtect(&vtbl[idx], sizeof(void*), PAGE_READWRITE, &old_prot)) {
        return false;
    }
    if (out_orig && *out_orig == nullptr) {
        *out_orig = vtbl[idx];
    }
    InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(&vtbl[idx]), detour);
    DWORD dummy = 0;
    VirtualProtect(&vtbl[idx], sizeof(void*), old_prot, &dummy);
    return true;
}

thread_local bool g_in_present = false;
thread_local bool g_in_resize = false;
struct CallbackRecursionScope {
    bool& entered;
    explicit CallbackRecursionScope(bool& value) : entered(value) { entered = true; }
    ~CallbackRecursionScope() { entered = false; }
};

HRESULT STDMETHODCALLTYPE CbPresent(IDXGISwapChain* chain, UINT interval, UINT flags) {
    if (g_in_present) return g_orig_Present(chain, interval, flags);
    CallbackRecursionScope scope(g_in_present);
    if ((flags & DXGI_PRESENT_TEST) == 0) RenderOnDx12Present(chain);
    return g_orig_Present(chain, interval, flags);
}

HRESULT STDMETHODCALLTYPE CbPresent1(IDXGISwapChain1* chain, UINT interval, UINT flags, const DXGI_PRESENT_PARAMETERS* parameters) {
    if (g_in_present) return g_orig_Present1(chain, interval, flags, parameters);
    CallbackRecursionScope scope(g_in_present);
    if ((flags & DXGI_PRESENT_TEST) == 0) RenderOnDx12Present(chain);
    return g_orig_Present1(chain, interval, flags, parameters);
}

HRESULT STDMETHODCALLTYPE CbResizeBuffers(IDXGISwapChain* chain, UINT count, UINT width, UINT height, DXGI_FORMAT format, UINT flags) {
    if (g_in_resize) return g_orig_ResizeBuffers(chain, count, width, height, format, flags);
    CallbackRecursionScope scope(g_in_resize);
    std::unique_lock<std::recursive_mutex> lock(g_imgui_mtx);
    Microsoft::WRL::ComPtr<IDXGISwapChain3> sc3;
    const bool bound = chain && SUCCEEDED(chain->QueryInterface(IID_PPV_ARGS(sc3.GetAddressOf()))) &&
        static_cast<IDXGISwapChain*>(sc3.Get()) == g_bound_swapchain;
    if (!bound) {
        lock.unlock();
        return g_orig_ResizeBuffers(chain, count, width, height, format, flags);
    }
    // Rebuild ImGui's upload-buffer ring too: ResizeBuffers can change buffer
    // count and format. Hold the render lock until the resize itself completes.
    if (!ShutdownDx12Backend()) return DXGI_ERROR_WAS_STILL_DRAWING;
    return g_orig_ResizeBuffers(chain, count, width, height, format, flags);
}

HRESULT STDMETHODCALLTYPE CbResizeBuffers1(
    IDXGISwapChain3* chain, UINT count, UINT width, UINT height, DXGI_FORMAT format,
    UINT flags, const UINT* node_masks, IUnknown* const* present_queues
) {
    if (g_in_resize) return g_orig_ResizeBuffers1(chain, count, width, height, format, flags, node_masks, present_queues);
    CallbackRecursionScope scope(g_in_resize);
    std::unique_lock<std::recursive_mutex> lock(g_imgui_mtx);
    const bool bound = static_cast<IDXGISwapChain*>(chain) == g_bound_swapchain;
    if (!bound) {
        lock.unlock();
        return g_orig_ResizeBuffers1(chain, count, width, height, format, flags, node_masks, present_queues);
    }
    if (!ShutdownDx12Backend()) return DXGI_ERROR_WAS_STILL_DRAWING;
    HRESULT result = g_orig_ResizeBuffers1(chain, count, width, height, format, flags, node_masks, present_queues);
    if (SUCCEEDED(result) && present_queues && present_queues[0]) {
        ID3D12CommandQueue* queue = nullptr;
        if (SUCCEEDED(present_queues[0]->QueryInterface(IID_PPV_ARGS(&queue))) && queue) {
            std::lock_guard<std::mutex> queue_lock(g_sc_bind_mtx);
            if (g_captured_queue) g_captured_queue->Release();
            g_captured_queue = queue;
        }
    }
    return result;
}

void BindNativeDx12SwapChain(IUnknown* pDevice, HWND hWnd, IDXGISwapChain* pOutSwapChain) {
    if (!g_cfg.running.load(std::memory_order_acquire)) return;
    if (!pDevice || !pOutSwapChain || !hWnd || !IsWindow(hWnd)) return;
    DWORD wpid = 0;
    GetWindowThreadProcessId(hWnd, &wpid);
    if (wpid != GetCurrentProcessId()) return;

    ID3D12CommandQueue* pQueue = nullptr;
    if (FAILED(pDevice->QueryInterface(IID_PPV_ARGS(&pQueue))) || !pQueue) {
        return;
    }

    IDXGISwapChain3* sc3 = nullptr;
    if (SUCCEEDED(pOutSwapChain->QueryInterface(IID_PPV_ARGS(&sc3))) && sc3) {
        std::lock_guard<std::recursive_mutex> renderer_lock(g_imgui_mtx);
        if (!g_cfg.running.load(std::memory_order_acquire)) {
            sc3->Release();
            pQueue->Release();
            return;
        }
        IDXGISwapChain* canon_sc = static_cast<IDXGISwapChain*>(sc3);
        {
            std::lock_guard<std::recursive_mutex> ilk(g_imgui_mtx);
            if (g_bound_swapchain && g_bound_swapchain != canon_sc) {
                if (!ShutdownDx12Backend()) {
                    sc3->Release();
                    pQueue->Release();
                    return;
                }
            }
        }
        {
            std::lock_guard<std::mutex> lk(g_sc_bind_mtx);
            if (g_captured_queue) g_captured_queue->Release();
            g_captured_queue = pQueue; // Transfer ref
            g_captured_sc    = canon_sc;
            g_captured_hwnd  = hWnd;
        }

        void** sc_vtbl = *reinterpret_cast<void***>(sc3);
        if (sc_vtbl[8]  != reinterpret_cast<void*>(&CbPresent)) {
            ReplaceVtableSlot(sc_vtbl, 8,  reinterpret_cast<void*>(&CbPresent),        reinterpret_cast<void**>(&g_orig_Present));
        }
        if (sc_vtbl[13] != reinterpret_cast<void*>(&CbResizeBuffers)) {
            ReplaceVtableSlot(sc_vtbl, 13, reinterpret_cast<void*>(&CbResizeBuffers),  reinterpret_cast<void**>(&g_orig_ResizeBuffers));
        }
        if (sc_vtbl[22] != reinterpret_cast<void*>(&CbPresent1)) {
            ReplaceVtableSlot(sc_vtbl, 22, reinterpret_cast<void*>(&CbPresent1),       reinterpret_cast<void**>(&g_orig_Present1));
        }
        if (sc_vtbl[39] != reinterpret_cast<void*>(&CbResizeBuffers1)) {
            ReplaceVtableSlot(sc_vtbl, 39, reinterpret_cast<void*>(&CbResizeBuffers1), reinterpret_cast<void**>(&g_orig_ResizeBuffers1));
        }
        sc3->Release();
    } else {
        pQueue->Release();
    }
}

HRESULT STDMETHODCALLTYPE CbCreateSwapChain(
    IDXGIFactory* pFactory,
    IUnknown* pDevice,
    DXGI_SWAP_CHAIN_DESC* pDesc,
    IDXGISwapChain** ppSwapChain
) {
    HRESULT hr = g_orig_CreateSwapChain(pFactory, pDevice, pDesc, ppSwapChain);
    if (SUCCEEDED(hr) && ppSwapChain && *ppSwapChain && pDesc) {
        BindNativeDx12SwapChain(pDevice, pDesc->OutputWindow, *ppSwapChain);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE CbCreateSwapChainForHwnd(
    IDXGIFactory2* pFactory,
    IUnknown* pDevice,
    HWND hWnd,
    const DXGI_SWAP_CHAIN_DESC1* pDesc,
    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* pFullscreenDesc,
    IDXGIOutput* pRestrictToOutput,
    IDXGISwapChain1** ppSwapChain
) {
    HRESULT hr = g_orig_CreateSwapChainForHwnd(pFactory, pDevice, hWnd, pDesc, pFullscreenDesc, pRestrictToOutput, ppSwapChain);
    if (SUCCEEDED(hr) && ppSwapChain && *ppSwapChain) {
        BindNativeDx12SwapChain(pDevice, hWnd, *ppSwapChain);
    }
    return hr;
}

bool InstallNativeDxgiFactoryCallbacks() {
    wchar_t system_dir[32768]{};
    const UINT count = GetSystemDirectoryW(system_dir, 32768);
    if (!count || count >= 32768) return false;
    const std::wstring dxgi_path = (std::filesystem::path(system_dir) / L"dxgi.dll").wstring();
    HMODULE hDxgi = GetModuleHandleW(dxgi_path.c_str());
    if (!hDxgi) hDxgi = LoadLibraryW(dxgi_path.c_str());
    if (!hDxgi) return false;

    using FnCreateDXGIFactory1 = HRESULT(WINAPI*)(REFIID, void**);
    auto fn_create = reinterpret_cast<FnCreateDXGIFactory1>(GetProcAddress(hDxgi, "CreateDXGIFactory1"));
    if (!fn_create) return false;

    IDXGIFactory2* pFactory = nullptr;
    if (FAILED(fn_create(IID_PPV_ARGS(&pFactory))) || !pFactory) {
        return false;
    }

    void** f_vtbl = *reinterpret_cast<void***>(pFactory);
    bool create_hooked = f_vtbl[10] == reinterpret_cast<void*>(&CbCreateSwapChain);
    bool hwnd_hooked = f_vtbl[15] == reinterpret_cast<void*>(&CbCreateSwapChainForHwnd);
    if (f_vtbl[10] != reinterpret_cast<void*>(&CbCreateSwapChain)) {
        create_hooked = ReplaceVtableSlot(f_vtbl, 10, reinterpret_cast<void*>(&CbCreateSwapChain), reinterpret_cast<void**>(&g_orig_CreateSwapChain));
    }
    if (f_vtbl[15] != reinterpret_cast<void*>(&CbCreateSwapChainForHwnd)) {
        hwnd_hooked = ReplaceVtableSlot(f_vtbl, 15, reinterpret_cast<void*>(&CbCreateSwapChainForHwnd), reinterpret_cast<void**>(&g_orig_CreateSwapChainForHwnd));
    }

    pFactory->Release();
    return create_hooked && hwnd_hooked;
}

// Removes larp v1.3.1's 8-second vehicle-phone idle expiry in RAM (keeping larp.exe untouched on disk
// so the D3D12 PSO cache never rebuilds), ensuring Ctrl always sends B (Back/Exit) in cars, phones, and cranes.
void ApplyHostVehicleCtrlCompatibility() noexcept {
    HMODULE hHost = GetModuleHandleW(nullptr);
    if (!hHost) return;
    auto* base = reinterpret_cast<uint8_t*>(hHost);

    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;

    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if ((sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) == 0) continue;
        uint8_t* start = base + sec[i].VirtualAddress;
        size_t sz = sec[i].Misc.VirtualSize;
        if (sz < 128) continue;

        for (size_t off = 0; off + 112 < sz; ++off) {
            if (start[off] == 0x48 && start[off + 1] == 0x83 && start[off + 2] == 0xF8 && start[off + 3] == 0x08 &&
                start[off + 4] == 0x0F && start[off + 5] == 0x92 && start[off + 6] == 0xC0) {
                for (size_t k = off + 40; k < off + 112; ++k) {
                    if (start[k] == 0x40 && start[k + 1] == 0x84 && start[k + 2] == 0xFF &&
                        start[k + 3] == 0x0F && start[k + 4] == 0x84) {
                        DWORD old_prot = 0;
                        if (VirtualProtect(start + k + 3, 6, PAGE_EXECUTE_READWRITE, &old_prot)) {
                            std::memset(start + k + 3, 0x90, 6);
                            DWORD dummy = 0;
                            VirtualProtect(start + k + 3, 6, old_prot, &dummy);
                            FlushInstructionCache(GetCurrentProcess(), start + k + 3, 6);
                        }
                        return;
                    }
                }
            }
        }
    }
}

} // namespace

void RequestStopInProcessAssistant() noexcept {
    g_cfg.running.store(false, std::memory_order_release);
}

// Called only by the initialization/worker thread after its work loop exits.
// No caller in DllMain, WndProc, Present, or a game callback waits on this work.
DWORD StopInProcessAssistant() noexcept {
    RequestStopInProcessAssistant();
    try {
        std::lock_guard<std::mutex> worker_lock(g_worker_iteration_mtx);
        g_imgui_ready.store(false, std::memory_order_release);
        auto& hooks = TrajectoryAndFrameSync::instance();
        hooks.set_redirect_enabled(false);
        hooks.set_frame_callback(nullptr);
        hooks.publish_target(false, 0, 0, {}, 0, gta6::BONETAG_HEAD, -1, {});
        const bool hooks_stopped = hooks.uninstall();
        {
            std::lock_guard<std::mutex> action_lock(g_action_mtx);
            g_pending_actions.clear();
        }
        {
            std::lock_guard<std::mutex> gt_lock(g_gt_action_mtx);
            g_pending_gt_actions.clear();
            g_has_gt_actions.store(false, std::memory_order_release);
        }
        g_pending_hotkeys.store(0, std::memory_order_release);

        // Restore game input before taking the render lock. The window thread
        // may be finishing an ImGui input message and must be able to leave it.
        if (HWND hwnd = g_game_hwnd.load(std::memory_order_acquire)) {
            DWORD_PTR ignored = 0;
            SendMessageTimeoutW(hwnd, kMsgSyncMenuState, 0, 0,
                SMTO_ABORTIFHUNG | SMTO_BLOCK, 250, &ignored);
        }
        std::lock_guard<std::recursive_mutex> lk(g_imgui_mtx);
        hooks.set_redirect_enabled(false);
        hooks.publish_target(false, 0, 0, {}, 0, gta6::BONETAG_HEAD, -1, {});
        g_menu_open.store(false, std::memory_order_release);
        g_imgui_want_kbd.store(false, std::memory_order_release);
        RemoveGameWindowSubclass();
        if (!ShutdownDx12Backend()) {
            OutputDebugStringW(L"GTA6Assistant: GPU did not retire overlay work; resources retained.\n");
            return ERROR_TIMEOUT;
        }
        {
            std::lock_guard<std::mutex> capture_lock(g_sc_bind_mtx);
            if (g_captured_queue) g_captured_queue->Release();
            g_captured_queue = nullptr;
            g_captured_sc = nullptr;
            g_captured_hwnd = nullptr;
        }
        if (!hooks_stopped) {
            OutputDebugStringW(L"GTA6Assistant: game callbacks did not fully stop; module retained.\n");
            return ERROR_BUSY;
        }
        return ERROR_SUCCESS;
    } catch (...) {
        OutputDebugStringW(L"GTA6Assistant: exception during cooperative shutdown; module retained.\n");
        return ERROR_UNHANDLED_EXCEPTION;
    }
}

DWORD WINAPI InProcessAssistantThread(LPVOID hModParam) {
    DWORD startup_error = ERROR_SUCCESS;
    try {
        if (g_cfg.running.load(std::memory_order_acquire)) {
            InitializeStoragePaths();
            {
                std::ofstream log(g_diagnostics_file.c_str(), std::ios::app);
                log << "\nGTA6Assistant 2026-12-09 skeleton/viewport/team-filter build, pid=" << GetCurrentProcessId() << '\n';
            }
            LoadBookmarks();
            ApplyHostVehicleCtrlCompatibility();
            if (g_cfg.running.load(std::memory_order_acquire)) {
                if (InstallNativeDxgiFactoryCallbacks()) {
                    NotifyAssistantStarted();
                    BackgroundWorker();
                } else {
                    startup_error = ERROR_DLL_INIT_FAILED;
                }
            }
        }
    } catch (...) {
        startup_error = ERROR_UNHANDLED_EXCEPTION;
    }
    DWORD stop_error = StopInProcessAssistant();
    return startup_error != ERROR_SUCCESS ? startup_error : stop_error;
}

} // namespace gta6_mod
