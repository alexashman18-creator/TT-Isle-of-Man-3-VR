// SPDX-License-Identifier: MIT
#include "vr/vr_mod.h"
#include <windows.h>

BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        tt3_vr::InitializeVrMod();
    } else if (reason == DLL_PROCESS_DETACH) {
        tt3_vr::NotifyProcessExiting();
    }
    return TRUE;
}
