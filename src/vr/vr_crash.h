// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors

#pragma once

#include <string>

namespace tt3_vr {

// Installs an UnhandledExceptionFilter and a fatal-only VectoredExceptionHandler
// that log exception code, module+offset, registers, x64 stack walk (flushed to TT3VR.log),
// and write TT3VR_crash.dmp into dump_dir via dynamically loaded dbghelp.dll.
void InstallCrashDiagnostics(const std::wstring& dump_dir);
void DisableCrashDiagnosticsForExit();

}  // namespace tt3_vr
