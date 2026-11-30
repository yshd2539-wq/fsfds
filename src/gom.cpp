#include "gom.h"
#include "memory.h"
#include "offsets.h"
#include "resolver.h"
#include <vector>
#include <cstring>

// IL2CPP static field resolution strategy (signature-free, patch-resilient):
//
// 1. Scan GameAssembly.dll image for the string "Game.GameModel" in metadata.
//    IL2CPP embeds class names in the binary for type resolution.
// 2. Find the Il2CppTypeDefinition that references it.
// 3. From the Il2CppTypeDefinition, follow static_fields_offset into the
//    Il2CppClass (TypeInfo) → static_fields pointer → field 0 is GameModel*.
//
// Because this walks the IL2CPP runtime metadata structure rather than
// scanning for a code pattern, it survives minor code recompilations.
// If the metadata layout changes (Unity version bump), update the struct offsets below.
//
// Unity 6000.3.18f1 IL2CPP metadata struct offsets (from Unity source):
//   Il2CppClass (TypeInfo):
//     +0x00  Il2CppObject  (klass ptr, monitor)
//     +0x10  image*
//     +0x18  gc_desc*
//     +0x20  name (const char*)
//     +0x28  namespaze (const char*)
//     +0x30  byval_arg (Il2CppType)
//     +0x40  this_arg (Il2CppType)
//     +0x50  element_class*
//     +0x58  castClass*
//     +0x60  declaringType*
//     +0x68  parent*
//     +0x70  generic_class*
//     +0x78  typeMetadataHandle
//     +0x80  interopData*
//     +0x88  klass*
//     +0x90  fields*
//     +0x98  events*
//     +0xA0  properties*
//     +0xA8  methods*
//     +0xB0  nestedTypes**
//     +0xB8  implementedInterfaces**
//     +0xC0  interfaceOffsets*
//     +0xC8  static_fields*   ← this is what we want
//     +0xD0  rgctxData*
//     ...
//     +0x108 instance_size (uint32)
//     +0x10C actualSize
//     ...
//     +0x12C initialized_and_no_error (uint8)
//
// GameModel has exactly one pointer in its static_fields region = GameModel*

static constexpr uintptr_t IL2CPP_CLASS_STATIC_FIELDS = 0xC8;
static constexpr uintptr_t IL2CPP_CLASS_NAME           = 0x20; // const char*
static constexpr uintptr_t IL2CPP_CLASS_NAMESPACE      = 0x28; // const char*

static bool read_cstr(uintptr_t addr, char* buf, size_t max_len) {
    auto& mem = Memory::get();
    return mem.read_buf(addr, buf, max_len);
}

uintptr_t GOM::scan_for_game_model_ptr() {
    auto& mem = Memory::get();
    // We scan the GameAssembly.dll image for the name string "GameModel\0"
    // then find the TypeInfo that points to it, then get static_fields.
    // Scan limit: full module. Buffer scan in 4KB chunks.

    const uintptr_t base = mem.base();
    const uintptr_t end  = base + mem.module_size();
    const char target_name[] = "GameModel";
    const char target_ns[]   = "Game";

    // Find all occurrences of "GameModel" string in the image
    std::vector<uintptr_t> name_candidates;
    {
        constexpr size_t CHUNK = 0x1000;
        std::vector<uint8_t> buf(CHUNK + sizeof(target_name));
        for (uintptr_t cur = base; cur < end; cur += CHUNK) {
            size_t read_size = std::min<size_t>(CHUNK + sizeof(target_name), end - cur);
            if (!mem.read_buf(cur, buf.data(), read_size)) continue;
            for (size_t i = 0; i + sizeof(target_name) <= read_size; ++i) {
                if (memcmp(buf.data() + i, target_name, sizeof(target_name)) == 0) {
                    name_candidates.push_back(cur + i);
                }
            }
        }
    }

    // For each candidate name address, search nearby for a TypeInfo that
    // has name ptr == candidate and namespace ptr → "Game"
    for (uintptr_t name_va : name_candidates) {
        // Search for pointers to this string in the image (TypeInfo.name field)
        for (uintptr_t cur = base; cur < end - 0x200; cur += 8) {
            uintptr_t ptr_val = 0;
            if (!mem.read(cur, ptr_val)) continue;
            if (ptr_val != name_va) continue;

            // Candidate TypeInfo at cur - IL2CPP_CLASS_NAME
            uintptr_t typeinfo = cur - IL2CPP_CLASS_NAME;

            // Verify namespace
            uintptr_t ns_ptr = 0;
            if (!mem.read(typeinfo + IL2CPP_CLASS_NAMESPACE, ns_ptr) || !ns_ptr) continue;
            char ns_buf[16] = {};
            if (!read_cstr(ns_ptr, ns_buf, sizeof(ns_buf)-1)) continue;
            if (strncmp(ns_buf, target_ns, sizeof(target_ns)-1) != 0) continue;

            // Get static_fields pointer
            uintptr_t static_fields = 0;
            if (!mem.read(typeinfo + IL2CPP_CLASS_STATIC_FIELDS, static_fields)) continue;
            if (!static_fields) continue;

            // static_fields[0] should be a valid heap pointer to GameModel
            uintptr_t game_model_candidate = 0;
            if (!mem.read(static_fields, game_model_candidate)) continue;
            if (!game_model_candidate) continue;

            // Plausibility: read the klass pointer of the object (Il2CppObject.klass at +0x0)
            // and check it points back into GameAssembly
            uintptr_t obj_klass = 0;
            if (!mem.read(game_model_candidate, obj_klass)) continue;
            if (!mem.addr_in_module(obj_klass)) continue;

            // Looks good — static_fields is the pointer we want to cache
            return static_fields; // VA holding GameModel*
        }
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

bool GOM::update(BattleState& out) {
    out = {};
    if (!game_model_ptr_va_) return false;

    auto& mem = Memory::get();

    // Read GameModel*
    uintptr_t game_model = 0;
    if (!mem.read(game_model_ptr_va_, game_model) || !game_model) return false;
    // Validate: klass ptr inside module
    uintptr_t klass = 0;
    if (!mem.read(game_model, klass) || !mem.addr_in_module(klass)) return false;
    out.game_model = game_model;

    // GameModel → BattleModel
    uintptr_t battle_model = 0;
    if (!mem.read(game_model + offsets::GM_BATTLE_MODEL, battle_model) || !battle_model) return false;
    out.battle_model = battle_model;

    // BattleModel → BattleEntitiesModel
    uintptr_t battle_entities = 0;
    if (!mem.read(battle_model + offsets::BM_BATTLE_ENTITIES, battle_entities) || !battle_entities) return false;
    out.battle_entities = battle_entities;

    // BattleEntitiesModel → WorldEntitiesModel
    uintptr_t world_entities = 0;
    if (!mem.read(battle_entities + offsets::BEM_WORLD_ENTITIES, world_entities) || !world_entities) return false;
    out.world_entities = world_entities;

    // BattleModel → VehiclesClientModel
    uintptr_t vehicles = 0;
    if (!mem.read(battle_model + offsets::BM_VEHICLES_MODEL, vehicles) || !vehicles) return false;
    out.vehicles_client = vehicles;

    // BattleModel → BattleCameraModel (may be null in freeroam — not fatal)
    uintptr_t camera = 0;
    mem.read(battle_model + offsets::BM_BATTLE_CAMERA, camera);
    out.battle_camera = camera; // 0 = no camera data, cam.is_valid stays false

    // BattleEntitiesModel → local PlayerEntityModel (may be null in freeroam)
    uintptr_t local_player = 0;
    mem.read(battle_entities + offsets::BEM_PLAYER, local_player);
    out.local_player = local_player;

    // in_battle = true only when ALL pointers resolved and local player exists.
    // world_entities being valid is enough to draw ESP in freeroam even if
    // in_battle is false — main.cpp checks world_entities directly.
    out.in_battle = (camera != 0 && local_player != 0);
    return true; // return true = chain is live, even if not in full battle
}

bool GOM::read_camera(Vec3& pos, Quat& rot) const {
    auto& mem = Memory::get();
    uintptr_t camera_va = Resolver::get().game_model_va(); // wrong field — fix below
    // Camera VA comes from BattleState, not resolver. This is called with cached state.
    // See entity_reader.h ReadCamera() instead — camera reads happen there with the
    // BattleState.battle_camera address passed in.
    (void)pos; (void)rot; (void)camera_va;
    return false; // Use entity_reader::read_camera(BattleState&, ...) instead
}
