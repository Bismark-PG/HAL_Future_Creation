"""Authoring list for vehicle skills. PCM masters live in SourceArt/Audio/Match, independent of the procedural bank."""
SKILLS = {
    'SlipperyTrail': 'OilOpen OilLayLoop OilClose',
    'Car03_BattleTop': 'TopStart TopSpinLoop TopContact TopStop',
    'Car04_BullCharge': 'ChargeStart ChargeDriveLoop RamHit ChargeStop',
    'Car05_Tornado': 'TornadoGather TornadoLoop TornadoLift TornadoEnd',
    'Car06_PolicePursuit': 'PursuitWarning ArrestClasp',
    'Car07_SideShift': 'ShiftJet',
    'Car08_SmokeScreen': 'SmokeOpen SmokeVentLoop SmokeObscured SmokeClose',
    'Car09_WaterCannon': ('WaterOpen WaterJetLoop WaterContactLoop WaterHitFirst WaterHitNext '
                          'WaterHitLast WaterWall WaterClose'),
    'HookThrow': 'HookCast HookLatch HookSwing HookThrow HookReel',
    'Car12_Batarang': 'DartThrow DartPin PinnedWarning DartBurst',
}
# Boost is a shared fallback. Two sirens and the owner's dart confirm use their established fields.
MASTERS = {cue for names in SKILLS.values() for cue in names.split()} | {
    'BoostStart', 'PursuitSiren', 'FireSiren', 'PinSignal'
}

