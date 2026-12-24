// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors

#include "vr/vr_crash.h"

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "logging.h"

namespace tt3_vr {

namespace {

std::wstring g_dump_dir;
std::atomic<int> g_veh_reports{0};
std::atomic<bool> g_dump_written{false};
std::atomic<bool> g_exiting_cleanly{false};
thread_local bool t_in_handler = false;
LPTOP_LEVEL_EXCEPTION_FILTER g_prev_filter = nullptr;

#pragma pack(push, 4)
struct MiniDumpExceptionInfo {
    DWORD ThreadId;
    PEXCEPTION_POINTERS ExceptionPointers;
    BOOL ClientPointers;
};
#pragma pack(pop)

using MiniDumpWriteDumpFn = BOOL(WINAPI*)(
    HANDLE hProcess,
    DWORD ProcessId,
    HANDLE hFile,
    DWORD DumpType,
    MiniDumpExceptionInfo* ExceptionParam,
    void* UserStreamParam,
    void* CallbackParam);

constexpr DWORD kMiniDumpNormal = 0x00000000u;
constexpr DWORD kMiniDumpWithThreadInfo = 0x00001000u;

const char* ExceptionName(DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION:     return "ACCESS_VIOLATION";
        case EXCEPTION_IN_PAGE_ERROR:        return "IN_PAGE_ERROR";
        case EXCEPTION_ILLEGAL_INSTRUCTION:  return "ILLEGAL_INSTRUCTION";
        case EXCEPTION_PRIV_INSTRUCTION:     return "PRIV_INSTRUCTION";
        case EXCEPTION_STACK_OVERFLOW:       return "STACK_OVERFLOW";
        case EXCEPTION_INT_DIVIDE_BY_ZERO:   return "INT_DIVIDE_BY_ZERO";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:return "ARRAY_BOUNDS_EXCEEDED";
        case 0xC0000409u:                    return "STACK_BUFFER_OVERRUN";
        case 0xC0000374u:                    return "HEAP_CORRUPTION";
        case 0x40000015u:                    return "FATAL_APP_EXIT";
        default:                             return "UNKNOWN";
    }
}

bool IsFatalCrashCode(DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION:
        case EXCEPTION_IN_PAGE_ERROR:
        case EXCEPTION_ILLEGAL_INSTRUCTION:
        case EXCEPTION_PRIV_INSTRUCTION:
        case EXCEPTION_STACK_OVERFLOW:
        case EXCEPTION_INT_DIVIDE_BY_ZERO:
        case 0xC0000409u:
        case 0xC0000374u:
        case 0x40000015u:
            return true;
        default:
            return false;
    }
}

void FormatAddress(std::uintptr_t addr, char* out, size_t out_sz) {
    HMODULE mod = nullptr;
    if (addr != 0
        && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              reinterpret_cast<LPCSTR>(addr), &mod)
        && mod != nullptr) {
        char path[MAX_PATH]{};
        if (GetModuleFileNameA(mod, path, MAX_PATH) > 0) {
            const char* base_name = std::strrchr(path, '\\');
            base_name = base_name ? (base_name + 1) : path;
            const auto off = addr - reinterpret_cast<std::uintptr_t>(mod);
            std::snprintf(out, out_sz, "%s+0x%llX (0x%016llX)",
                          base_name,
                          static_cast<unsigned long long>(off),
                          static_cast<unsigned long long>(addr));
            return;
        }
    }
    std::snprintf(out, out_sz, "0x%016llX", static_cast<unsigned long long>(addr));
}

void WriteCrashMinidump(EXCEPTION_POINTERS* ep) {
    if (g_dump_written.exchange(true)) return;
    if (g_dump_dir.empty()) return;

    HMODULE dbghelp = LoadLibraryW(L"dbghelp.dll");
    if (!dbghelp) {
        Log::Line("[crash] MiniDump skipped: failed to load dbghelp.dll (err=%lu)", GetLastError());
        return;
    }
    auto pfn = reinterpret_cast<MiniDumpWriteDumpFn>(GetProcAddress(dbghelp, "MiniDumpWriteDump"));
    if (!pfn) {
        Log::Line("[crash] MiniDump skipped: MiniDumpWriteDump not found");
        return;
    }

    const std::wstring dmp_path = g_dump_dir + L"\\TT3VR_crash.dmp";
    HANDLE hFile = CreateFileW(dmp_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        Log::Line("[crash] MiniDump skipped: CreateFileW failed (err=%lu)", GetLastError());
        return;
    }

    MiniDumpExceptionInfo mei{};
    mei.ThreadId = GetCurrentThreadId();
    mei.ExceptionPointers = ep;
    mei.ClientPointers = FALSE;

    const BOOL ok = pfn(GetCurrentProcess(), GetCurrentProcessId(), hFile,
                        kMiniDumpNormal | kMiniDumpWithThreadInfo,
                        ep ? &mei : nullptr, nullptr, nullptr);
    CloseHandle(hFile);
    if (ok) {
        Log::Line("[crash] Wrote minidump: TT3VR_crash.dmp");
    } else {
        Log::Line("[crash] MiniDumpWriteDump failed (err=%lu)", GetLastError());
    }
}

void LogStackWalk(const CONTEXT* src_ctx) {
#if defined(_M_X64) || defined(__x86_64__)
    if (!src_ctx) return;
    CONTEXT ctx = *src_ctx;
    char buf[256]{};
    Log::Line("[crash] Stack walk (up to 16 frames):");
    for (int frame = 0; frame < 16; ++frame) {
        const std::uintptr_t rip = static_cast<std::uintptr_t>(ctx.Rip);
        if (rip == 0) break;
        FormatAddress(rip, buf, sizeof(buf));
        Log::Line("[crash]   #%02d %s", frame, buf);

        DWORD64 image_base = 0;
        PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(ctx.Rip, &image_base, nullptr);
        if (rf) {
            void* handler_data = nullptr;
            DWORD64 establisher_frame = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, ctx.Rip, rf, &ctx,
                             &handler_data, &establisher_frame, nullptr);
        } else {
            // Leaf function fallback
            if (ctx.Rsp < 0x10000) break;
            DWORD64 next_rip = 0;
            SIZE_T nread = 0;
            if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(ctx.Rsp),
                                   &next_rip, sizeof(next_rip), &nread) || nread != sizeof(next_rip)) {
                break;
            }
            ctx.Rip = next_rip;
            ctx.Rsp += 8;
        }
    }
#else
    (void)src_ctx;
#endif
}

void ReportException(const char* source, EXCEPTION_POINTERS* ep) {
    if (!ep || !ep->ExceptionRecord) return;
    const auto* er = ep->ExceptionRecord;
    const auto* ctx = ep->ContextRecord;

    char addr_buf[256]{};
    FormatAddress(reinterpret_cast<std::uintptr_t>(er->ExceptionAddress), addr_buf, sizeof(addr_buf));

    Log::Line("[crash] === %s: code=0x%08lX (%s) flags=0x%08lX tid=%lu at %s ===",
              source, er->ExceptionCode, ExceptionName(er->ExceptionCode),
              er->ExceptionFlags, GetCurrentThreadId(), addr_buf);

    if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
        const ULONG_PTR op = er->ExceptionInformation[0];
        const char* op_str = (op == 0) ? "READ" : (op == 1) ? "WRITE" : (op == 8) ? "DEP" : "OTHER";
        Log::Line("[crash] AV detail: %s at 0x%016llX",
                  op_str, static_cast<unsigned long long>(er->ExceptionInformation[1]));
    }

#if defined(_M_X64) || defined(__x86_64__)
    if (ctx) {
        Log::Line("[crash] Regs: RIP=0x%016llX RSP=0x%016llX RBP=0x%016llX RAX=0x%016llX",
                  static_cast<unsigned long long>(ctx->Rip),
                  static_cast<unsigned long long>(ctx->Rsp),
                  static_cast<unsigned long long>(ctx->Rbp),
                  static_cast<unsigned long long>(ctx->Rax));
        Log::Line("[crash]       RCX=0x%016llX RDX=0x%016llX R8 =0x%016llX R9 =0x%016llX",
                  static_cast<unsigned long long>(ctx->Rcx),
                  static_cast<unsigned long long>(ctx->Rdx),
                  static_cast<unsigned long long>(ctx->R8),
                  static_cast<unsigned long long>(ctx->R9));
    }
#endif

    LogStackWalk(ctx);
    WriteCrashMinidump(ep);
}

LONG CALLBACK VectoredHandler(EXCEPTION_POINTERS* ep) {
    if (g_exiting_cleanly.load()) return EXCEPTION_CONTINUE_SEARCH;
    if (t_in_handler || !ep || !ep->ExceptionRecord) return EXCEPTION_CONTINUE_SEARCH;
    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (!IsFatalCrashCode(code)) return EXCEPTION_CONTINUE_SEARCH;
    if (g_veh_reports.fetch_add(1) >= 3) return EXCEPTION_CONTINUE_SEARCH;

    t_in_handler = true;
    ReportException("VEH", ep);
    t_in_handler = false;
    return EXCEPTION_CONTINUE_SEARCH;
}

LONG WINAPI UnhandledFilter(EXCEPTION_POINTERS* ep) {
    if (g_exiting_cleanly.load()) return EXCEPTION_EXECUTE_HANDLER;
    if (!t_in_handler) {
        t_in_handler = true;
        ReportException("UNHANDLED", ep);
        t_in_handler = false;
    }
    if (g_prev_filter) return g_prev_filter(ep);
    return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

void InstallCrashDiagnostics(const std::wstring& dump_dir) {
    g_dump_dir = dump_dir;
    g_prev_filter = SetUnhandledExceptionFilter(&UnhandledFilter);
    AddVectoredExceptionHandler(1, &VectoredHandler);
    Log::Line("[crash] Crash diagnostics installed (VEH + UnhandledExceptionFilter + MiniDump)");
}

void DisableCrashDiagnosticsForExit() {
    g_exiting_cleanly.store(true);
}

}  // namespace tt3_vr
