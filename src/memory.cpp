#include "memory.h"
#include <cstdio>

// NtQueryVirtualMemory — used to walk regions without TH32CS_SNAPMODULE
// (which EAC blocks with ERROR_ACCESS_DENIED on the game process).
using NtQueryVirtualMemory_t = NTSTATUS(NTAPI*)(
    HANDLE, PVOID, int, PVOID, SIZE_T, PSIZE_T);

// Scan the remote process VA space for a PE image whose mapped filename ends
// with the given suffix (case-insensitive wide string, e.g. L"GameAssembly.dll").
// Returns the region base and size on success.
static bool find_module_by_scan(HANDLE proc,
                                NtQueryVirtualMemory_t NtQVM,
                                const wchar_t* dll_suffix,
                                uintptr_t& out_base,
                                uintptr_t& out_size)
{
    // MemoryMappedFilenameInformation = 2
    struct UNICODE_STRING_LOCAL { USHORT Len, MaxLen; PWSTR Buf; };
    struct MFN { UNICODE_STRING_LOCAL Name; wchar_t Buf[MAX_PATH + 4]; };

    uintptr_t addr = 0;
    size_t suffix_len = wcslen(dll_suffix);

    while (true) {
        MEMORY_BASIC_INFORMATION mbi{};
        SIZE_T ret = 0;
        // NtQueryVirtualMemory class 0 = MemoryBasicInformation
        NTSTATUS s = NtQVM(proc, reinterpret_cast<PVOID>(addr),
                           0, &mbi, sizeof(mbi), &ret);
        if (!NT_SUCCESS(s) || ret < sizeof(mbi)) break;

        if (mbi.Type == MEM_IMAGE && mbi.State == MEM_COMMIT &&
            mbi.BaseAddress == mbi.AllocationBase)
        {
            // Query mapped filename for this region (class 2)
            MFN mfn{};
            SIZE_T rr = 0;
            NTSTATUS sf = NtQVM(proc, mbi.BaseAddress, 2, &mfn, sizeof(mfn), &rr);
            if (NT_SUCCESS(sf) && mfn.Name.Len > 0) {
                mfn.Name.Buf[mfn.Name.Len / sizeof(wchar_t)] = L'\0';
                size_t name_len = wcslen(mfn.Name.Buf);
                if (name_len >= suffix_len) {
                    const wchar_t* tail = mfn.Name.Buf + name_len - suffix_len;
                    if (_wcsicmp(tail, dll_suffix) == 0) {
                        // Found — now sum up all committed pages of this allocation
                        uintptr_t alloc_base = reinterpret_cast<uintptr_t>(mbi.AllocationBase);
                        uintptr_t total_size = 0;
                        uintptr_t scan = alloc_base;
                        while (true) {
                            MEMORY_BASIC_INFORMATION m2{};
                            SIZE_T r2 = 0;
                            NTSTATUS s2 = NtQVM(proc, reinterpret_cast<PVOID>(scan),
                                                0, &m2, sizeof(m2), &r2);
                            if (!NT_SUCCESS(s2) || r2 < sizeof(m2)) break;
                            if (reinterpret_cast<uintptr_t>(m2.AllocationBase) != alloc_base) break;
                            total_size += m2.RegionSize;
                            scan += m2.RegionSize;
                        }
                        out_base = alloc_base;
                        out_size = total_size;
                        return true;
                    }
                }
            }
        }

        uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= addr) break; // overflow guard
        addr = next;
    }
    return false;
}

bool Memory::init(const wchar_t* process_name) {
    // Load NT functions directly from ntdll
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) return false;

    nt_read_ = reinterpret_cast<NtReadVirtualMemory_t>(
        GetProcAddress(ntdll, "NtReadVirtualMemory"));
    if (!nt_read_) return false;

    auto NtQVM = reinterpret_cast<NtQueryVirtualMemory_t>(
        GetProcAddress(ntdll, "NtQueryVirtualMemory"));
    if (!NtQVM) return false;

    // Find PID via process snapshot (this is allowed — only module snapshot is blocked)
    DWORD pid = 0;
    {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) return false;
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
    if (!pid) return false;

    // Minimal handle — PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ only.
    // EAC allows this; PROCESS_VM_WRITE is refused and never requested.
    process_ = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (!process_ || process_ == INVALID_HANDLE_VALUE) return false;

    // Find GameAssembly.dll by scanning VA regions with NtQueryVirtualMemory.
    // TH32CS_SNAPMODULE is blocked by EAC (ERROR_ACCESS_DENIED) even as admin;
    // NtQueryVirtualMemory class 2 (MemoryMappedFilenameInformation) is not.
    if (!find_module_by_scan(process_, NtQVM, L"GameAssembly.dll", base_, module_size_)) {
        close();
        return false;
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
