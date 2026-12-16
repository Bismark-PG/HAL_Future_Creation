"""Read back the installed match sound bank in a fresh Unreal Editor. Writes evidence only to Saved."""
import hashlib
import json
import math
import re
import runpy
import tempfile
import wave
from array import array
from pathlib import Path
import unreal as ue

ROOT = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
SOURCE = ROOT / "SourceArt/Audio/Match"
REPORT = ROOT / "Saved/MatchAudio"
ASSETS = "/Game/Assets/Audio/Match"
LEGACY = {
    "PursuitSiren": ("Abilities/DA_Ability_Car06_PolicePursuit", "fx.siren_sound"),
    "FireSiren": ("Abilities/DA_Ability_Car09_WaterCannon", "siren"),
    "PinSignal": ("Abilities/DA_Ability_Car12_Batarang", "pin_signal"),
    "FeverCheer": ("Gameflow/DA_MatchFever", "crowd_cheer"),
}
VEHICLES = runpy.run_path(str(ROOT / 'Tools/MatchAudio/SkillSounds.py'))['SKILLS']
ARENA = runpy.run_path(str(ROOT / 'Tools/MatchAudio/ArenaSounds.py'))
BALL_BANK = runpy.run_path(str(ROOT / 'Tools/MatchAudio/BallSounds.py'))
SKILLS = {
    **{'DA_Ability_' + skill: cues for skill, cues in VEHICLES.items()},
    "DA_MatchFever": "CrowdLoop CrowdReaction FireworkLaunch FireworkCrackle",
    "DA_Arena_SpecialBallSupply": "SupplyIncoming",
}
BALLS = {"Explosive": "ExplosiveBurst", "BlackHole": "BlackHoleSeedHit",
         "Meteor": "MeteorMark MeteorFall MeteorImpact", "TimedBomb": "BombMount BombTransfer FuseBeat TimedBombBurst",
         "Homing": "MissileMotorLoop MissileOffscreenWarning MissileImpact"}


def load(path):
    obj = ue.EditorAssetLibrary.load_asset(path)
    assert obj, path
    return obj


def fields(obj, path):
    for name in path.split("."):
        obj = obj.get_editor_property(name)
    return obj


def read_pcm(path):
    with wave.open(str(path), "rb") as wav:
        assert wav.getsampwidth() == 2 and wav.getframerate() == 48000, path
        channels = wav.getnchannels()
        pcm = wav.readframes(wav.getnframes())
        return channels, pcm


def check_wave(directory, name, entry):
    expected = load(ASSETS + "/SW_" + name)
    assert isinstance(expected, ue.SoundWave) and expected.get_editor_property("looping") == entry["loop"], name
    if name in ARENA["MASTERS"]:
        assert fields(expected, "compression_quality") == 80, name
        if entry["loop"]:
            assert fields(expected, "virtualization_mode") == ue.VirtualizationMode.PLAY_WHEN_SILENT, name
        if name in ("PulseCharge", "PunchWindup"):
            assert fields(expected, "priority") >= 8.0, name
    task = ue.AssetExportTask()
    target = directory / (expected.get_name() + ".wav")
    source_file = SOURCE / target.name
    imported_from = fields(expected, "asset_import_data").get_first_filename()
    assert Path(imported_from).resolve() == source_file.resolve(), (name, imported_from, source_file)
    task.object = expected
    task.filename = str(target)
    task.automated = True
    task.prompt = False
    task.replace_identical = True  # The destination is a new temporary export.
    task.exporter = ue.SoundExporterWAV()
    assert ue.Exporter.run_asset_export_task(task), name
    channels, pcm = read_pcm(target)
    if name in BALL_BANK["MASTERS"]:
        assert channels == 1 and not entry["loop"] and fields(expected, "compression_quality") == 80, name
    source_channels, source_pcm = read_pcm(source_file)
    assert channels == source_channels and len(pcm) == len(source_pcm), name
    values = array("h", pcm)
    source = array("h", source_pcm)
    # UE can round a 16-bit sample by one quantisation step on import/export.
    error = max(abs(a-b) for a, b in zip(values, source))
    assert error <= 1, (name, error)
    samples = len(values)
    peak = max(abs(x) for x in values) / 32768
    rms = math.sqrt(sum(x*x for x in values) / samples) / 32768
    assert 0.007 < rms <= peak < 0.999, (name, rms, peak)
    if entry["loop"]:
        for channel in range(channels):
            adjacent = [abs(values[i] - values[i-channels]) for i in range(channels+channel, samples, channels)]
            seam = abs(values[-channels+channel] - values[channel])
            assert seam <= max(32, sorted(adjacent)[int(.995*len(adjacent))]*2), (name, seam)
    return dict(channels=channels, seconds=samples/(channels*48000), peak=round(peak, 4),
                rms=round(rms, 4), max_pcm_delta=error, looping=entry["loop"], pcm_sha256=hashlib.sha256(pcm).hexdigest())


def check_slots(profile, manifest):
    found = set()
    for key, slot in fields(profile, "audio").items():
        name = fields(slot, "sound").get_name().removeprefix("SW_")
        event = ARENA['SLOT_NAMES'].get(name,name)
        enum_name = re.sub(r"(?<!^)(?=[A-Z])", "_", event).upper()
        assert key == getattr(ue.HALMatchSound, enum_name), (profile.get_name(), name)
        assert fields(slot, "sound") == load(ASSETS + "/SW_" + name)
        assert fields(slot, "volume") > 0 and fields(slot, "falloff") > 0 and name in manifest
        found.add(name)
    return found


def check_vehicle_grants(library):
    """Check the actual selectable pawns in the production room catalog."""
    expected = {name[3:5]: name for name in VEHICLES if name.startswith("Car")}
    expected.update({"10": "HookThrow", "11": "SlipperyTrail"})
    catalog = load("/Game/Data/Gameflow/DA_VehicleCatalog_Default")
    resolved = {}
    for row in fields(catalog, "vehicles"):
        vehicle = str(fields(row, "vehicle_id"))
        num = vehicle.removeprefix("Car_")
        name = expected[num]
        pawn = ue.get_default_object(fields(row, "vehicle_class"))
        abilities = fields(pawn, "definition.abilities")
        assert 0.1 <= fields(abilities, "full_recharge_seconds") <= 600, vehicle
        if fields(abilities, "version") == ue.HALVehicleAbilityVersion.LEGACY_PLAYER_STATE:
            assert name == "MovementBoost" and ue.HALMatchSound.BOOST_START in fields(library, "audio"), vehicle
            for mode in ("BP_MVPB_ListenGameMode", "BP_MVPB_PracticeRoomGameMode"):
                cls = ue.EditorAssetLibrary.load_blueprint_class("/Game/Blueprints/Gamemode/" + mode)
                state = ue.get_default_object(fields(ue.get_default_object(cls), "player_state_class"))
                primary = [g for g in fields(state, "default_abilities")
                           if "Input.Ability.Primary" in fields(g, "input_tag").export_text()]
                assert len(primary) == 1, (vehicle, mode)
                ability = ue.get_default_object(fields(primary[0], "ability"))
                assert isinstance(ability, ue.HALMovementBoostAbility), (vehicle, mode)
        else:
            grants = fields(abilities, "grants")
            assert len(grants) == 1 and "Input.Ability.Primary" in fields(grants[0], "input_tag").export_text(), vehicle
            ability = ue.get_default_object(fields(grants[0], "ability"))
            assert isinstance(ability, getattr(ue, "HAL" + name.split("_")[-1] + "Ability")), vehicle
            # Water and darts read the grant directly. Other skills read their class defaults.
            source = grants[0] if num in ("09", "12") else ability
            profile = load("/Game/Data/Abilities/DA_Ability_" + name)
            assert fields(source, "skill_config") == profile, vehicle
            if num in ("10", "11"):
                assert fields(grants[0], "skill_config") == profile, vehicle
                assert fields(grants[0], "ability").get_name() == "GA_" + name + "_C", vehicle
        resolved[num] = name
    assert resolved == expected, resolved
    return resolved


def main():
    REPORT.mkdir(parents=True, exist_ok=True)
    manifest = json.loads((SOURCE / "Bank.json").read_text())
    expected = {"SW_" + name for name in manifest}
    # The finish sequence imports its own final whistle into the same folder.
    separate = {"SW_FinalWhistle"}
    assert {p.stem for p in SOURCE.glob("*.wav")} - separate == expected
    on_disk = {p.rsplit(".", 1)[-1] for p in ue.EditorAssetLibrary.list_assets(ASSETS)} - separate
    assert on_disk == expected, on_disk ^ expected
    with tempfile.TemporaryDirectory(dir=REPORT) as tmp:
        results = {name: check_wave(Path(tmp), name, entry) for name, entry in manifest.items()}
    assert len({item["pcm_sha256"] for item in results.values()}) == len(manifest)
    for name, (path, field) in LEGACY.items():
        assert fields(load("/Game/Data/" + path), field) == load(ASSETS + "/SW_" + name)
    library = load("/Game/Data/Audio/DA_MatchAudio")
    shared = check_slots(library, manifest)
    assert set(ARENA['COMMON']) <= shared
    items = check_slots(load(ARENA['PICKUP_PROFILE']), manifest)
    assert items == set(ARENA['PICKUPS']) and shared.isdisjoint(items)
    shared.update(items)
    profiles = list(fields(library, "skill_profiles"))
    assert len(profiles) == len(SKILLS) and {p.get_name() for p in profiles} == set(SKILLS)
    for profile in profiles:
        owned = check_slots(profile, manifest)
        assert owned == set(SKILLS[profile.get_name()].split()) and shared.isdisjoint(owned), profile.get_path_name()
        shared.update(owned)
    assert shared == set(manifest) - set(LEGACY), shared ^ (set(manifest) - set(LEGACY))
    for ball, names in BALLS.items():
        cfg = load("/Game/Data/Balls/DA_Ball_" + ball)
        common = BALL_BANK["MASTERS"] | {"BallDrop", "BallArrival", "BallExpire"}
        assert set(names.split()) | common == check_slots(cfg, manifest), ball
    vehicles = check_vehicle_grants(library)
    assert ue.get_editor_subsystem(ue.LevelEditorSubsystem).load_level("/Game/Maps/MVPB_Match")
    actors = ue.get_editor_subsystem(ue.EditorActorSubsystem).get_all_level_actors()
    fountains = [a for a in actors if isinstance(a, ue.HALStageSparkFountain)]
    jets = [a for a in fountains if not fields(a, "infield")]
    infield = [a for a in fountains if fields(a, "infield")]
    assert len(jets) == 4 and sorted(fields(a, "pair") for a in jets) == [0, 0, 1, 1]
    infield_groups = {fields(a, "pair") for a in infield}
    assert len(infield) == 4 and infield_groups in ({0}, {1})
    for actor in infield:
        nozzle = actor.get_component_by_class(ue.StaticMeshComponent)
        assert fields(nozzle, "static_mesh") == fields(actor, "nozzle_mesh") and fields(actor, "nozzle_mesh")
        assert fields(actor, "spark_material") and nozzle.get_collision_enabled() == ue.CollisionEnabled.NO_COLLISION
    cx = sum(a.get_actor_location().x for a in jets)/4
    cy = sum(a.get_actor_location().y for a in jets)/4
    stages = {}
    for actor in jets:
        p, forward = actor.get_actor_location(), actor.get_actor_forward_vector()
        dx, dy = cx-p.x, cy-p.y
        inward = (forward.x*dx + forward.y*dy) / math.hypot(dx, dy)
        assert inward > .98 and fields(actor, "spark_material"), actor.get_actor_label()
        stages[actor.get_actor_label()] = round(inward, 5)
    report = dict(waves=results, modern_slots=len(shared), existing_fields=list(LEGACY),
                  stages=stages, infield=[a.get_actor_label() for a in infield], vehicle_grants=vehicles)
    (REPORT / "BankReadback.json").write_text(json.dumps(report, indent=2), encoding="utf8")
    ue.log(f"MATCH_AUDIO_READBACK passed {len(results)} PCM exports, {len(shared)} configured sounds including both supply profiles, four existing fields, {len(vehicles)} vehicle grants, four grandstand and four infield points")


if __name__ == "__main__":
    main()
