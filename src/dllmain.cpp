// SPDX-License-Identifier: MIT
#include "vr_test_mod.h"
#include <windows.h>

BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        tt3_vr::Initialize();
    }
    return TRUE;
}
