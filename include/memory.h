#pragma once
// Include Windows.h first (gives us HANDLE, PVOID, SIZE_T, STILL_ACTIVE, etc.)
// Then pull in winternl.h for NTSTATUS / NTAPI.
// Do NOT use WIN32_NO_STATUS — it suppresses STILL_ACTIVE / STATUS_PENDING too.
#include <Windows.h>
#include <winternl.h>
// NT_SUCCESS is defined in winternl.h but guard anyway for SDK variations.
#ifndef NT_SUCCESS
#  define NT_SUCCESS(Status) (((NTSTATUS)(Status)) >= 0)
#endif
// NtReadVirtualMemory is in winternl.h but only as an opaque forward on some
// SDK versions. We re-declare its prototype ourselves to be safe.
#ifdef NtReadVirtualMemory
#  undef NtReadVirtualMemory
#endif
#include <TlHelp32.h>
#include <cstdint>
#include <string>
#include <vector>

// EAC vector: PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ only.
// No PROCESS_VM_WRITE, no PROCESS_VM_OPERATION, no thread creation.
// NtReadVirtualMemory used directly to avoid some usermode hooks on ReadProcessMemory.

using NtReadVirtualMemory_t = NTSTATUS(NTAPI*)(
    HANDLE ProcessHandle,
    PVOID  BaseAddress,
    PVOID  Buffer,
    SIZE_T BufferSize,
    PSIZE_T NumberOfBytesRead
);

class Memory {
public:
    static Memory& get() { static Memory inst; return inst; }

    bool init(const wchar_t* process_name);
    void close();

    bool is_valid() const { return process_ != nullptr && process_ != INVALID_HANDLE_VALUE; }
    // Returns false if the game process has exited
    bool is_alive() const {
        if (!is_valid()) return false;
        DWORD exit_code = STILL_ACTIVE;
        GetExitCodeProcess(process_, &exit_code);
        return exit_code == STILL_ACTIVE;
    }
    uintptr_t base() const { return base_; }
    uintptr_t module_size() const { return module_size_; }

    // Returns false on partial read or size mismatch. Partial read == failure.
    template<typename T>
    bool read(uintptr_t addr, T& out) const {
        if (!addr || !is_valid()) return false;
        SIZE_T bytes_read = 0;
        NTSTATUS st = nt_read_(process_, reinterpret_cast<PVOID>(addr),
                               &out, sizeof(T), &bytes_read);
        return NT_SUCCESS(st) && bytes_read == sizeof(T);
    }

    bool read_buf(uintptr_t addr, void* buf, size_t size) const {
        if (!addr || !is_valid() || !buf || !size) return false;
        SIZE_T bytes_read = 0;
        NTSTATUS st = nt_read_(process_, reinterpret_cast<PVOID>(addr),
                               buf, size, &bytes_read);
        return NT_SUCCESS(st) && bytes_read == size;
    }

    // Read a pointer-sized value and check it falls inside GameAssembly
    bool read_ptr(uintptr_t addr, uintptr_t& out) const {
        if (!read(addr, out)) return false;
        if (!out) return false;
        return true; // Caller must do plausibility check
    }

    // Follow a chain of pointer offsets. Returns false at first bad hop.
    bool chain(uintptr_t base_addr, const std::vector<uintptr_t>& offsets, uintptr_t& out) const {
        uintptr_t cur = base_addr;
        for (size_t i = 0; i < offsets.size(); ++i) {
            uintptr_t next = 0;
            if (!read(cur + offsets[i], next)) return false;
            if (!next) return false;
            cur = (i + 1 < offsets.size()) ? next : (next);
            if (i + 1 < offsets.size()) cur = next;
            else { out = next; return true; }
        }
        out = cur;
        return true;
    }

    bool addr_in_module(uintptr_t addr) const {
        return base_ && addr >= base_ && addr < base_ + module_size_;
    }

private:
    Memory() = default;
    ~Memory() { close(); }
    Memory(const Memory&) = delete;
    Memory& operator=(const Memory&) = delete;

    HANDLE process_ = nullptr;
    uintptr_t base_ = 0;
    uintptr_t module_size_ = 0;
    NtReadVirtualMemory_t nt_read_ = nullptr;
};
