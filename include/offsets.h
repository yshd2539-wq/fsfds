#pragma once
#include <cstdint>

// Gaster_rr — offset definitions
// Source: Cpp2IL diffable-cs, GameAssembly.dll + global-metadata.dat, 2026-11-30
// Catalog version: 2026.11.23.11.50.55
// All [CONFIRMED] offsets are sourced directly from DiffableCs field comments.

namespace offsets {

// ── GameModel (Game.dll :: Game.GameModel) ──────────────────────────────────
constexpr uintptr_t GM_BATTLE_MODEL      = 0x10; // _battleModel → BattleModel*

// ── BattleModel (Battle.dll :: Game.Battle.BattleModel) ─────────────────────
constexpr uintptr_t BM_BATTLE_ENTITIES   = 0x90;  // <BattleEntitiesModel>k__BackingField
constexpr uintptr_t BM_BATTLE_CAMERA     = 0x358; // <BattleCameraModel>k__BackingField
constexpr uintptr_t BM_VEHICLES_MODEL    = 0x338; // <VehiclesModel>k__BackingField → VehiclesClientModel
constexpr uintptr_t BM_WORLD_ENTITIES    = 0x518; // <WorldEntitiesModel>k__BackingField
constexpr uintptr_t BM_PLAYER_BATTLE     = 0x4A0; // <PlayerBattleModel>k__BackingField

// ── BattleEntitiesModel (Battle.dll :: Game.Battle.BattleEntitiesModel) ─────
constexpr uintptr_t BEM_PLAYER           = 0xD0;  // <Player>k__BackingField → PlayerEntityModel*
constexpr uintptr_t BEM_VEHICLES_MODEL   = 0x88;  // _vehiclesModel → VehiclesClientModel*
constexpr uintptr_t BEM_WORLD_ENTITIES   = 0x60;  // _worldEntitiesModel → WorldEntitiesModel*
constexpr uintptr_t BEM_DIRTY_CASH       = 0xC0;  // _laptopDirtyCashModel → DirtyCashModel*

// ── PlayerEntityModel ────────────────────────────────────────────────────────
constexpr uintptr_t PEM_CLIENT_MODEL     = 0x18; // <ClientModel>k__BackingField → PlayerClientModel*
constexpr uintptr_t PEM_SERVER_MODEL     = 0x20; // <ServerModel>k__BackingField → BattleCharacterModel*
constexpr uintptr_t PEM_PUBLIC_ID        = 0x28; // PublicId → int64

// ── BattleCharacterModel (Models.dll :: ...BattleCharacter.BattleCharacterModel)
constexpr uintptr_t BCM_TRANSFORM        = 0x58;  // <Transform>k__BackingField → TransformModel*
constexpr uintptr_t BCM_ID               = 0x38;  // <Id>k__BackingField → int32 (inline)
constexpr uintptr_t BCM_IS_DEAD          = 0xF0;  // <IsDead>k__BackingField → IPrimitiveModel<bool>*
constexpr uintptr_t BCM_HAS_ARMOR        = 0x1B8; // <HasArmor>k__BackingField → IPrimitiveModel<bool>*
constexpr uintptr_t BCM_VELOCITY         = 0xB8;  // <Velocity>k__BackingField → CharacterVelocityModel*
constexpr uintptr_t BCM_IN_VEHICLE       = 0x1C8; // <InVehicleModel>k__BackingField
constexpr uintptr_t BCM_WEAPON           = 0x150; // <Weapon>k__BackingField → IWeaponModel*
constexpr uintptr_t BCM_CROUCH           = 0x160; // <CrouchModel>k__BackingField

// ── TransformModel (position/rotation of BattleCharacter) ────────────────────
// Each field is IPrimitiveData<float>* (pointer). The float value is at ptr+0x10.
constexpr uintptr_t TM_X_DATA            = 0x10; // _x  → IPrimitiveData<float>*
constexpr uintptr_t TM_Y_DATA            = 0x18; // _y  → IPrimitiveData<float>*
constexpr uintptr_t TM_Z_DATA            = 0x20; // _z  → IPrimitiveData<float>*
constexpr uintptr_t TM_RX_DATA           = 0x28; // _rx → IPrimitiveData<float>* (pitch)
constexpr uintptr_t TM_RY_DATA           = 0x30; // _ry → IPrimitiveData<float>* (yaw)
// PrimitiveData<T>._defaultValue is the first real field (after Il2CppObject header).
// Il2CppObject header = 0x10 bytes → float value at primitive_data_ptr + 0x10
constexpr uintptr_t PRIMITIVE_DATA_VALUE = 0x10;

// ── BattleCameraModel ────────────────────────────────────────────────────────
constexpr uintptr_t CAM_POSITION         = 0x10; // <Position>k__BackingField → Vector3 (inline)
constexpr uintptr_t CAM_ORIENTATION      = 0x1C; // <Orientation>k__BackingField → Quaternion (inline)
constexpr uintptr_t CAM_FORWARD          = 0x3C; // <Forward>k__BackingField → Vector3 (inline)
constexpr uintptr_t CAM_RIGHT            = 0x48; // <Right>k__BackingField → Vector3 (inline)
constexpr uintptr_t CAM_UP               = 0x54; // <Up>k__BackingField → Vector3 (inline)

// ── WorldEntitiesModel ───────────────────────────────────────────────────────
constexpr uintptr_t WEM_BATTLE_CHARS     = 0x18; // _battleCharacters → Dictionary<int,BattleCharacterModel*>
constexpr uintptr_t WEM_CARS             = 0x60; // _cars → Dictionary<int,CarModel*>
constexpr uintptr_t WEM_HELICOPTERS      = 0x68; // _helicopters
constexpr uintptr_t WEM_CONTAINERS       = 0x20; // _containers
constexpr uintptr_t WEM_LOOTS            = 0x38; // _loots
constexpr uintptr_t WEM_SECURITY_ALARMS  = 0x30; // _securityAlarms
constexpr uintptr_t WEM_METAL_DETECTORS  = 0x90; // _metalDetectors

// ── VehiclesClientModel ──────────────────────────────────────────────────────
constexpr uintptr_t VCM_DICT             = 0x10; // _vehicles → Dictionary<int,VehicleClientModel*>

// ── VehicleClientModel ───────────────────────────────────────────────────────
constexpr uintptr_t VCL_POSITION         = 0x10; // <Position>k__BackingField → SetMovementModel*
constexpr uintptr_t VCL_ROTATION         = 0x18; // <Rotation>k__BackingField → VehicleRotationModel*

// ── SetMovementModel (vehicle client position) ───────────────────────────────
constexpr uintptr_t SMM_X               = 0x10; // <X>k__BackingField → float (inline)
constexpr uintptr_t SMM_Y               = 0x14; // <Y>k__BackingField → float (inline)
constexpr uintptr_t SMM_Z               = 0x18; // <Z>k__BackingField → float (inline)

// ── VehicleRotationModel ─────────────────────────────────────────────────────
constexpr uintptr_t VRM_YAW             = 0x10; // <Yaw>k__BackingField → float (inline)
constexpr uintptr_t VRM_PITCH           = 0x14; // <Pitch>k__BackingField → float (inline)
constexpr uintptr_t VRM_ROLL            = 0x18; // <Roll>k__BackingField → float (inline)

// ── CarEntityModel ───────────────────────────────────────────────────────────
constexpr uintptr_t CEM_SERVER_MODEL     = 0x18; // <ServerModel>k__BackingField → CarModel*
constexpr uintptr_t CEM_CLIENT_MODEL     = 0x20; // <ClientModel>k__BackingField → CarClientModel*

// ── CarClientModel ───────────────────────────────────────────────────────────
constexpr uintptr_t CCM_SERVER_MODEL     = 0x48; // _serverModel → CarModel*
constexpr uintptr_t CCM_ENGINE           = 0x70; // <CarEngineModel>k__BackingField → CarEngineModel*
constexpr uintptr_t CCM_SPEED           = 0x78; // <Speed>k__BackingField → float (inline)
constexpr uintptr_t CCM_VELOCITY        = 0x90; // <Velocity>k__BackingField → Vector3 (inline)

// ── CarEngineModel ───────────────────────────────────────────────────────────
constexpr uintptr_t ENG_IS_ON           = 0x10; // <IsOn>k__BackingField → bool (inline)
constexpr uintptr_t ENG_SPEED           = 0x38; // <Speed>k__BackingField → float (inline)
constexpr uintptr_t ENG_RPM             = 0x30; // <RPM>k__BackingField → int (inline)
constexpr uintptr_t ENG_CURRENT_GEAR    = 0x28; // <CurrentGear>k__BackingField → int (inline)
constexpr uintptr_t ENG_POWER           = 0x3C; // <Power>k__BackingField → float (inline)

// ── CarModel (server-side) ───────────────────────────────────────────────────
constexpr uintptr_t CARM_ID             = 0x10; // <Id>k__BackingField → int32 (inline)
constexpr uintptr_t CARM_TRANSFORM      = 0xC0; // <Transform>k__BackingField → VehicleTransformModel*
constexpr uintptr_t CARM_ENGINE         = 0xF8; // <Engine>k__BackingField → VehicleEngineModel*
constexpr uintptr_t CARM_CHAR_OWNER     = 0x30; // <CharacterOwner>k__BackingField → VehicleOwnerModel*

// VehicleTransformModel
constexpr uintptr_t VTM_POSITION_DATA   = 0x10; // _position → IPrimitiveData<Vector3>*
constexpr uintptr_t VTM_ORIENT_DATA     = 0x18; // _orientation → IPrimitiveData<Vector4>*

// ── LootModel (server-side dropped loot) ─────────────────────────────────────
// Source: LootModel.cs [CONFIRMED]
constexpr uintptr_t LM_ID             = 0x10; // <Id>k__BackingField → int32 inline
constexpr uintptr_t LM_TRANSFORM      = 0x20; // <Transform>k__BackingField → ITransformModel*
// ITransformModel → TransformModel: same offsets as BCM transform (TM_X_DATA etc.)

// ── MapTransformModel ────────────────────────────────────────────────────────
constexpr uintptr_t MTM_X              = 0x10; // <X>k__BackingField → float (inline)
constexpr uintptr_t MTM_Z              = 0x14; // <Z>k__BackingField → float (inline)
constexpr uintptr_t MTM_YAW            = 0x18; // <Yaw>k__BackingField → float (inline)

// ── DirtyCashModel ───────────────────────────────────────────────────────────
constexpr uintptr_t DCM_AMOUNT         = 0x10; // _amount.Value → int (Nullable<int>.Value inline)
constexpr uintptr_t DCM_HAS_VALUE      = 0x14; // _amount.HasValue → bool

// ── IL2CPP collections (Dictionary<int,T*>) ──────────────────────────────────
// Assumed standard Unity IL2CPP layout — verify at runtime via plausibility check.
// Dictionary<K,V> backing: [Il2CppObject hdr 0x10][_buckets* 0x10][_entries* 0x18][_count int 0x20]...
// Entry layout: [hashCode int 0x0][next int 0x4][key K 0x8][value V 0x10] (for K=int32, V=ptr)
constexpr uintptr_t DICT_ENTRIES        = 0x18; // → Entry[] (Il2CppArray*)
constexpr uintptr_t DICT_COUNT          = 0x40; // → int _count
// Il2CppArray: [Il2CppObject hdr 0x10][bounds* 0x10][max_length uint 0x18][data 0x20]
constexpr uintptr_t ARRAY_DATA          = 0x20; // first element offset in Il2CppArray
// Entry<int,ptr> size = 0x18 bytes: hashCode(4)+next(4)+key(8, padded)+value(8)
constexpr uintptr_t DICT_ENTRY_SIZE     = 0x18;
constexpr uintptr_t DICT_ENTRY_KEY      = 0x08; // key offset within Entry
constexpr uintptr_t DICT_ENTRY_VALUE    = 0x10; // value offset within Entry

// List<T>
constexpr uintptr_t LIST_ITEMS          = 0x10; // _items → T[] (Il2CppArray*)
constexpr uintptr_t LIST_SIZE           = 0x18; // _size → int

} // namespace offsets
