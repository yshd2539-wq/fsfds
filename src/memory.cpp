#include "memory.h"
#include <cstdio>
#include <cwchar>   // wcslen, wcsstr, wcsncpy_s
#include <cstring>  // _wcslwr_s (MSVC secure CRT)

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
    if (!suffix_len) return false;

    // walk ends in a few thousand regions normally; cap so a non-advancing
    // region list can't park us here forever
    constexpr int MAX_REGIONS = 200000;
    int regions_seen = 0;

    while (regions_seen++ < MAX_REGIONS) {
        MEMORY_BASIC_INFORMATION mbi{};
        SIZE_T ret = 0;
        // NtQueryVirtualMemory class 0 = MemoryBasicInformation
        NTSTATUS s = NtQVM(proc, reinterpret_cast<PVOID>(addr),
                           0, &mbi, sizeof(mbi), &ret);
        if (!NT_SUCCESS(s) || ret < sizeof(mbi)) break;
        if (mbi.RegionSize == 0) break; // wouldn't advance

        if (mbi.Type == MEM_IMAGE && mbi.State == MEM_COMMIT &&
            mbi.BaseAddress == mbi.AllocationBase)
        {
            // Query mapped filename for this region (class 2)
            MFN mfn{};
            SIZE_T rr = 0;
            NTSTATUS sf = NtQVM(proc, mbi.BaseAddress, 2, &mfn, sizeof(mfn), &rr);
            // Len is bytes, from the kernel. Buf[Len/2] = '\0' unbounded smashes
            // the stack as soon as the name fills Buf.
            constexpr size_t BUF_CAP = sizeof(mfn.Buf) / sizeof(wchar_t);
            if (NT_SUCCESS(sf) && mfn.Name.Len > 0 && mfn.Name.Buf) {
                size_t chars = mfn.Name.Len / sizeof(wchar_t);
                if (chars >= BUF_CAP) chars = BUF_CAP - 1;
                mfn.Name.Buf[chars] = L'\0';
                size_t name_len = wcslen(mfn.Name.Buf);
                if (name_len >= suffix_len) {
                    const wchar_t* tail = mfn.Name.Buf + name_len - suffix_len;
                    if (_wcsicmp(tail, dll_suffix) == 0) {
                        // Found — now sum up all committed pages of this allocation
                        uintptr_t alloc_base = reinterpret_cast<uintptr_t>(mbi.AllocationBase);
                        uintptr_t total_size = 0;
                        uintptr_t scan = alloc_base;
                        int sub_regions = 0;
                        while (sub_regions++ < MAX_REGIONS) {
                            MEMORY_BASIC_INFORMATION m2{};
                            SIZE_T r2 = 0;
                            NTSTATUS s2 = NtQVM(proc, reinterpret_cast<PVOID>(scan),
                                                0, &m2, sizeof(m2), &r2);
                            if (!NT_SUCCESS(s2) || r2 < sizeof(m2)) break;
                            // zero size => scan never moves => startup hang
                            if (m2.RegionSize == 0) break;
                            if (reinterpret_cast<uintptr_t>(m2.AllocationBase) != alloc_base) break;
                            total_size += m2.RegionSize;
                            scan += m2.RegionSize;
                        }
                        out_base = alloc_base;
                        out_size = total_size;
                        return total_size != 0;
                    }
                }
            }
        }

        uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= addr) break; // overflow / no progress
        addr = next;
    }
    return false;
}

// exact name wins over substring, so RobRun.exe beats RobRunLauncher.exe
static DWORD find_pid(const wchar_t* exact_name, bool allow_substring) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    DWORD exact_pid = 0, loose_pid = 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exact_name) == 0) {
                exact_pid = pe.th32ProcessID;
                break;
            }
            if (allow_substring && !loose_pid) {
                // renamed / suffixed exe still attaches
                wchar_t hay[MAX_PATH], needle[MAX_PATH];
                wcsncpy_s(hay, pe.szExeFile, _TRUNCATE);
                wcsncpy_s(needle, exact_name, _TRUNCATE);
                _wcslwr_s(hay, MAX_PATH);
                _wcslwr_s(needle, MAX_PATH);
                // drop the .exe so "robrun" matches too
                size_t nl = wcslen(needle);
                if (nl > 4 && _wcsicmp(needle + nl - 4, L".exe") == 0) needle[nl - 4] = L'\0';
                if (wcslen(needle) >= 4 && wcsstr(hay, needle))
                    loose_pid = pe.th32ProcessID;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return exact_pid ? exact_pid : loose_pid;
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

    // process snapshot is fine, it's only the module snapshot EAC blocks
    DWORD pid = find_pid(process_name, /*allow_substring=*/true);
    if (!pid) return false;

    // Minimal handle — PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ only.
    // EAC allows this; PROCESS_VM_WRITE is refused and never requested.
    process_ = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (!process_ || process_ == INVALID_HANDLE_VALUE) {
        process_ = nullptr;
        return false;
    }
    pid_ = pid;

    // Find GameAssembly.dll by scanning VA regions with NtQueryVirtualMemory.
    // TH32CS_SNAPMODULE is blocked by EAC (ERROR_ACCESS_DENIED) even as admin;
    // NtQueryVirtualMemory class 2 (MemoryMappedFilenameInformation) is not.
    if (!find_module_by_scan(process_, NtQVM, L"GameAssembly.dll", base_, module_size_)) {
        close();
        return false;
    }

    // bad size => addr_in_module rejects every klass => every entity read dies
    // quietly. GameAssembly is tens of MB; 1MB..2GB is already generous.
    if (module_size_ < 0x100000ull || module_size_ > 0x80000000ull) {
        close();
        return false;
    }
    return true;
}


void Memory::close() {
    if (process_ && process_ != INVALID_HANDLE_VALUE) {
        CloseHandle(process_);
    }
    process_ = nullptr;
    pid_         = 0;
    base_        = 0;
    module_size_ = 0;
    // nt_read_ stays — ntdll export, good for our whole lifetime
}
