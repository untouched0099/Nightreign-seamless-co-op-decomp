#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#include <MinHook.h>

#include <atomic>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {
constexpr std::uintptr_t kOnMemberLeftRva = 0x00df6680;
constexpr std::uintptr_t kTitleDialogCtorRva = 0x00aa7fb0;
constexpr std::uintptr_t kMainDialogUpdateRva = 0x0078e250;
constexpr DWORD kExpectedImageSize = 0x07c5d600;

using OnMemberLeftFn = void (*)(void*, const std::uint64_t*, std::uintptr_t);
using TitleDialogCtorFn = void* (*)(void*);
using MainDialogUpdateFn = void (*)(void*, float, void*);
OnMemberLeftFn g_on_member_left{};
TitleDialogCtorFn g_title_ctor{};
MainDialogUpdateFn g_main_update{};
std::atomic<long> g_update_count{0};
std::atomic_flag g_log_lock = ATOMIC_FLAG_INIT;

void log(const char* fmt, ...) {
    while (g_log_lock.test_and_set(std::memory_order_acquire)) SwitchToThread();
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    wchar_t path[MAX_PATH]{};
    _snwprintf_s(path, _countof(path), _TRUNCATE, L"%snrsc_rejoin_probe.log", temp);
    HANDLE file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        char line[512]{};
        va_list args;
        va_start(args, fmt);
        const int n = std::vsnprintf(line, sizeof(line) - 3, fmt, args);
        va_end(args);
        if (n > 0) {
            line[sizeof(line) - 3] = '\0';
            const DWORD bytes = static_cast<DWORD>(std::strlen(line));
            DWORD written = 0;
            WriteFile(file, line, bytes, &written, nullptr);
            WriteFile(file, "\r\n", 2, &written, nullptr);
        }
        CloseHandle(file);
    }
    g_log_lock.clear(std::memory_order_release);
}

void detour_on_member_left(void* self, const std::uint64_t* member, std::uintptr_t state) {
    log("OnMemberLeft self=%p member_ptr=%p steamid=%016llx arg3=%p", self, member,
        static_cast<unsigned long long>(member ? *member : 0), reinterpret_cast<void*>(state));
    g_on_member_left(self, member, state);
}

void* detour_title_dialog_ctor(void* self) {
    void* result = g_title_ctor(self);
    log("TitleTopDialog ctor self=%p vector=[%p,%p) cap=%p", self,
        *reinterpret_cast<void**>(static_cast<std::byte*>(self) + 0x208),
        *reinterpret_cast<void**>(static_cast<std::byte*>(self) + 0x210),
        *reinterpret_cast<void**>(static_cast<std::byte*>(self) + 0x218));
    return result;
}

void detour_main_dialog_update(void* self, float dt, void* extra) {
    const long n = g_update_count.fetch_add(1, std::memory_order_relaxed);
    if ((n % 600) == 0) {
        auto* base = static_cast<std::byte*>(self);
        auto* begin = *reinterpret_cast<std::byte**>(base + 0x208);
        auto* end = *reinterpret_cast<std::byte**>(base + 0x210);
        auto* cap = *reinterpret_cast<std::byte**>(base + 0x218);
        log("MainDialog update self=%p dt=%.3f extra=%p items=%p..%p cap=%p count=%lld", self, dt, extra, begin,
            end, cap, begin && end ? static_cast<long long>((end - begin) / 0x100) : -1LL, n);
    }
    g_main_update(self, dt, extra);
}

DWORD WINAPI install_hooks(void*) {
    HMODULE game = GetModuleHandleW(nullptr);
    MODULEINFO info{};
    if (!game || !GetModuleInformation(GetCurrentProcess(), game, &info, sizeof(info)) ||
        info.SizeOfImage != kExpectedImageSize) {
        log("probe refused: unsupported game image size=%lu", info.SizeOfImage);
        return 0;
    }
    if (MH_Initialize() != MH_OK) {
        log("probe refused: MinHook initialization failed");
        return 0;
    }
    auto* base = reinterpret_cast<std::byte*>(game);
    const auto h1 = MH_CreateHook(base + kOnMemberLeftRva, &detour_on_member_left,
                                  reinterpret_cast<void**>(&g_on_member_left));
    const auto h2 = MH_CreateHook(base + kTitleDialogCtorRva, &detour_title_dialog_ctor,
                                  reinterpret_cast<void**>(&g_title_ctor));
    const auto h3 = MH_CreateHook(base + kMainDialogUpdateRva, &detour_main_dialog_update,
                                  reinterpret_cast<void**>(&g_main_update));
    if (h1 != MH_OK || h2 != MH_OK || h3 != MH_OK || MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        log("probe hook failure: %d %d %d", static_cast<int>(h1), static_cast<int>(h2), static_cast<int>(h3));
        return 0;
    }
    log("probe hooks active: OnMemberLeft, TitleTopDialog ctor, MainDialog update");
    return 0;
}

struct Extension { virtual ~Extension() = default; virtual void on_attach() {} virtual void on_detach() {} };
Extension g_extension;
}  // namespace

extern "C" __declspec(dllexport) const std::uint64_t me3_load_early = 1;
extern "C" __declspec(dllexport) bool modengine_ext_init(void*, void** out) {
    if (out) *out = &g_extension;
    HANDLE thread = CreateThread(nullptr, 0, install_hooks, nullptr, 0, nullptr);
    if (thread) CloseHandle(thread);
    return thread != nullptr;
}
