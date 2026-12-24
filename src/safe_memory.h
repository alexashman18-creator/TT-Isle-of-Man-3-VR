// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Alex Ashman and TT3 VR contributors
// Concept derived from itsloopyo/cameraunlock-core (MIT).

#pragma once

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <type_traits>

namespace tt3_vr {

template <typename T>
bool SafeRead(std::uintptr_t addr, T& out) {
    static_assert(std::is_trivially_copyable<T>::value, "SafeRead requires trivially copyable T");
    if (addr < 0x10000) return false;
    alignas(T) unsigned char buf[sizeof(T)];
    SIZE_T bytes_read = 0;
    if (!ReadProcessMemory(GetCurrentProcess(),
                           reinterpret_cast<LPCVOID>(addr),
                           buf, sizeof(T), &bytes_read) || bytes_read != sizeof(T)) {
        return false;
    }
    std::memcpy(&out, buf, sizeof(T));
    return true;
}

template <typename T>
bool SafeWrite(std::uintptr_t addr, const T& val) {
    static_assert(std::is_trivially_copyable<T>::value, "SafeWrite requires trivially copyable T");
    if (addr < 0x10000) return false;
    SIZE_T bytes_written = 0;
    return WriteProcessMemory(GetCurrentProcess(),
                              reinterpret_cast<LPVOID>(addr),
                              &val, sizeof(T), &bytes_written) != 0
        && bytes_written == sizeof(T);
}

}  // namespace tt3_vr
