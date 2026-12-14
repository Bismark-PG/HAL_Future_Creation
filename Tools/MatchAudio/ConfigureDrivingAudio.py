"""Import the V4 driving stems in Unreal Editor. Keep gameplay and individual Audio overrides intact."""
from pathlib import Path
import re
import unreal as ue

ROOT = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
MASTERS = ROOT / 'SourceArt/Audio/Driving'
BANK = '/Game/Assets/Audio/Driving'
PROFILES = '/Game/Data/Audio'
GROUPS = {'Light': (1, 5, 6, 7, 11, 12), 'Heavy': (2, 3, 4, 8, 9, 10)}
# Initial volume and retrigger interval (seconds). Existing DA tuning survives re-imports.
SLOTS = {
    'Ignition': (.4, 1.5),
    'EngineIdleLoop': (.30, 0), 'EngineLoop': (.31, 0), 'EngineHighLoop': (.32, 0),
    'ReverseLoop': (.14, 0), 'TireRollLoop': (.095, 0), 'SkidLoop': (.34, 0),
    'GearShift': (.415, .16), 'ThrottleLift': (.315, .32), 'BrakeRelease': (.32, .32),
    'Landing': (.57, .28), 'BodyImpact': (.52, .40),
}
lib = ue.EditorAssetLibrary
tools = ue.AssetToolsHelpers.get_asset_tools()


def key(name):
    return getattr(ue.HALMatchSound, re.sub(r'(?<!^)(?=[A-Z])', '_', name).upper())


def require_asset(path):
    obj = lib.load_asset(path)
    if not obj:
        raise RuntimeError(path)
    return obj


def save(obj):
    if not lib.save_loaded_asset(obj, False):
        raise RuntimeError(obj.get_path_name())


def presentations():
    seen = set()
    result = {}
    for group, indices in GROUPS.items():
        result[group] = []
        for index in indices:
            definition = require_asset(f'/Game/Data/MVP_B/DA_Vehicle_Car_{index:02}')
            config = definition.get_editor_property('presentation')
            if not config or config.get_path_name() in seen:
                raise RuntimeError(f'Missing or shared presentation on Car_{index:02}')
            seen.add(config.get_path_name())
            result[group].append(config)
    return result


def import_waves():
    tasks = {}
    for group in GROUPS:
        for name in SLOTS:
            key(name)
            source = MASTERS / f'SW_Drive_{group}_{name}.wav'
            if not source.is_file():
                raise FileNotFoundError(source)
            task = ue.AssetImportTask()
            task.filename = str(source)
            task.destination_path = BANK
            task.automated = True
            task.replace_existing = True
            task.save = False
            tasks[group, name] = task
    tools.import_asset_tasks(list(tasks.values()))
    waves = {}
    for (group, name), task in tasks.items():
        wave = require_asset(f'{BANK}/SW_Drive_{group}_{name}')
        if not isinstance(wave, ue.SoundWave) or wave not in task.get_objects():
            raise RuntimeError(f'Import failed for {task.filename}')
        loop = name.endswith('Loop')
        wave.set_editor_property('looping', loop)
        if loop:
            # Short, pitch-shifted loops need sample-accurate wraps without codec padding.
            wave.set_sound_asset_compression_type(ue.SoundAssetCompressionType.PCM)
            wave.set_editor_property('virtualization_mode', ue.VirtualizationMode.PLAY_WHEN_SILENT)
        else:
            wave.set_editor_property('compression_quality', 85)
        waves[group, name] = wave
    for wave in waves.values():
        save(wave)
    return waves


def configure():
    cars = presentations()
    waves = import_waves()
    for group, configs in cars.items():
        asset_name = 'DA_Driving_' + group
        path = f'{PROFILES}/{asset_name}'
        if lib.does_asset_exist(path):
            profile = require_asset(path)
        else:
            factory = ue.DataAssetFactory()
            factory.set_editor_property('data_asset_class', ue.HALSoundProfile)
            profile = tools.create_asset(asset_name, PROFILES, ue.HALSoundProfile, factory)
        if not isinstance(profile, ue.HALSoundProfile):
            raise RuntimeError(path)
        slots = dict(profile.get_editor_property('audio').items())
        for name, (volume, gap) in SLOTS.items():
            event = key(name)
            slot = slots.get(event)
            if slot is None:
                slot = ue.HALMatchSoundSlot()
                slot.set_editor_property('volume', volume)
                slot.set_editor_property('retrigger_seconds', gap)
                slot.set_editor_property('inner_radius', 350)
                slot.set_editor_property('falloff', 2850)
                slot.set_editor_property('fade_seconds', .055 if name.startswith('Engine') else .075)
            slot.set_editor_property('sound', waves[group, name])
            slots[event] = slot
        profile.set_editor_property('audio', slots)
        save(profile)
        for config in configs:
            if config.get_editor_property('driving_audio') != profile:
                config.set_editor_property('driving_audio', profile)
                save(config)
        ue.log(f'DRIVE_CONFIGURED {group} cars={len(configs)} slots={len(slots)}')


if __name__ == '__main__':
    configure()
