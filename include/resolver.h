#pragma once
#include <cstdint>
#include <string>

// Catalog the offsets in offsets.h were taken from.
static constexpr const char* CATALOG_VERSION_EXPECTED = "2026.11.23.11.50.55";

// Fingerprint of the GameAssembly.dll those offsets were read out of.
// PE TimeDateStamp + SizeOfImage + the mapped size we measure: all three move
// when Kefir ships a build, none of them are game offsets, so pinning them
// costs nothing and catches a patch before a stale offset does.
struct BuildFingerprint {
    uint32_t  pe_timestamp = 0;
    uint32_t  pe_size_of_image = 0;
    uint64_t  mapped_size = 0;

    bool empty() const {
        return pe_timestamp == 0 && pe_size_of_image == 0 && mapped_size == 0;
    }
    bool operator==(const BuildFingerprint& o) const {
        return pe_timestamp == o.pe_timestamp
            && pe_size_of_image == o.pe_size_of_image
            && mapped_size == o.mapped_size;
    }
    std::string to_string() const;
};

class Resolver {
public:
    // Unverified is NOT the same as Verified: nothing has been pinned yet, so we
    // cannot claim the offsets match this build. It is also not Mismatch, which
    // is a positive detection. Three states, no pretending.
    enum class State { Unverified, Verified, Mismatch };

    static Resolver& get() { static Resolver inst; return inst; }

    // Reads the fingerprint out of the attached module and compares it against
    // the pin file. Call after Memory::init(). pin_path may not exist.
    State init(const std::string& pin_path);

    // Writes the running build's fingerprint to the pin file, so the next launch
    // can actually detect a patch. Only ever called when the user asks.
    bool pin_current(const std::string& pin_path);

    State       state()        const { return state_; }
    bool        version_ok()   const { return state_ != State::Mismatch; }
    const char* state_str()    const;

    const BuildFingerprint& current()  const { return current_; }
    const BuildFingerprint& expected() const { return expected_; }
    const std::string& catalog_version() const { return catalog_version_; }

    void set_game_model_va(uintptr_t va) { game_model_va_ = va; }
    uintptr_t game_model_va() const { return game_model_va_; }
    bool game_model_ready() const { return game_model_va_ != 0; }

private:
    Resolver() = default;

    State            state_ = State::Unverified;
    BuildFingerprint current_{};
    BuildFingerprint expected_{};
    std::string      catalog_version_ = CATALOG_VERSION_EXPECTED;
    uintptr_t        game_model_va_ = 0;
};
