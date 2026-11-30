#pragma once
#include "gaster_math.h"
#include "gom.h"
#include <vector>
#include <cstdint>
#include <string>

// EAC vector: read-only RPM, no writes.

// ── Player data ──────────────────────────────────────────────────────────────
struct PlayerData {
    uintptr_t server_model  = 0; // BattleCharacterModel*
    uintptr_t client_model  = 0; // PlayerClientModel*
    int64_t   public_id     = 0;
    int32_t   entity_id     = 0;
    Vec3      position      = {};
    float     yaw           = 0.f;
    bool      is_dead       = false;
    bool      has_armor     = false;
    bool      in_vehicle    = false;
    bool      is_valid      = false;
};

// ── Vehicle data ─────────────────────────────────────────────────────────────
struct VehicleData {
    uintptr_t vehicle_client = 0; // VehicleClientModel*
    uintptr_t car_model      = 0; // CarModel* (server)
    uintptr_t car_client     = 0; // CarClientModel*
    int32_t   car_id         = 0;
    Vec3      position       = {};
    float     yaw            = 0.f;
    float     speed_kmh      = 0.f; // from CarClientModel.Speed
    bool      engine_on      = false;
    int32_t   rpm            = 0;
    int32_t   gear           = 0;
    bool      is_valid       = false;
};

// ── Camera ──────────────────────────────────────────────────────────────────
struct CameraData {
    Vec3 position   = {};
    Quat rotation   = {};
    Vec3 forward    = {};
    bool is_valid   = false;
};

// ── World objects ────────────────────────────────────────────────────────────
struct ContainerData {
    int32_t  id       = 0;
    Vec3     position = {};
    bool     is_valid = false;
};

// ── Loot data (ILootModel — dropped world bags) ───────────────────────────────
// Source: LootModel.<Id>=0x10, <Transform>=0x20 → ITransformModel* (TransformModel layout)
// EAC vector: read-only RPM — no writes.
struct LootData {
    int32_t  id       = 0;    // <Id>k__BackingField (inline int32)
    Vec3     position = {};   // from TransformModel._x/_y/_z → IPrimitiveData<float>
    float    dist     = 0.f;  // filled by reader from local player pos
    bool     is_valid = false;
};

// ── EntityReader ─────────────────────────────────────────────────────────────
namespace EntityReader {

// Read local player position and state
bool read_local_player(const BattleState& bs, PlayerData& out);

// Read all remote players from WorldEntitiesModel._battleCharacters dict
// Returns list of valid players (excludes local player by entity_id)
std::vector<PlayerData> read_all_players(const BattleState& bs, int32_t local_id);

// Read all cars from VehiclesClientModel._vehicles dict
std::vector<VehicleData> read_all_vehicles(const BattleState& bs);

// Read camera
bool read_camera(const BattleState& bs, CameraData& out);

// Read containers from WorldEntitiesModel._containers dict
std::vector<ContainerData> read_containers(const BattleState& bs);

// Read all dropped loot bags from WorldEntitiesModel._loots dict (0x38)
// LootModel.<Transform> (0x20) → TransformModel → IPrimitiveData<float> x/y/z
std::vector<LootData> read_all_loots(const BattleState& bs, const Vec3& local_pos);

// Helpers
bool read_player_at(uintptr_t bcm, PlayerData& out);
bool read_vehicle_client_at(uintptr_t vcl, VehicleData& out);

} // namespace EntityReader
