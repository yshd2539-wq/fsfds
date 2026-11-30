#pragma once
#include <cstdint>
#include "gaster_math.h"

// GOM (Game Object Manager) chain walker.
// Finds GameModel* via IL2CPP static field sig scan, then walks:
//   GameModel → BattleModel → BattleEntitiesModel
//
// EAC vector: read-only, no writes, no injection.

struct BattleState {
    uintptr_t game_model      = 0;
    uintptr_t battle_model    = 0;
    uintptr_t battle_entities = 0;
    uintptr_t world_entities  = 0;
    uintptr_t vehicles_client = 0;
    uintptr_t battle_camera   = 0;
    uintptr_t local_player    = 0; // PlayerEntityModel*
    bool      in_battle       = false;
};

class GOM {
public:
    static GOM& get() { static GOM inst; return inst; }

    // Called once after memory.init(). Sig-scans for GameModel static field VA.
    // Returns false if signature not found (patch changed it).
    bool find_game_model();

    // Called every frame. Walks chain, populates BattleState.
    // Returns false if not in battle or chain broken.
    bool update(BattleState& out);

    // Camera data for W2S
    bool read_camera(Vec3& pos, Quat& rot) const;

private:
    GOM() = default;

    // Signature scan inside GameAssembly.dll .data/.rdata for the static
    // Il2CppObject** that holds GameModel.
    // Pattern: Kefir uses a standard IL2CPP static field accessor —
    // sig scan for the TypeInfo pointer of GameModel, then resolve the
    // static field address from the TypeInfo's static_fields pointer.
    // This avoids hardcoding an RVA that changes every patch.
    uintptr_t scan_for_game_model_ptr();

    uintptr_t game_model_ptr_va_ = 0; // VA of the pointer, not the object
};
