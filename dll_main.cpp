// Loaded by larp.exe through its native mods directory.
// Callback code remains resident until process exit. Stop is cooperative; this
// DLL does not support forced unmapping or replacing its binary in a live game.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>

namespace gta6_mod {
DWORD WINAPI InProcessAssistantThread(LPVOID hModParam);
void RequestStopInProcessAssistant() noexcept;
} // namespace gta6_mod

namespace {
enum class AssistantState : DWORD {
    Starting = 0,
    Running = 1,
    Stopping = 2,
    StoppedResident = 3,
    Failed = 4,
};

std::atomic<AssistantState> g_state{ AssistantState::Starting };
std::atomic<DWORD> g_failure{ ERROR_SUCCESS };

DWORD WINAPI AssistantWorkerEntry(LPVOID module) {
    // Pin outside DllMain, before installing any game/window/DXGI callbacks.
    // The native host must keep its LoadLibrary reference during startup.
    HMODULE pinned_module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&AssistantWorkerEntry), &pinned_module)) {
        DWORD error = GetLastError();
        if (error == ERROR_SUCCESS) error = ERROR_DLL_INIT_FAILED;
        g_failure.store(error, std::memory_order_release);
        g_state.store(AssistantState::Failed, std::memory_order_release);
        gta6_mod::RequestStopInProcessAssistant();
        OutputDebugStringW(L"GTA6Assistant: could not pin module; callbacks were not installed.\n");
        return error;
    }

    OutputDebugStringW(L"GTA6Assistant: module pinned until process exit. GTA6Assistant_Stop requests cooperative shutdown; it does not unload the DLL.\n");
    DWORD result = gta6_mod::InProcessAssistantThread(module);
    g_failure.store(result, std::memory_order_release);
    g_state.store(result == ERROR_SUCCESS ? AssistantState::StoppedResident : AssistantState::Failed,
        std::memory_order_release);
    OutputDebugStringW(result == ERROR_SUCCESS
        ? L"GTA6Assistant: stopped; callback code remains resident. Restart the game to replace the DLL.\n"
        : L"GTA6Assistant: shutdown/startup error; module remains resident. Read GTA6Assistant_GetLastErrorCode.\n");
    return result;
}
} // namespace

namespace gta6_mod {
void NotifyAssistantStarted() noexcept {
    AssistantState expected = AssistantState::Starting;
    g_state.compare_exchange_strong(expected, AssistantState::Running,
        std::memory_order_acq_rel, std::memory_order_acquire);
}
} // namespace gta6_mod

// Nonblocking, including when called on a render/window callback thread.
// Returns ERROR_IO_PENDING until GetState reports 3 (stopped, still resident).
extern "C" __declspec(dllexport) DWORD WINAPI GTA6Assistant_Stop() noexcept {
    AssistantState state = g_state.load(std::memory_order_acquire);
    for (;;) {
        if (state == AssistantState::StoppedResident) return ERROR_SUCCESS;
        if (state == AssistantState::Failed) return g_failure.load(std::memory_order_acquire);
        if (state == AssistantState::Stopping) return ERROR_IO_PENDING;
        if (g_state.compare_exchange_weak(state, AssistantState::Stopping,
                std::memory_order_acq_rel, std::memory_order_acquire)) {
            gta6_mod::RequestStopInProcessAssistant();
            return ERROR_IO_PENDING;
        }
    }
}

// 0 starting, 1 running, 2 stopping, 3 stopped/resident, 4 failed.
extern "C" __declspec(dllexport) DWORD WINAPI GTA6Assistant_GetState() noexcept {
    return static_cast<DWORD>(g_state.load(std::memory_order_acquire));
}

extern "C" __declspec(dllexport) DWORD WINAPI GTA6Assistant_GetLastErrorCode() noexcept {
    return g_failure.load(std::memory_order_acquire);
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        // Preserve the existing native-loader startup path, but never wait for
        // the worker or perform cleanup under the loader lock. Static TLS is
        // used by the renderer, so thread notifications remain enabled.
        HANDLE thread = CreateThread(nullptr, 0, AssistantWorkerEntry, module, 0, nullptr);
        if (!thread) return FALSE;
        CloseHandle(thread);
    }
    // In particular: no Stop, join, GPU wait, or window call on PROCESS_DETACH.
    return TRUE;
}
