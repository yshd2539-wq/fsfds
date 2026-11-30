#include "resolver.h"
#include "memory.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <cstdio>

using json = nlohmann::json;

std::string BuildFingerprint::to_string() const {
    char buf[96];
    snprintf(buf, sizeof(buf), "ts=%08X soi=%08X map=%llX",
             pe_timestamp, pe_size_of_image, (unsigned long long)mapped_size);
    return buf;
}

// Straight out of the PE headers of the mapped image — documented layout, not
// anything game-specific:
//   0x3C            e_lfanew
//   e_lfanew+0      "PE\0\0"
//   e_lfanew+4      COFF: Machine(2) NumberOfSections(2) TimeDateStamp(4)
//   e_lfanew+0x18   OptionalHeader, SizeOfImage at +0x38 of it (PE32+)
static bool read_fingerprint(BuildFingerprint& out) {
    auto& mem = Memory::get();
    const uintptr_t base = mem.base();
    if (!base) return false;

    uint16_t mz = 0;
    if (!mem.read(base, mz) || mz != 0x5A4D) return false; // 'MZ'

    int32_t e_lfanew = 0;
    if (!mem.read(base + 0x3C, e_lfanew)) return false;
    if (e_lfanew <= 0 || e_lfanew > 0x1000) return false;

    uint32_t pe_sig = 0;
    if (!mem.read(base + e_lfanew, pe_sig) || pe_sig != 0x00004550) return false; // 'PE\0\0'

    if (!mem.read(base + e_lfanew + 8, out.pe_timestamp)) return false;

    uint16_t magic = 0;
    if (!mem.read(base + e_lfanew + 0x18, magic)) return false;
    if (magic != 0x20B) return false; // PE32+ only; this is an x64 tool

    if (!mem.read(base + e_lfanew + 0x18 + 0x38, out.pe_size_of_image)) return false;

    out.mapped_size = (uint64_t)mem.module_size();
    return true;
}

static bool load_pin(const std::string& path, BuildFingerprint& out, std::string& catalog) {
    std::ifstream f(path);
    if (!f.is_open()) return false;
    json j;
    try { f >> j; } catch (...) { return false; }

    try {
        if (j.contains("catalog_version")) catalog = j["catalog_version"].get<std::string>();
        if (!j.contains("fingerprint")) return false;
        auto& fp = j["fingerprint"];
        out.pe_timestamp     = fp.value("pe_timestamp",     0u);
        out.pe_size_of_image = fp.value("pe_size_of_image", 0u);
        out.mapped_size      = fp.value("mapped_size",      0ull);
    } catch (...) { return false; }

    return !out.empty();
}

Resolver::State Resolver::init(const std::string& pin_path) {
    catalog_version_ = CATALOG_VERSION_EXPECTED;

    if (!read_fingerprint(current_)) {
        // Can't even read the PE header: assume nothing.
        current_ = {};
        state_ = State::Unverified;
        return state_;
    }

    if (!load_pin(pin_path, expected_, catalog_version_)) {
        expected_ = {};
        state_ = State::Unverified;   // nothing pinned yet
        return state_;
    }

    state_ = (expected_ == current_) ? State::Verified : State::Mismatch;
    return state_;
}

bool Resolver::pin_current(const std::string& pin_path) {
    if (current_.empty()) return false;

    json j;
    j["catalog_version"] = CATALOG_VERSION_EXPECTED;
    j["fingerprint"] = {
        {"pe_timestamp",     current_.pe_timestamp},
        {"pe_size_of_image", current_.pe_size_of_image},
        {"mapped_size",      current_.mapped_size},
    };
    j["note"] = "Offsets in offsets.h were read from this build. Re-pin after a game patch only once the offsets have been re-dumped.";

    std::ofstream f(pin_path);
    if (!f.is_open()) return false;
    f << j.dump(4);
    if (!f.good()) return false;

    expected_ = current_;
    state_    = State::Verified;
    return true;
}

const char* Resolver::state_str() const {
    switch (state_) {
        case State::Verified:   return "VERIFIED";
        case State::Mismatch:   return "MISMATCH";
        default:                return "UNVERIFIED";
    }
}
