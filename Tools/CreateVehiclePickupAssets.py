"""Run in the Unreal Editor Python console after compiling the new C++ classes.

Creates four lightweight BP presets; existing assets are read and verified, never overwritten.
No map changes. Models and sounds are placeholders configured only in the new assets.
"""
import json
from pathlib import Path
import unreal

DEST = "/Game/Blueprints/Pickups"
PRESETS = (
    ("BP_Pickup_Healing", "HEALING", 8.0, "Sphere", "SW_HealingReceived"),
    ("BP_Pickup_Energy", "ENERGY", 8.0, "Cube", "SW_SupplyIncoming"),
    ("BP_Pickup_ImpactImmunity", "IMPACT_IMMUNITY", 8.0, "Cylinder", "SW_SupplyIncoming"),
    ("BP_Pickup_Boost", "BOOST", 5.0, "Cone", "SW_BoostStart"),
)
MARKER = "HALVehiclePickupPreset"


def verify(bp, kind, duration, mesh, sound):
    cls = bp.generated_class()
    if not cls:
        raise RuntimeError("Blueprint has no generated class: " + bp.get_path_name())
    cdo = unreal.get_default_object(cls)
    config = cdo.get_editor_property("settings")
    expected = {"kind": kind, "amount": 25.0, "duration_seconds": duration,
                "radius": 140.0, "acceleration_multiplier": 1.5, "speed_limit_multiplier": 1.25}
    for field, value in expected.items():
        actual = config.get_editor_property(field)
        if actual != value:
            raise RuntimeError(f"{bp.get_path_name()}: {field} differs ({actual} != {value}); preserving asset")
    visual = cdo.get_editor_property("visual")
    if visual.get_editor_property("static_mesh") != mesh or cdo.get_editor_property("pickup_sound") != sound:
        raise RuntimeError("Presentation differs; preserving asset: " + bp.get_path_name())
    if "ERROR" in str(bp.get_editor_property("status")).upper():
        raise RuntimeError("Blueprint compile error: " + bp.get_path_name())
    return {"asset": bp.get_path_name(), "kind": str(kind), "amount": 25,
            "duration_seconds": duration, "radius_cm": 140, "mesh": mesh.get_path_name(),
            "sound": sound.get_path_name(), "event_graph": "No gameplay nodes authored"}


def main():
    parent = getattr(unreal, "HALVehiclePickup", None)
    if parent is None:
        raise RuntimeError("HALVehiclePickup is not loaded. Compile C++ and reopen Editor first.")
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    prepared = []
    # Preflight all references and existing files before creating any asset.
    for name, enum_name, duration, shape, audio in PRESETS:
        kind = getattr(unreal.HALVehiclePickupKind, enum_name)
        mesh = unreal.load_asset(f"/Engine/BasicShapes/{shape}")
        sound = unreal.load_asset(f"/Game/Assets/Audio/Match/{audio}")
        if not mesh or not sound:
            raise RuntimeError(f"Missing placeholder reference for {name}")
        path = DEST + "/" + name
        existing = unreal.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path) else None
        if existing:
            if unreal.EditorAssetLibrary.get_metadata_tag(existing, MARKER) != "1":
                raise RuntimeError("Refusing to edit existing asset: " + path)
            verify(existing, kind, duration, mesh, sound)
        prepared.append((name, kind, duration, mesh, sound, existing))
    results = []
    for name, kind, duration, mesh, sound, existing in prepared:
        if existing:
            row = verify(existing, kind, duration, mesh, sound)
            row["action"] = "read-only verification"
        else:
            factory = unreal.BlueprintFactory()
            factory.set_editor_property("parent_class", parent)
            bp = tools.create_asset(name, DEST, unreal.Blueprint, factory)
            if not bp:
                raise RuntimeError("Blueprint creation failed: " + name)
            unreal.BlueprintEditorLibrary.compile_blueprint(bp)
            cdo = unreal.get_default_object(bp.generated_class())
            config = cdo.get_editor_property("settings")
            for field, value in {"kind": kind, "amount": 25.0, "duration_seconds": duration,
                                 "radius": 140.0, "acceleration_multiplier": 1.5,
                                 "speed_limit_multiplier": 1.25}.items():
                config.set_editor_property(field, value)
            cdo.set_editor_property("settings", config)
            visual = cdo.get_editor_property("visual")
            visual.set_editor_property("static_mesh", mesh)
            visual.set_editor_property("relative_scale3d", unreal.Vector(0.7, 0.7, 0.7))
            cdo.set_editor_property("pickup_sound", sound)
            unreal.BlueprintEditorLibrary.compile_blueprint(bp)
            row = verify(bp, kind, duration, mesh, sound)
            unreal.EditorAssetLibrary.set_metadata_tag(bp, MARKER, "1")
            if not unreal.EditorAssetLibrary.save_loaded_asset(bp):
                raise RuntimeError("Blueprint save failed: " + bp.get_path_name())
            row["action"] = "created, compiled and saved"
        results.append(row)
    report = Path(unreal.Paths.project_saved_dir()) / "VehiclePickups" / "CreatedAssets.json"
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text(json.dumps(results, indent=2, ensure_ascii=False), encoding="utf-8")
    unreal.log("HAL_PICKUP_ASSETS_READY: " + str(report))


main()
