// SPDX-License-Identifier: MIT
#pragma once

#include <string>

namespace tt3_vr {

struct TestConfig {
    float ipd_meters = 0.064f;
    float eye_offset_scale = 1.0f;
    unsigned int log_interval_ms = 500;
};

TestConfig LoadOrCreateConfig(const std::wstring& ini_path);

}  // namespace tt3_vr
