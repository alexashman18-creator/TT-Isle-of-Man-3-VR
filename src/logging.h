// SPDX-License-Identifier: MIT
#pragma once

#include <string>

namespace tt3_vr {

class Log {
public:
    static void Open(const std::wstring& path);
    static void Line(const char* fmt, ...);
    static void Close();
};

}  // namespace tt3_vr
