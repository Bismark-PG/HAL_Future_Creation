"""Read back the installed match sound bank in a fresh Unreal Editor. Writes evidence only to Saved."""
import hashlib
import json
import math
import re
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
SKILLS = {
    "DA_Ability_SlipperyTrail": "OilLayLoop",
    "DA_Ability_Car03_BattleTop": "TopStart TopSpinLoop TopContact",
    "DA_Ability_Car04_BullCharge": "ChargeStart RamHit",
    "DA_Ability_Car05_Tornado": "TornadoGather TornadoLoop TornadoLift",
    "DA_Ability_Car06_PolicePursuit": "PursuitWarning ArrestClasp",
    "DA_Ability_Car07_SideShift": "ShiftJet",
    "DA_Ability_Car08_SmokeScreen": "SmokeVentLoop SmokeObscured",
    "DA_Ability_Car09_WaterCannon": "WaterJetLoop WaterContactLoop",
    "DA_Ability_HookThrow": "HookCast HookLatch HookThrow HookReel",
    "DA_Ability_Car12_Batarang": "DartThrow DartPin PinnedWarning DartBurst",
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
        enum_name = re.sub(r"(?<!^)(?=[A-Z])", "_", name).upper()
        assert key == getattr(ue.HALMatchSound, enum_name), (profile.get_name(), name)
        assert fields(slot, "sound") == load(ASSETS + "/SW_" + name)
        assert fields(slot, "volume") > 0 and fields(slot, "falloff") > 0 and name in manifest
        found.add(name)
    return found


def main():
    REPORT.mkdir(parents=True, exist_ok=True)
    manifest = json.loads((SOURCE / "Bank.json").read_text())
    expected = {"SW_" + name for name in manifest}
    assert {p.stem for p in SOURCE.glob("*.wav")} == expected
    on_disk = {p.rsplit(".", 1)[-1] for p in ue.EditorAssetLibrary.list_assets(ASSETS)}
    assert len(expected) == 81 and on_disk == expected, on_disk ^ expected
    with tempfile.TemporaryDirectory(dir=REPORT) as tmp:
        results = {name: check_wave(Path(tmp), name, entry) for name, entry in manifest.items()}
    assert len({item["pcm_sha256"] for item in results.values()}) == len(manifest)
    for name, (path, field) in LEGACY.items():
        assert fields(load("/Game/Data/" + path), field) == load(ASSETS + "/SW_" + name)
    library = load("/Game/Data/Audio/DA_MatchAudio")
    shared = check_slots(library, manifest)
    profiles = list(fields(library, "skill_profiles"))
    assert len(profiles) == len(SKILLS) and {p.get_name() for p in profiles} == set(SKILLS)
    for profile in profiles:
        owned = check_slots(profile, manifest)
        assert owned == set(SKILLS[profile.get_name()].split()) and shared.isdisjoint(owned), profile.get_path_name()
        shared.update(owned)
    assert shared == set(manifest) - set(LEGACY), shared ^ (set(manifest) - set(LEGACY))
    for ball, names in BALLS.items():
        cfg = load("/Game/Data/Balls/DA_Ball_" + ball)
        common = {"BallCapture", "BallLaunch", "BallDrop", "BallBounce", "BallHit", "BallArrival", "BallExpire"}
        assert set(names.split()) | common == check_slots(cfg, manifest), ball
    for num, name in (("10", "HookThrow"), ("11", "SlipperyTrail")):
        abilities = fields(load("/Game/Data/MVP_B/DA_Vehicle_Car_" + num), "abilities")
        grants = fields(abilities, "grants")
        assert len(grants) == 1 and fields(grants[0], "skill_config") == load("/Game/Data/Abilities/DA_Ability_" + name)
        assert fields(grants[0], "ability").get_name() == "GA_" + name + "_C"
        assert "Input.Ability.Primary" in fields(grants[0], "input_tag").export_text()
        # The vehicle designer owns the recharge time independently of the sound profile.
        assert 0.1 <= fields(abilities, "full_recharge_seconds") <= 600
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
                  stages=stages, infield=[a.get_actor_label() for a in infield], vehicle_grants={"10":"HookThrow", "11":"SlipperyTrail"})
    (REPORT / "BankReadback.json").write_text(json.dumps(report, indent=2), encoding="utf8")
    ue.log(f"MATCH_AUDIO_READBACK passed {len(results)} PCM exports, {len(shared)} slots, four existing fields, two grants, four grandstand and four infield points")


if __name__ == "__main__":
    main()
