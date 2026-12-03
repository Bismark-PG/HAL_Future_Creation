"""Run in Unreal Editor after compiling HALPickupPad.

Creates an independent supply DA and lightweight platform BP. Copies the special-ball
platform mesh/thickness/timing and gives item pads their own 5 m diameter.
With INSTALL_SITES enabled, adds two sites on the unused diagonal of the saved match map.
Refuses to switch/save maps while any map has unsaved changes.
"""
import json
from pathlib import Path
import unreal as u

DATA = "/Game/Data/Pickups/DA_Arena_PickupSupply"
BLUEPRINT = "/Game/Blueprints/Pickups/BP_PickupPad"
SOURCE = "/Game/Data/Balls/DA_Arena_SpecialBallSupply"
MATCH_MAP = "/Game/Maps/MVPB_Match"
INSTALL_SITES = True
MARKER = "HALPickupSupplyPreset"
FIELDS = ("first_drop_seconds", "drop_interval", "warning_seconds", "blocked_grace",
          "spawn_clearance", "pad_mesh", "pad_thickness")
KINDS = ("Healing", "Energy", "ImpactImmunity", "Boost")


def checked_save(asset):
    if not u.EditorAssetLibrary.save_loaded_asset(asset):
        raise RuntimeError("Save failed: " + asset.get_path_name())


def main():
    cls = getattr(u, "HALPickupSupplyDefinition", None)
    parent = getattr(u, "HALPickupPad", None)
    if not cls or not parent:
        raise RuntimeError("New C++ classes are not loaded; compile and reopen Editor first.")
    source = u.load_asset(SOURCE)
    if not source:
        raise RuntimeError("Missing special-ball supply source")
    pool = [u.load_class(None, f"/Game/Blueprints/Pickups/BP_Pickup_{k}.BP_Pickup_{k}_C") for k in KINDS]
    if not all(pool):
        raise RuntimeError("All four pickup BPs must exist before authoring supply")
    tools = u.AssetToolsHelpers.get_asset_tools()
    library = u.EditorAssetLibrary
    da = u.load_asset(DATA) if library.does_asset_exist(DATA) else None
    bp = u.load_asset(BLUEPRINT) if library.does_asset_exist(BLUEPRINT) else None
    for old in (da, bp):
        if old and library.get_metadata_tag(old, MARKER) != "1":
            raise RuntimeError("Refusing to overwrite existing asset: " + old.get_path_name())
    # A repeat is verification only. Respect any designer changes by stopping on differences.
    if da:
        for field in FIELDS:
            if da.get_editor_property(field) != source.get_editor_property(field):
                raise RuntimeError("Existing supply differs at " + field + "; preserving it")
        if list(da.get_editor_property("pickup_pool")) != pool:
            raise RuntimeError("Existing pickup pool differs; preserving it")
    else:
        factory = u.DataAssetFactory()
        factory.set_editor_property("data_asset_class", cls)
        da = tools.create_asset("DA_Arena_PickupSupply", "/Game/Data/Pickups", cls, factory)
        for field in FIELDS:
            da.set_editor_property(field, source.get_editor_property(field))
        da.set_editor_property("pad_diameter", 500.)
        da.set_editor_property("audio", source.get_editor_property("audio"))
        da.set_editor_property("pickup_pool", pool)
        library.set_metadata_tag(da, MARKER, "1")
        checked_save(da)
    if not bp:
        factory = u.BlueprintFactory()
        factory.set_editor_property("parent_class", parent)
        bp = tools.create_asset("BP_PickupPad", "/Game/Blueprints/Pickups", u.Blueprint, factory)
        u.BlueprintEditorLibrary.compile_blueprint(bp)
        if "ERROR" in str(bp.get_editor_property("status")).upper():
            raise RuntimeError("Pickup pad Blueprint compile error")
        library.set_metadata_tag(bp, MARKER, "1")
        checked_save(bp)
    if not bp.generated_class() or not isinstance(u.get_default_object(bp.generated_class()), parent):
        raise RuntimeError("Unexpected pickup pad Blueprint parent")
    sites = []
    if INSTALL_SITES:
        if u.EditorLoadingAndSavingUtils.get_dirty_map_packages():
            raise RuntimeError("Supply assets saved; unsaved map changes prevent safe placement. Save your map, then rerun.")
        if not u.EditorLoadingAndSavingUtils.load_map(MATCH_MAP):
            raise RuntimeError("Could not load saved match map")
        actors = u.get_editor_subsystem(u.EditorActorSubsystem)
        all_actors = actors.get_all_level_actors()
        original = sorted((a for a in all_actors if isinstance(a, u.HALSpecialBallPad)),
                          key=lambda a: a.get_editor_property("rotation_order"))
        if len(original) != 2:
            raise RuntimeError("Expected two special-ball sites; preserving map without guessing item positions")
        a, b = (p.get_actor_location() for p in original)
        existing = {x.get_actor_label(): x for x in all_actors}
        changed = False
        for order, name, point, trim in (
            (0, "PickupPad_NW", u.Vector(b.x, a.y, a.z), original[0].get_editor_property("deck_finish_offset")),
            (1, "PickupPad_SE", u.Vector(a.x, b.y, b.z), original[1].get_editor_property("deck_finish_offset")),
        ):
            pad = existing.get(name)
            if pad:
                if not isinstance(pad, parent):
                    raise RuntimeError("Existing actor label belongs to another class: " + name)
            else:
                pad = actors.spawn_actor_from_class(bp.generated_class(), point)
                pad.set_actor_label(name)
                pad.set_folder_path("Gimmick/Pickup Pads")
                pad.set_editor_property("rotation_order", order)
                pad.set_editor_property("deck_finish_offset", trim)
                changed = True
            mesh = pad.get_component_by_class(u.StaticMeshComponent)
            if mesh.get_editor_property("static_mesh") != source.get_editor_property("pad_mesh"):
                raise RuntimeError("Placed platform failed to use the configured shared mesh")
            if mesh.get_collision_enabled() != u.CollisionEnabled.NO_COLLISION:
                raise RuntimeError("Platform must remain nonblocking")
            pos = pad.get_actor_location()
            sites.append({"label": name, "position": [pos.x, pos.y, pos.z],
                          "rotation_order": pad.get_editor_property("rotation_order"),
                          "surface_scale": str(mesh.get_editor_property("relative_scale3d")),
                          "mesh": mesh.get_editor_property("static_mesh").get_path_name()})
        if changed and not u.EditorLoadingAndSavingUtils.save_current_level():
            raise RuntimeError("Failed to save new pickup sites")
    result = {"supply": da.get_path_name(), "blueprint": bp.get_path_name(),
              "source": source.get_path_name(), "model": da.get_editor_property("pad_mesh").get_path_name(),
              "pool": [c.get_path_name() for c in pool], "sites": sites}
    for field in FIELDS:
        if field != "pad_mesh":
            result[field] = da.get_editor_property(field)
    report = Path(u.Paths.project_saved_dir()) / "PickupSupply" / "CreatedAssets.json"
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text(json.dumps(result, indent=2, ensure_ascii=False), encoding="utf-8")
    u.log("HAL_PICKUP_SUPPLY_READY: " + str(report))


main()
