#pragma once
#include <cstdint>
#include <string>
#include <optional>

// Catalog version pinned to this build.
// Mismatch → degraded read-only mode + banner. Never silently wrong.
static constexpr const char* CATALOG_VERSION_EXPECTED = "2026.11.23.11.50.55";

struct GameOffsets {
    // GOM → GameModel pointer (resolved by sig scan at runtime)
    uintptr_t gom_game_model_ptr = 0; // address of the Il2Cpp static field holding GameModel*
};

class Resolver {
public:
    static Resolver& get() { static Resolver inst; return inst; }

    // Load offsets and validate catalog version.
    // Returns false if version mismatch (caller must gate features).
    bool init(const std::string& catalog_version_found);

    bool version_ok() const { return version_ok_; }
    const std::string& catalog_version() const { return catalog_version_; }

    // GOM: GameModel* is a static Il2CppObject* inside GameAssembly.dll.
    // The exact RVA is resolved by sig scan in gom.cpp.
    // Resolver stores the resolved runtime VA once found.
    void set_game_model_va(uintptr_t va) { game_model_va_ = va; }
    uintptr_t game_model_va() const { return game_model_va_; }
    bool game_model_ready() const { return game_model_va_ != 0; }

private:
    Resolver() = default;
    bool version_ok_ = false;
    std::string catalog_version_;
    uintptr_t game_model_va_ = 0;
};
