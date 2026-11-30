#include "entity_reader.h"
#include "memory.h"
#include "offsets.h"
#include <algorithm>
#include <cmath>

using namespace offsets;

// ── IL2CPP Dictionary<int,T*> iteration ──────────────────────────────────────
// Layout (confirmed standard Unity 2021+ IL2CPP):
//   Dictionary object (Il2CppObject header = 0x10)
//     +0x10  _buckets*  (int[])
//     +0x18  _entries*  (Entry[])  ← DICT_ENTRIES
//     +0x40  _count     (int)      ← DICT_COUNT
//   Entry<int,ptr> = 0x18 bytes:
//     +0x00  hashCode (int)
//     +0x04  next     (int)
//     +0x08  key      (int, padded to 8)
//     +0x10  value    (ptr, 8 bytes)   ← DICT_ENTRY_VALUE

struct DictEntry {
    int32_t  hash_code;
    int32_t  next;
    int32_t  key;
    int32_t  _pad;
    uintptr_t value;
};
static_assert(sizeof(DictEntry) == DICT_ENTRY_SIZE, "DictEntry size mismatch");

static bool dict_read_entries(uintptr_t dict_ptr,
                               std::vector<std::pair<int32_t, uintptr_t>>& out) {
    auto& mem = Memory::get();
    if (!dict_ptr) return false;

    int32_t count = 0;
    if (!mem.read(dict_ptr + DICT_COUNT, count) || count <= 0 || count > 512) return false;

    uintptr_t entries_arr = 0; // Il2CppArray*
    if (!mem.read(dict_ptr + DICT_ENTRIES, entries_arr) || !entries_arr) return false;

    // Il2CppArray.max_length at +0x18
    uint32_t arr_len = 0;
    if (!mem.read(entries_arr + 0x18, arr_len) || arr_len == 0 || arr_len > 1024) return false;

    uintptr_t data_start = entries_arr + ARRAY_DATA;

    out.reserve(count);
    for (uint32_t i = 0; i < arr_len; ++i) {
        DictEntry entry{};
        if (!mem.read_buf(data_start + i * DICT_ENTRY_SIZE, &entry, sizeof(entry))) continue;
        // hashCode == -1 means free slot
        if (entry.hash_code < 0) continue;
        if (!entry.value) continue;
        out.emplace_back(entry.key, entry.value);
    }
    return !out.empty();
}

// ── Read position from BattleCharacterModel.Transform ────────────────────────
static bool read_bcm_position(uintptr_t bcm, Vec3& pos, float& yaw) {
    auto& mem = Memory::get();

    uintptr_t transform = 0;
    if (!mem.read(bcm + BCM_TRANSFORM, transform) || !transform) return false;

    // TransformModel: each axis is IPrimitiveData<float>* at TM_X_DATA etc.
    // Float value = *(*ptr + PRIMITIVE_DATA_VALUE)
    uintptr_t x_data = 0, y_data = 0, z_data = 0, ry_data = 0;
    if (!mem.read(transform + TM_X_DATA,  x_data)  || !x_data)  return false;
    if (!mem.read(transform + TM_Y_DATA,  y_data)  || !y_data)  return false;
    if (!mem.read(transform + TM_Z_DATA,  z_data)  || !z_data)  return false;
    if (!mem.read(transform + TM_RY_DATA, ry_data) || !ry_data) return false;

    if (!mem.read(x_data  + PRIMITIVE_DATA_VALUE, pos.x)) return false;
    if (!mem.read(y_data  + PRIMITIVE_DATA_VALUE, pos.y)) return false;
    if (!mem.read(z_data  + PRIMITIVE_DATA_VALUE, pos.z)) return false;
    if (!mem.read(ry_data + PRIMITIVE_DATA_VALUE, yaw))   return false;

    if (!pos.is_plausible()) return false;
    return true;
}

// ── Read IPrimitiveModel<bool> value ─────────────────────────────────────────
// IPrimitiveModel<bool> holds IPrimitiveData<bool>* _data at +0x0 (after header).
// PrimitiveData<bool>._defaultValue at object+0x10.
static bool read_primitive_bool(uintptr_t ipm_ptr) {
    auto& mem = Memory::get();
    if (!ipm_ptr) return false;
    uintptr_t data_ptr = 0;
    if (!mem.read(ipm_ptr + 0x10, data_ptr) || !data_ptr) return false; // _data at +0x10 (hdr)
    bool val = false;
    mem.read(data_ptr + PRIMITIVE_DATA_VALUE, val);
    return val;
}

// ── EntityReader implementations ─────────────────────────────────────────────

bool EntityReader::read_player_at(uintptr_t bcm, PlayerData& out) {
    auto& mem = Memory::get();
    out = {};
    if (!bcm) return false;

    // Validate klass ptr
    uintptr_t klass = 0;
    if (!mem.read(bcm, klass) || !Memory::get().addr_in_module(klass)) return false;

    int32_t id = 0;
    if (!mem.read(bcm + BCM_ID, id)) return false;
    out.entity_id = id;
    out.server_model = bcm;

    if (!read_bcm_position(bcm, out.position, out.yaw)) return false;

    // IsDead: IPrimitiveModel<bool>*
    uintptr_t is_dead_ptr = 0;
    mem.read(bcm + BCM_IS_DEAD, is_dead_ptr);
    out.is_dead = is_dead_ptr ? read_primitive_bool(is_dead_ptr) : false;

    // HasArmor
    uintptr_t has_armor_ptr = 0;
    mem.read(bcm + BCM_HAS_ARMOR, has_armor_ptr);
    out.has_armor = has_armor_ptr ? read_primitive_bool(has_armor_ptr) : false;

    // InVehicle — just check if InVehicleModel ptr is non-null and readable
    uintptr_t in_vehicle_ptr = 0;
    mem.read(bcm + BCM_IN_VEHICLE, in_vehicle_ptr);
    out.in_vehicle = (in_vehicle_ptr != 0);

    out.is_valid = true;
    return true;
}

bool EntityReader::read_local_player(const BattleState& bs, PlayerData& out) {
    auto& mem = Memory::get();
    out = {};
    if (!bs.local_player) return false;

    // local_player is PlayerEntityModel*
    uintptr_t server_model = 0;
    if (!mem.read(bs.local_player + PEM_SERVER_MODEL, server_model) || !server_model) return false;

    int64_t public_id = 0;
    mem.read(bs.local_player + PEM_PUBLIC_ID, public_id);

    if (!read_player_at(server_model, out)) return false;
    out.public_id = public_id;
    return true;
}

std::vector<PlayerData> EntityReader::read_all_players(const BattleState& bs, int32_t local_id) {
    std::vector<PlayerData> result;
    if (!bs.world_entities) return result;

    std::vector<std::pair<int32_t, uintptr_t>> entries;
    if (!dict_read_entries(bs.world_entities + WEM_BATTLE_CHARS, entries)) return result;

    for (auto& [key, bcm] : entries) {
        if (!bcm) continue;
        PlayerData pd;
        if (!read_player_at(bcm, pd)) continue;
        if (pd.entity_id == local_id) continue; // skip self
        result.push_back(pd);
    }
    return result;
}

std::vector<VehicleData> EntityReader::read_all_vehicles(const BattleState& bs) {
    std::vector<VehicleData> result;
    if (!bs.vehicles_client) return result;

    // VehiclesClientModel._vehicles → Dictionary<int, VehicleClientModel*>
    std::vector<std::pair<int32_t, uintptr_t>> entries;
    if (!dict_read_entries(bs.vehicles_client + VCM_DICT, entries)) return result;

    auto& mem = Memory::get();

    for (auto& [key, vcl] : entries) {
        if (!vcl) continue;
        VehicleData vd;
        vd.vehicle_client = vcl;

        // Position from SetMovementModel
        uintptr_t smm = 0;
        if (!mem.read(vcl + VCL_POSITION, smm) || !smm) continue;
        if (!mem.read(smm + SMM_X, vd.position.x)) continue;
        if (!mem.read(smm + SMM_Y, vd.position.y)) continue;
        if (!mem.read(smm + SMM_Z, vd.position.z)) continue;
        if (!vd.position.is_plausible()) continue;

        // Rotation yaw from VehicleRotationModel
        uintptr_t vrm = 0;
        if (!mem.read(vcl + VCL_ROTATION, vrm) || !vrm) continue;
        mem.read(vrm + VRM_YAW, vd.yaw);

        // CarClientModel for speed and engine
        // VehiclesClientModel holds VehicleClientModel, not CarClientModel directly.
        // CarClientModel is a subclass; it starts at the same address (vtable differs).
        // Treat vcl as CarClientModel — CCM_ENGINE and CCM_SPEED offsets apply.
        mem.read(vcl + CCM_SPEED, vd.speed_kmh); // m/s, multiply by 3.6 for km/h display
        vd.speed_kmh *= 3.6f;

        uintptr_t engine = 0;
        if (mem.read(vcl + CCM_ENGINE, engine) && engine) {
            mem.read(engine + ENG_IS_ON, vd.engine_on);
            mem.read(engine + ENG_RPM, vd.rpm);
            mem.read(engine + ENG_CURRENT_GEAR, vd.gear);
        }

        // Server-side CarModel for id and owner
        uintptr_t server_car = 0;
        if (mem.read(vcl + CCM_SERVER_MODEL, server_car) && server_car) {
            vd.car_model = server_car;
            mem.read(server_car + CARM_ID, vd.car_id);
        }

        vd.is_valid = true;
        result.push_back(vd);
    }
    return result;
}

bool EntityReader::read_camera(const BattleState& bs, CameraData& out) {
    auto& mem = Memory::get();
    out = {};
    if (!bs.battle_camera) return false;

    // BattleCameraModel: Position (Vec3 inline), Orientation (Quaternion inline)
    if (!mem.read_buf(bs.battle_camera + CAM_POSITION, &out.position, sizeof(Vec3))) return false;
    if (!mem.read_buf(bs.battle_camera + CAM_ORIENTATION, &out.rotation, sizeof(Quat))) return false;
    if (!mem.read_buf(bs.battle_camera + CAM_FORWARD, &out.forward, sizeof(Vec3))) return false;

    if (!out.position.is_plausible()) return false;
    out.is_valid = true;
    return true;
}

// ── read_all_loots ────────────────────────────────────────────────────────────
// WEM._loots (0x38) → Dictionary<int, ILootModel*>
//   entry.value = LootModel*
//   LootModel + LM_ID     (0x10) → int32 (inline)
//   LootModel + LM_TRANSFORM (0x20) → ITransformModel* (== TransformModel*)
//   TransformModel + TM_X_DATA (0x10) → IPrimitiveData<float>* → +0x10 → float x
//   same for TM_Y_DATA (0x18), TM_Z_DATA (0x20)
std::vector<LootData> EntityReader::read_all_loots(const BattleState& bs, const Vec3& local_pos) {
    std::vector<LootData> result;
    if (!bs.world_entities) return result;

    std::vector<std::pair<int32_t, uintptr_t>> entries;
    if (!dict_read_entries(bs.world_entities + WEM_LOOTS, entries)) return result;

    auto& mem = Memory::get();

    for (auto& [key, loot_ptr] : entries) {
        if (!loot_ptr) continue;

        // Validate klass ptr (IL2CPP object header[0] = klass*)
        uintptr_t klass = 0;
        if (!mem.read(loot_ptr, klass) || !mem.addr_in_module(klass)) continue;

        LootData ld;

        // Id: inline int32 at LM_ID (0x10, after Il2CppObject header)
        if (!mem.read(loot_ptr + LM_ID, ld.id)) continue;

        // Transform: ITransformModel* at LM_TRANSFORM (0x20)
        uintptr_t transform = 0;
        if (!mem.read(loot_ptr + LM_TRANSFORM, transform) || !transform) continue;

        // IPrimitiveData<float>* pointers from TransformModel
        uintptr_t x_data = 0, y_data = 0, z_data = 0;
        if (!mem.read(transform + TM_X_DATA, x_data) || !x_data) continue;
        if (!mem.read(transform + TM_Y_DATA, y_data) || !y_data) continue;
        if (!mem.read(transform + TM_Z_DATA, z_data) || !z_data) continue;

        // Float value at IPrimitiveData + PRIMITIVE_DATA_VALUE (0x10)
        if (!mem.read(x_data + PRIMITIVE_DATA_VALUE, ld.position.x)) continue;
        if (!mem.read(y_data + PRIMITIVE_DATA_VALUE, ld.position.y)) continue;
        if (!mem.read(z_data + PRIMITIVE_DATA_VALUE, ld.position.z)) continue;

        if (!ld.position.is_plausible()) continue;

        ld.dist = (ld.position - local_pos).len();
        ld.is_valid = true;
        result.push_back(ld);
    }

    // Sort by distance — closest first for consistent display ordering
    std::sort(result.begin(), result.end(),
              [](const LootData& a, const LootData& b){ return a.dist < b.dist; });

    return result;
}

std::vector<ContainerData> EntityReader::read_containers(const BattleState& bs) {
    std::vector<ContainerData> result;
    if (!bs.world_entities) return result;

    std::vector<std::pair<int32_t, uintptr_t>> entries;
    if (!dict_read_entries(bs.world_entities + WEM_CONTAINERS, entries)) return result;

    // ContainerModel doesn't have a known position field yet — UNKNOWN
    // We store the pointer for now; position resolution needs further dump analysis.
    for (auto& [key, container] : entries) {
        if (!container) continue;
        ContainerData cd;
        cd.id = key;
        // position: UNKNOWN — needs ContainerModel field dump
        cd.is_valid = false; // mark invalid until position is resolved
        result.push_back(cd);
    }
    return result;
}
