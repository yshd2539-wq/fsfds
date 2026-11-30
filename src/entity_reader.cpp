#include "entity_reader.h"
#include "memory.h"
#include "offsets.h"
#include <algorithm>
#include <cmath>

using namespace offsets;

// ── Dictionary<int,T*> iteration ─────────────────────────────────────────────
// Entry<int32,ptr>, 0x18 bytes. hashCode<0 = free slot.
struct DictEntry {
    int32_t   hash_code;
    int32_t   next;
    int32_t   key;
    int32_t   _pad;
    uintptr_t value;
};
static_assert(sizeof(DictEntry) == DICT_ENTRY_SIZE, "DictEntry size mismatch");

// Last probed _count, for the diagnostics tab. -1 = none of the candidates
// validated. Never used to bound iteration.
static int32_t g_last_dict_count = -1;
int32_t entity_reader_last_dict_count() { return g_last_dict_count; }

// Probe the two plausible _count slots, accept one only if it's inside
// [0, cap]. Purely informational.
static int32_t probe_dict_count(uintptr_t dict_ptr, uint32_t cap) {
    auto& mem = Memory::get();
    const uintptr_t cands[] = { DICT_COUNT_CAND_A, DICT_COUNT_CAND_B };
    for (uintptr_t off : cands) {
        int32_t v = 0;
        if (!mem.read(dict_ptr + off, v)) continue;
        if (v >= 0 && (uint32_t)v <= cap) return v;
    }
    return -1;
}

// Bound comes from the entries array's own max_length — _count sits at a
// different offset depending on the corelib rev and isn't worth trusting.
static bool dict_read_entries(uintptr_t dict_ptr,
                               std::vector<std::pair<int32_t, uintptr_t>>& out) {
    auto& mem = Memory::get();
    if (!Memory::plausible_obj_ptr(dict_ptr)) return false;

    // dict itself must be a live managed object
    uintptr_t dict_klass = 0;
    if (!mem.read(dict_ptr, dict_klass) || !mem.addr_in_module(dict_klass)) return false;

    uintptr_t entries_arr = 0;
    if (!mem.read_obj_ptr(dict_ptr + DICT_ENTRIES, entries_arr)) return false;

    uintptr_t arr_len_raw = 0;
    if (!mem.read(entries_arr + ARRAY_MAX_LENGTH, arr_len_raw)) return false;
    if (arr_len_raw == 0 || arr_len_raw > DICT_MAX_ENTRIES) return false;
    uint32_t arr_len = (uint32_t)arr_len_raw;

    g_last_dict_count = probe_dict_count(dict_ptr, arr_len);

    // one read for the whole array beats arr_len syscalls
    std::vector<DictEntry> entries(arr_len);
    if (!mem.read_buf(entries_arr + ARRAY_DATA, entries.data(),
                      (size_t)arr_len * sizeof(DictEntry))) {
        // partial read is a failure, but fall back to per-entry so a single bad
        // page at the tail doesn't cost us the whole dictionary
        out.reserve(32);
        for (uint32_t i = 0; i < arr_len; ++i) {
            DictEntry e{};
            if (!mem.read_buf(entries_arr + ARRAY_DATA + i * sizeof(DictEntry),
                              &e, sizeof(e))) continue;
            if (e.hash_code < 0) continue;
            if (!Memory::plausible_obj_ptr(e.value)) continue;
            out.emplace_back(e.key, e.value);
        }
        return !out.empty();
    }

    out.reserve(arr_len < 64 ? arr_len : 64);
    for (uint32_t i = 0; i < arr_len; ++i) {
        const DictEntry& e = entries[i];
        if (e.hash_code < 0) continue;
        if (!Memory::plausible_obj_ptr(e.value)) continue;
        out.emplace_back(e.key, e.value);
    }
    return !out.empty();
}

// ── Read position from BattleCharacterModel.Transform ────────────────────────
// Each axis is an IPrimitiveData<float>*; the float lives at ptr+0x10.
// yaw is optional — a character with no _ry still has a usable position.
static bool read_bcm_position(uintptr_t bcm, Vec3& pos, float& yaw) {
    auto& mem = Memory::get();

    uintptr_t transform = 0;
    if (!mem.read_obj_ptr(bcm + BCM_TRANSFORM, transform)) return false;

    uintptr_t x_data = 0, y_data = 0, z_data = 0;
    if (!mem.read_obj_ptr(transform + TM_X_DATA, x_data)) return false;
    if (!mem.read_obj_ptr(transform + TM_Y_DATA, y_data)) return false;
    if (!mem.read_obj_ptr(transform + TM_Z_DATA, z_data)) return false;

    if (!mem.read(x_data + PRIMITIVE_DATA_VALUE, pos.x)) return false;
    if (!mem.read(y_data + PRIMITIVE_DATA_VALUE, pos.y)) return false;
    if (!mem.read(z_data + PRIMITIVE_DATA_VALUE, pos.z)) return false;
    if (!pos.is_plausible()) return false;

    yaw = 0.f;
    uintptr_t ry_data = 0;
    if (mem.read_obj_ptr(transform + TM_RY_DATA, ry_data)) {
        float v = 0.f;
        if (mem.read(ry_data + PRIMITIVE_DATA_VALUE, v) && std::isfinite(v))
            yaw = v;
    }
    return true;
}

// IPrimitiveModel<bool> → _data at +0x10 → value at +0x10
static bool read_primitive_bool(uintptr_t ipm_ptr) {
    auto& mem = Memory::get();
    if (!Memory::plausible_obj_ptr(ipm_ptr)) return false;
    uintptr_t data_ptr = 0;
    if (!mem.read_obj_ptr(ipm_ptr + 0x10, data_ptr)) return false;
    uint8_t val = 0;
    if (!mem.read(data_ptr + PRIMITIVE_DATA_VALUE, val)) return false;
    return val != 0;
}

// ── EntityReader implementations ─────────────────────────────────────────────

bool EntityReader::read_player_at(uintptr_t bcm, PlayerData& out) {
    auto& mem = Memory::get();
    out = {};
    if (!Memory::plausible_obj_ptr(bcm)) return false;

    uintptr_t klass = 0;
    if (!mem.read(bcm, klass) || !mem.addr_in_module(klass)) return false;

    // id and position are required; the rest are nice-to-have and must never
    // drop a player off the ESP just because one flag field moved.
    if (!mem.read(bcm + BCM_ID, out.entity_id)) return false;
    out.server_model = bcm;
    if (!read_bcm_position(bcm, out.position, out.yaw)) return false;

    uintptr_t p = 0;
    out.is_dead    = mem.read_obj_ptr(bcm + BCM_IS_DEAD,    p) ? read_primitive_bool(p) : false;
    out.has_armor  = mem.read_obj_ptr(bcm + BCM_HAS_ARMOR,  p) ? read_primitive_bool(p) : false;
    out.in_vehicle = mem.read_obj_ptr(bcm + BCM_IN_VEHICLE, p);

    out.is_valid = true;
    return true;
}

bool EntityReader::read_local_player(const BattleState& bs, PlayerData& out) {
    auto& mem = Memory::get();
    out = {};
    if (!Memory::plausible_obj_ptr(bs.local_player)) return false;

    uintptr_t server_model = 0;
    if (!mem.read_obj_ptr(bs.local_player + PEM_SERVER_MODEL, server_model)) return false;
    if (!read_player_at(server_model, out)) return false;

    mem.read(bs.local_player + PEM_PUBLIC_ID, out.public_id);
    return true;
}

std::vector<PlayerData> EntityReader::read_all_players(const BattleState& bs, int32_t local_id) {
    std::vector<PlayerData> result;
    if (!Memory::plausible_obj_ptr(bs.world_entities)) return result;

    // _battleCharacters is the dict field itself, so deref it first
    uintptr_t dict = 0;
    if (!Memory::get().read_obj_ptr(bs.world_entities + WEM_BATTLE_CHARS, dict)) return result;

    std::vector<std::pair<int32_t, uintptr_t>> entries;
    if (!dict_read_entries(dict, entries)) return result;

    result.reserve(entries.size());
    for (auto& [key, bcm] : entries) {
        PlayerData pd;
        if (!read_player_at(bcm, pd)) continue;
        if (pd.entity_id == local_id) continue;
        result.push_back(pd);
    }
    return result;
}

std::vector<VehicleData> EntityReader::read_all_vehicles(const BattleState& bs) {
    std::vector<VehicleData> result;
    auto& mem = Memory::get();
    if (!Memory::plausible_obj_ptr(bs.vehicles_client)) return result;

    uintptr_t dict = 0;
    if (!mem.read_obj_ptr(bs.vehicles_client + VCM_DICT, dict)) return result;

    std::vector<std::pair<int32_t, uintptr_t>> entries;
    if (!dict_read_entries(dict, entries)) return result;

    result.reserve(entries.size());
    for (auto& [key, vcl] : entries) {
        VehicleData vd;
        if (!Memory::plausible_obj_ptr(vcl)) continue;
        vd.vehicle_client = vcl;

        // position is the only hard requirement — no position, nothing to draw
        uintptr_t smm = 0;
        if (!mem.read_obj_ptr(vcl + VCL_POSITION, smm)) continue;
        if (!mem.read(smm + SMM_X, vd.position.x)) continue;
        if (!mem.read(smm + SMM_Y, vd.position.y)) continue;
        if (!mem.read(smm + SMM_Z, vd.position.z)) continue;
        if (!vd.position.is_plausible()) continue;

        uintptr_t vrm = 0;
        if (mem.read_obj_ptr(vcl + VCL_ROTATION, vrm)) {
            float y = 0.f;
            if (mem.read(vrm + VRM_YAW, y) && std::isfinite(y)) vd.yaw = y;
        }

        // CarClientModel is a VehicleClientModel subclass, same base address,
        // so CCM_* applies to vcl directly.
        float spd = 0.f;
        if (mem.read(vcl + CCM_SPEED, spd) && std::isfinite(spd)) {
            vd.speed_kmh = spd * 3.6f; // m/s -> km/h
            if (std::fabs(vd.speed_kmh) > 1000.f) vd.speed_kmh = 0.f;
        }

        uintptr_t engine = 0;
        if (mem.read_obj_ptr(vcl + CCM_ENGINE, engine)) {
            uint8_t on = 0;
            if (mem.read(engine + ENG_IS_ON, on)) vd.engine_on = (on != 0);
            mem.read(engine + ENG_RPM,          vd.rpm);
            mem.read(engine + ENG_CURRENT_GEAR, vd.gear);
        }

        uintptr_t server_car = 0;
        if (mem.read_obj_ptr(vcl + CCM_SERVER_MODEL, server_car)) {
            vd.car_model = server_car;
            mem.read(server_car + CARM_ID, vd.car_id);
        }

        vd.is_valid = true;
        result.push_back(vd);
    }
    return result;
}

// Why the camera gets checked this hard: every W2S in the tool runs through
// this quaternion. A zero or denormalised quat still reads back fine and then
// silently projects every entity to the same spot, which looks exactly like
// "the ESP is off". Better to report no camera than to draw nonsense.
bool EntityReader::read_camera(const BattleState& bs, CameraData& out) {
    auto& mem = Memory::get();
    out = {};
    if (!Memory::plausible_obj_ptr(bs.battle_camera)) return false;

    uintptr_t klass = 0;
    if (!mem.read(bs.battle_camera, klass) || !mem.addr_in_module(klass)) return false;

    if (!mem.read_buf(bs.battle_camera + CAM_POSITION,    &out.position, sizeof(Vec3))) return false;
    if (!mem.read_buf(bs.battle_camera + CAM_ORIENTATION, &out.rotation, sizeof(Quat))) return false;
    if (!out.position.is_plausible()) return false;

    const Quat& q = out.rotation;
    if (!std::isfinite(q.x) || !std::isfinite(q.y) ||
        !std::isfinite(q.z) || !std::isfinite(q.w)) return false;

    // unit quaternion or it isn't a rotation
    float n2 = q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w;
    if (n2 < 0.90f || n2 > 1.10f) return false;

    // forward is only used for the radar heading, so don't fail on it
    if (!mem.read_buf(bs.battle_camera + CAM_FORWARD, &out.forward, sizeof(Vec3))
        || !out.forward.is_finite()) {
        out.forward = {};
    }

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
    auto& mem = Memory::get();
    if (!Memory::plausible_obj_ptr(bs.world_entities)) return result;

    uintptr_t dict = 0;
    if (!mem.read_obj_ptr(bs.world_entities + WEM_LOOTS, dict)) return result;

    std::vector<std::pair<int32_t, uintptr_t>> entries;
    if (!dict_read_entries(dict, entries)) return result;

    result.reserve(entries.size());
    for (auto& [key, loot_ptr] : entries) {
        uintptr_t klass = 0;
        if (!mem.read(loot_ptr, klass) || !mem.addr_in_module(klass)) continue;

        LootData ld;
        if (!mem.read(loot_ptr + LM_ID, ld.id)) continue;

        uintptr_t transform = 0;
        if (!mem.read_obj_ptr(loot_ptr + LM_TRANSFORM, transform)) continue;

        uintptr_t x_data = 0, y_data = 0, z_data = 0;
        if (!mem.read_obj_ptr(transform + TM_X_DATA, x_data)) continue;
        if (!mem.read_obj_ptr(transform + TM_Y_DATA, y_data)) continue;
        if (!mem.read_obj_ptr(transform + TM_Z_DATA, z_data)) continue;

        if (!mem.read(x_data + PRIMITIVE_DATA_VALUE, ld.position.x)) continue;
        if (!mem.read(y_data + PRIMITIVE_DATA_VALUE, ld.position.y)) continue;
        if (!mem.read(z_data + PRIMITIVE_DATA_VALUE, ld.position.z)) continue;
        if (!ld.position.is_plausible()) continue;

        ld.dist = (ld.position - local_pos).len();
        ld.is_valid = true;
        result.push_back(ld);
    }

    std::sort(result.begin(), result.end(),
              [](const LootData& a, const LootData& b){ return a.dist < b.dist; });
    return result;
}

// ContainerModel's position field isn't in the dump yet, so these come back
// flagged invalid and nothing draws them. Pointer is kept for when it is.
std::vector<ContainerData> EntityReader::read_containers(const BattleState& bs) {
    std::vector<ContainerData> result;
    auto& mem = Memory::get();
    if (!Memory::plausible_obj_ptr(bs.world_entities)) return result;

    uintptr_t dict = 0;
    if (!mem.read_obj_ptr(bs.world_entities + WEM_CONTAINERS, dict)) return result;

    std::vector<std::pair<int32_t, uintptr_t>> entries;
    if (!dict_read_entries(dict, entries)) return result;

    result.reserve(entries.size());
    for (auto& [key, container] : entries) {
        ContainerData cd;
        cd.id = key;
        cd.is_valid = false;
        result.push_back(cd);
    }
    return result;
}
