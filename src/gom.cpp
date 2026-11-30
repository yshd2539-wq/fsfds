#include "gom.h"
#include "memory.h"
#include "offsets.h"
#include "resolver.h"
#include <vector>
#include <cstring>
#include <algorithm>

// No code signature here: find the Il2CppClass for Game.GameModel by its name
// string, read its static_fields, slot 0 is GameModel*. Walking the metadata
// instead of matching a byte pattern means a recompile doesn't break it — only
// a Unity version bump that moves the struct does.
//
// Il2CppClass, Unity 6000.3.x (only the fields used here):
//     +0x20  name        (const char*)
//     +0x28  namespaze   (const char*)
//     +0xC8  static_fields*

static constexpr uintptr_t IL2CPP_CLASS_STATIC_FIELDS = 0xC8;
static constexpr uintptr_t IL2CPP_CLASS_NAME           = 0x20; // const char*
static constexpr uintptr_t IL2CPP_CLASS_NAMESPACE      = 0x28; // const char*

static bool read_cstr(uintptr_t addr, char* buf, size_t max_len) {
    auto& mem = Memory::get();
    return mem.read_buf(addr, buf, max_len);
}

// Why this mirrors the module into a local buffer first:
// the obvious version walks the image 8 bytes at a time with one
// NtReadVirtualMemory per step. On a ~60 MB GameAssembly that is 7.5M syscalls
// *per name candidate*, and "GameModel" occurs dozens of times — minutes of
// pegged CPU at startup, which is what the long "loading" hang was. Mirroring
// costs ~60 bulk reads and the scan then runs at memory speed.
uintptr_t GOM::scan_for_game_model_ptr() {
    auto& mem = Memory::get();

    const uintptr_t base = mem.base();
    const uintptr_t size = mem.module_size();
    if (!base || !size) return 0;

    const char target_name[] = "GameModel"; // with the NUL
    const char target_ns[]   = "Game";

    // Mirror the image. Pages that refuse to read stay zero and simply never
    // match anything, which is the behaviour we want.
    std::vector<uint8_t> img;
    try {
        img.assign((size_t)size, 0);
    } catch (...) {
        return 0; // can't allocate: caller reports GOM unavailable
    }

    constexpr size_t CHUNK = 0x100000; // 1 MB
    size_t pages_ok = 0, pages_total = 0;
    for (size_t off = 0; off < (size_t)size; off += CHUNK) {
        size_t n = std::min(CHUNK, (size_t)size - off);
        ++pages_total;
        if (mem.read_buf(base + off, img.data() + off, n)) ++pages_ok;
    }
    if (pages_ok == 0) return 0;

    auto in_img = [&](uintptr_t va) -> bool {
        return va >= base && va < base + size;
    };

    // Every "GameModel\0" in the image, as VAs
    std::vector<uintptr_t> name_vas;
    {
        const size_t tlen = sizeof(target_name); // includes NUL
        if ((size_t)size >= tlen) {
            for (size_t i = 0; i + tlen <= (size_t)size; ++i) {
                if (img[i] == 'G' && memcmp(img.data() + i, target_name, tlen) == 0)
                    name_vas.push_back(base + i);
            }
        }
    }
    if (name_vas.empty()) return 0;

    std::sort(name_vas.begin(), name_vas.end());
    auto is_name_va = [&](uintptr_t v) -> bool {
        return std::binary_search(name_vas.begin(), name_vas.end(), v);
    };

    // One aligned pass over the image looking for a TypeInfo.name slot that
    // points at any of those strings.
    for (size_t off = 0; off + 8 <= (size_t)size; off += 8) {
        uintptr_t ptr_val;
        memcpy(&ptr_val, img.data() + off, sizeof(ptr_val));
        if (!ptr_val || !is_name_va(ptr_val)) continue;

        uintptr_t name_slot = base + off;
        if (name_slot < base + IL2CPP_CLASS_NAME) continue;
        uintptr_t typeinfo = name_slot - IL2CPP_CLASS_NAME;

        // namespace must be "Game"
        uintptr_t ns_ptr = 0;
        if (in_img(typeinfo + IL2CPP_CLASS_NAMESPACE + 8)) {
            memcpy(&ns_ptr, img.data() + (typeinfo + IL2CPP_CLASS_NAMESPACE - base), sizeof(ns_ptr));
        } else if (!mem.read(typeinfo + IL2CPP_CLASS_NAMESPACE, ns_ptr)) {
            continue;
        }
        if (!ns_ptr) continue;

        char ns_buf[16] = {};
        if (in_img(ns_ptr + sizeof(ns_buf))) {
            memcpy(ns_buf, img.data() + (ns_ptr - base), sizeof(ns_buf) - 1);
        } else if (!read_cstr(ns_ptr, ns_buf, sizeof(ns_buf) - 1)) {
            continue;
        }
        ns_buf[sizeof(ns_buf) - 1] = '\0';
        if (strcmp(ns_buf, target_ns) != 0) continue;

        // static_fields lives on the runtime heap, not in the image, so this
        // one is a live read.
        uintptr_t static_fields = 0;
        if (!mem.read_obj_ptr(typeinfo + IL2CPP_CLASS_STATIC_FIELDS, static_fields)) continue;

        // slot 0 should hold GameModel*, and its klass should point back here
        uintptr_t game_model = 0;
        if (!mem.read_verified_obj(static_fields, game_model)) continue;

        return static_fields; // VA of the slot, not the object
    }
    return 0;
}

bool GOM::find_game_model() {
    // Idempotent: if already found, return immediately without re-scanning
    if (game_model_ptr_va_) return true;
    game_model_ptr_va_ = scan_for_game_model_ptr();
    if (!game_model_ptr_va_) return false;
    Resolver::get().set_game_model_va(game_model_ptr_va_);
    return true;
}

// Required hops stop the walk and name themselves in failed_at. Optional hops
// (vehicles, camera, local player) are null in the lobby and must not abort —
// failing the whole chain on one of them took the ESP down with it.
bool GOM::update(BattleState& out) {
    out = {};
    if (!game_model_ptr_va_) { out.failed_at = "GameModel slot not resolved"; return false; }

    auto& mem = Memory::get();

    if (!mem.read_verified_obj(game_model_ptr_va_, out.game_model)) {
        out.failed_at = "GameModel (slot empty / not in battle)";
        return false;
    }
    if (!mem.read_obj_ptr(out.game_model + offsets::GM_BATTLE_MODEL, out.battle_model)) {
        out.failed_at = "GameModel->BattleModel +0x10";
        return false;
    }
    if (!mem.read_obj_ptr(out.battle_model + offsets::BM_BATTLE_ENTITIES, out.battle_entities)) {
        out.failed_at = "BattleModel->BattleEntitiesModel +0x90";
        return false;
    }
    if (!mem.read_obj_ptr(out.battle_entities + offsets::BEM_WORLD_ENTITIES, out.world_entities)) {
        out.failed_at = "BattleEntitiesModel->WorldEntitiesModel +0x60";
        return false;
    }

    // optional from here down
    mem.read_obj_ptr(out.battle_model + offsets::BM_VEHICLES_MODEL, out.vehicles_client);
    mem.read_obj_ptr(out.battle_model + offsets::BM_BATTLE_CAMERA,  out.battle_camera);
    mem.read_obj_ptr(out.battle_entities + offsets::BEM_PLAYER,     out.local_player);

    out.in_battle = (out.battle_camera != 0 && out.local_player != 0);
    out.failed_at = nullptr;
    return true;
}

// Dead end: the camera address comes from BattleState, not the resolver.
// EntityReader::read_camera(bs, out) is the real path. Kept only because the
// header still declares it.
bool GOM::read_camera(Vec3& pos, Quat& rot) const {
    (void)pos; (void)rot;
    return false;
}
