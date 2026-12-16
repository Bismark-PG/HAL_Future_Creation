"""Import the authored bank and bind official match assets using Unreal Editor Python."""
import json
import math
import re
import runpy
from pathlib import Path
import unreal as u

ROOT = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
SOURCE = ROOT/'SourceArt/Audio/Match'
BANK = '/Game/Assets/Audio/Match'
LIBRARY = '/Game/Data/Audio/DA_MatchAudio'
lib = u.EditorAssetLibrary
tools = u.AssetToolsHelpers.get_asset_tools()
manifest = json.loads((SOURCE/'Bank.json').read_text())
LEGACY = {'PursuitSiren','FireSiren','PinSignal','FeverCheer'}
SKILL_BANK = runpy.run_path(str(ROOT/'Tools/MatchAudio/SkillSounds.py'))
ARENA = runpy.run_path(str(ROOT/'Tools/MatchAudio/ArenaSounds.py'))
BALL_BANK = runpy.run_path(str(ROOT/'Tools/MatchAudio/BallSounds.py'))
SKILLS = SKILL_BANK['SKILLS']
BALLS = {'Explosive':'ExplosiveBurst', 'BlackHole':'BlackHoleSeedHit',
         'Meteor':'MeteorMark MeteorFall MeteorImpact', 'TimedBomb':'BombMount BombTransfer FuseBeat TimedBombBurst',
         'Homing':'MissileMotorLoop MissileOffscreenWarning MissileImpact'}


def asset(path):
    obj=lib.load_asset(path)
    if not obj: raise RuntimeError(path)
    return obj


def save(obj):
    if not lib.save_loaded_asset(obj,False): raise RuntimeError(obj.get_path_name())


def material():
    path='/Game/Assets/FX/ArenaNight/M_StageSparkJet'
    if lib.does_asset_exist(path): return asset(path)
    folder,name=path.rsplit('/',1)
    mat=tools.create_asset(name,folder,u.Material,u.MaterialFactoryNew())
    mat.set_editor_property('blend_mode',u.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property('shading_model',u.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property('two_sided',True)
    edit=u.MaterialEditingLibrary
    v=edit.create_material_expression(mat,u.MaterialExpressionVertexColor,-320,0)
    assert edit.connect_material_property(v,'',u.MaterialProperty.MP_EMISSIVE_COLOR)
    assert edit.connect_material_property(v,'A',u.MaterialProperty.MP_OPACITY)
    edit.recompile_material(mat)
    save(mat)
    return mat


def stage():
    levels=u.get_editor_subsystem(u.LevelEditorSubsystem)
    actors=u.get_editor_subsystem(u.EditorActorSubsystem)
    assert levels.load_level('/Game/Maps/MVPB_Match')
    by_name={a.get_actor_label():a for a in actors.get_all_level_actors()}
    marks=['North','East','South','West']
    front=[by_name[d+'FrontRow_Cheers'].get_actor_location() for d in marks]
    cx=sum(p.x for p in front)/4
    cy=sum(p.y for p in front)/4
    mat=material()
    for i,(name,seat) in enumerate(zip(marks,front)):
        label='StageSpark_'+name
        yaw=math.atan2(cy-seat.y,cx-seat.x)
        pos=u.Vector(seat.x+60*math.cos(yaw),seat.y+60*math.sin(yaw),seat.z+95)
        point=by_name.get(label)
        if not point:
            point=actors.spawn_actor_from_class(u.HALStageSparkFountain,pos,u.Rotator(0,0,math.degrees(yaw)))
            assert point
            point.set_actor_label(label)
            point.set_folder_path('Presentation/Match Fireworks')
            point.set_actor_rotation(u.Rotator(roll=0,pitch=0,yaw=math.degrees(yaw)),False)
            point.set_editor_property('pair',i%2)
            point.set_editor_property('pattern_seed',137+i*23)
        point.set_editor_property('spark_material',mat)
    assert levels.save_current_level()


def grant(carnum,skill):
    definition=asset('/Game/Data/MVP_B/DA_Vehicle_Car_'+carnum)
    slot=definition.get_editor_property('abilities')
    recharge=slot.get_editor_property('full_recharge_seconds')
    model=asset('/Game/Data/MVP_B/DA_Vehicle_Car_01').get_editor_property('abilities')
    primary=model.get_editor_property('grants')[0].get_editor_property('input_tag').export_text()
    ga=lib.load_blueprint_class('/Game/Blueprints/GA/GA_'+skill)
    cfg=asset('/Game/Data/Abilities/DA_Ability_'+skill)
    old=slot.get_editor_property('grants')
    if len(old)==1 and old[0].get_editor_property('ability')==ga and old[0].get_editor_property('skill_config')==cfg: return
    assert ga and not old, definition.get_path_name()
    g=u.HALAbilityGrant()
    g.import_text(f'(Ability="{ga.get_path_name()}",InputTag={primary},Level=1,SkillConfig="{cfg.get_path_name()}")')
    slot.set_editor_property('version',model.get_editor_property('version'))
    slot.set_editor_property('grants',[g])
    definition.set_editor_property('abilities',slot)
    assert slot.get_editor_property('full_recharge_seconds')==recharge
    save(definition)


def import_bank(entries):
    work=[]
    for name in entries:
        if not (SOURCE/('SW_'+name+'.wav')).is_file(): raise FileNotFoundError(name)
        task=u.AssetImportTask()
        task.filename=str(SOURCE/('SW_'+name+'.wav'))
        task.destination_path=BANK
        task.automated=True
        task.replace_existing=True
        task.save=False
        work.append(task)
    tools.import_asset_tasks(work)
    waves={}
    for name,entry in entries.items():
        wave=asset(BANK+'/SW_'+name)
        wave.set_editor_property('looping',entry['loop'])
        if name in SKILL_BANK['MASTERS'] or name in ARENA['MASTERS'] or name in BALL_BANK['MASTERS']:
            wave.set_editor_property('compression_quality',80)
        if entry['loop']: wave.set_editor_property('virtualization_mode',u.VirtualizationMode.PLAY_WHEN_SILENT)
        # Private warnings and time-critical threat cues keep their voices at high concurrency.
        if name in ('PursuitWarning','MissileOffscreenWarning','PinnedWarning','FuseBeat','PunchWindup','PulseCharge'):
            wave.set_editor_property('priority',8.)
        waves[name]=wave
        save(wave)
    slots={}
    cool={'BodyImpact':.24,'Landing':.25,'BallBounce':.20,'RecoveryTap':.025,'FuseBeat':.06,'HealingReceived':1.35,
          'CrowdReaction':3.5,'SlickContact':.65,'PursuitWarning':2.5,'SmokeObscured':2.,'PortalBlocked':.65,
          'MissileOffscreenWarning':1.00,'TopContact':.20,'ElectricDischarge':.24,'WaterWall':.30}
    for name,entry in entries.items():
        if name in LEGACY: continue
        event=ARENA['SLOT_NAMES'].get(name,name)
        key=getattr(u.HALMatchSound,re.sub(r'(?<!^)(?=[A-Z])','_',event).upper())
        slot=u.HALMatchSoundSlot()
        slot.set_editor_property('sound',waves[name])
        slot.set_editor_property('volume',entry['volume'])
        if name=='WaterContactLoop': slot.set_editor_property('fade_seconds',.052)
        slot.set_editor_property('retrigger_seconds',cool.get(name,.09))
        far=name.startswith('Firework')
        slot.set_editor_property('inner_radius',1150 if far else 350)
        slot.set_editor_property('falloff',11200 if far else 3700)
        slots[name]=(key,slot)
    return waves,slots


def configure(skills_only=False, arena_only=False, balls_only=False):
    """Targeted imports leave unrelated profiles, vehicle grants and the level alone."""
    if sum((skills_only, arena_only, balls_only)) > 1: raise ValueError('Choose one targeted bank')
    if balls_only:
        # Existing ball profiles reference these waves by path. Keep all per-ball overrides intact.
        waves,_ = import_bank({n:manifest[n] for n in sorted(BALL_BANK['MASTERS'])})
        u.log(f'MATCH_BALL_AUDIO_AUTHORED {len(waves)} shared ball sounds')
        return
    subset = SKILL_BANK if skills_only else ARENA if arena_only else None
    entries = {n:manifest[n] for n in sorted(subset['MASTERS'])} if subset else manifest
    waves,slots = import_bank(entries)
    def assign(obj,names,changed=False,keep_tuning=False):
        if subset or keep_tuning:
            audio = dict(obj.get_editor_property('audio').items())
            for name in names:
                key, slot = slots[name]
                if key in audio:
                    existing = audio[key]
                    if not skills_only:
                        # Arena profiles can carry per-map ranges, gains and retrigger tuning.
                        if existing.get_editor_property('sound') == slot.get_editor_property('sound'): continue
                        existing.set_editor_property('sound',slot.get_editor_property('sound'))
                        audio[key] = existing
                        changed = True
                        continue
                    if existing.get_editor_property('sound') == slot.get_editor_property('sound') and all(
                        math.isclose(existing.get_editor_property(field), slot.get_editor_property(field), abs_tol=1e-6)
                        for field in ('volume','fade_seconds','retrigger_seconds')
                    ): continue
                    for field in ('sound','volume','fade_seconds','retrigger_seconds'):
                        existing.set_editor_property(field,slot.get_editor_property(field))
                    slot = existing
                audio[key] = slot
                changed = True
            if changed:
                obj.set_editor_property('audio',audio)
                save(obj)
            return
        obj.set_editor_property('audio',{slots[n][0]:slots[n][1] for n in names})
        save(obj)
    library=lib.load_asset(LIBRARY) if lib.does_asset_exist(LIBRARY) else None
    if subset and library is None: raise RuntimeError(LIBRARY)
    if library is None:
        folder,name=LIBRARY.rsplit('/',1)
        factory=u.DataAssetFactory()
        factory.set_editor_property('data_asset_class',u.HALMatchSoundLibrary)
        library=tools.create_asset(name,folder,u.HALMatchSoundLibrary,factory)
    if not skills_only:
        assign(asset(ARENA['PICKUP_PROFILE']),ARENA['PICKUPS'],keep_tuning=True)
    if arena_only:
        assign(library,ARENA['COMMON'])
        assign(asset('/Game/Data/Balls/DA_Arena_SpecialBallSupply'),['SupplyIncoming'])
        for ball in BALLS:
            assign(asset('/Game/Data/Balls/DA_Ball_'+ball),['BallArrival'])
        u.log(f'MATCH_ARENA_AUDIO_AUTHORED {len(waves)} sounds including separate item supply')
        return
    skill_profiles=[]
    for skill,names in SKILLS.items():
        cfg=asset('/Game/Data/Abilities/DA_Ability_'+skill)
        changed=False
        if skill.startswith('Car06'):
            fx=cfg.get_editor_property('fx')
            if fx.get_editor_property('siren_sound') != waves['PursuitSiren']:
                fx.set_editor_property('siren_sound',waves['PursuitSiren'])
                cfg.set_editor_property('fx',fx)
                changed=True
        if skill.startswith('Car09'):
            gain = entries['FireSiren']['volume']
            if cfg.get_editor_property('siren') != waves['FireSiren'] or not math.isclose(cfg.get_editor_property('siren_volume'),gain,abs_tol=1e-6):
                cfg.set_editor_property('siren',waves['FireSiren'])
                cfg.set_editor_property('siren_volume',gain)
                changed=True
        if skill.startswith('Car12') and cfg.get_editor_property('pin_signal') != waves['PinSignal']:
            cfg.set_editor_property('pin_signal',waves['PinSignal'])
            changed=True
        assign(cfg,names.split(),changed)
        skill_profiles.append(cfg)
    if skills_only:
        assert set(skill_profiles).issubset(library.get_editor_property('skill_profiles'))
        assign(library,['BoostStart'])
        u.log(f'MATCH_SKILL_AUDIO_AUTHORED {len(waves)} sounds across {len(skill_profiles)} profiles and fallback boost')
        return
    for ball,names in BALLS.items():
        cfg=asset('/Game/Data/Balls/DA_Ball_'+ball)
        assign(cfg,names.split()+'BallCapture BallLaunch BallDrop BallBounce BallHit BallArrival BallExpire'.split())
    fever=asset('/Game/Data/Gameflow/DA_MatchFever')
    fever.set_editor_property('crowd_cheer',waves['FeverCheer'])
    assign(fever,['CrowdLoop','CrowdReaction','FireworkLaunch','FireworkCrackle'])
    skill_profiles.append(fever)
    supply=asset('/Game/Data/Balls/DA_Arena_SpecialBallSupply')
    assign(supply,['SupplyIncoming'])
    skill_profiles.append(supply)
    library.set_editor_property('skill_profiles',skill_profiles)
    owned={n for names in SKILLS.values() for n in names.split()}
    owned.update(['CrowdLoop','CrowdReaction','FireworkLaunch','FireworkCrackle','SupplyIncoming'])
    owned.update(ARENA['PICKUPS'])
    assign(library,[n for n in slots if n not in owned])
    grant('10','HookThrow')
    grant('11','SlipperyTrail')
    stage()
    runpy.run_path(str(ROOT/'Tools/MatchAudio/ConfigureInfieldFireworks.py'))['configure']()
    u.log(f'MATCH_AUDIO_AUTHORED {len(waves)} sounds, {len(slots)} configurable slots plus 4 established fields, four grandstand and four infield fountains')


if __name__ == '__main__':
    flags = u.SystemLibrary.get_command_line().lower().split()
    configure(skills_only='-skillsonly' in flags,arena_only='-arenaonly' in flags,balls_only='-ballsonly' in flags)
