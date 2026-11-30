#include "memory.h"
#include <cstdio>

// Popup a diagnostic message so we can see exactly where init fails.
static void diag(const wchar_t* msg) {
    MessageBoxW(nullptr, msg, L"Gaster_rr diag", MB_OK | MB_ICONWARNING);
}

bool Memory::init(const wchar_t* process_name) {
    // Load NtReadVirtualMemory directly from ntdll
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) { diag(L"FAIL: ntdll not found"); return false; }
    nt_read_ = reinterpret_cast<NtReadVirtualMemory_t>(
        GetProcAddress(ntdll, "NtReadVirtualMemory"));
    if (!nt_read_) { diag(L"FAIL: NtReadVirtualMemory not in ntdll"); return false; }

    // Find PID via toolhelp snapshot
    DWORD pid = 0;
    {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) { diag(L"FAIL: CreateToolhelp32Snapshot (process)"); return false; }
        PROCESSENTRY32W pe{ .dwSize = sizeof(pe) };
        if (Process32FirstW(snap, &pe)) {
            do {
                if (_wcsicmp(pe.szExeFile, process_name) == 0) {
                    pid = pe.th32ProcessID;
                    break;
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }
    if (!pid) return false; // silent — caller shows retry dialog

    // Minimal handle — PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ only
    process_ = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (!process_ || process_ == INVALID_HANDLE_VALUE) {
        wchar_t buf[128];
        swprintf_s(buf, L"FAIL: OpenProcess pid=%lu err=%lu\nTry running as Administrator.", pid, GetLastError());
        diag(buf);
        return false;
    }

    // Find GameAssembly.dll base and size via module snapshot
    {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
        if (snap == INVALID_HANDLE_VALUE) {
            wchar_t buf[128];
            swprintf_s(buf, L"FAIL: Module snapshot err=%lu (run as Admin?)", GetLastError());
            diag(buf);
            close(); return false;
        }
        MODULEENTRY32W me{ .dwSize = sizeof(me) };
        if (Module32FirstW(snap, &me)) {
            do {
                if (_wcsicmp(me.szModule, L"GameAssembly.dll") == 0) {
                    base_ = reinterpret_cast<uintptr_t>(me.modBaseAddr);
                    module_size_ = me.modBaseSize;
                    break;
                }
            } while (Module32NextW(snap, &me));
        }
        CloseHandle(snap);
    }

    if (!base_) {
        diag(L"FAIL: GameAssembly.dll not found in module list.\nIs the game fully loaded?");
        close(); return false;
    }
    return true;
}

void Memory::close() {
    if (process_ && process_ != INVALID_HANDLE_VALUE) {
        CloseHandle(process_);
        process_ = nullptr;
    }
    base_ = 0;
    module_size_ = 0;
}
