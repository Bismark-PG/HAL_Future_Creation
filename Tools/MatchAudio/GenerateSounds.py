"""Render the original match sound bank at 48 kHz. Run with Python and NumPy."""
from pathlib import Path
import json
import wave
import zlib
import numpy as np

ROOT = Path(__file__).resolve().parents[2]
OUTPUT = ROOT / 'SourceArt/Audio/Match'
RATE = 48000
TAU = 2 * np.pi

# Cue, instrument, seconds, fundamental or noise band (Hz), trajectory ratio, mixer gain.
SCORE = """
EngineLoop motor 3.2 68 1.0 .42
SkidLoop rubber 2.4 1450 1.2 .36
BodyImpact metal .32 162 .60 .64
Landing drum .38 94 .53 .53
DamageTaken alert .27 345 .73 .61
Eliminated resolve 1.12 466 .50 .68
RecoveryTap click .105 740 1.28 .54
RecoveryFlip spring .62 185 2.50 .64
OilLayLoop fluid 2.8 290 .71 .33
BoostStart whoosh .69 163 3.4 .71
TopStart spring .58 260 2.64 .65
TopSpinLoop motor 2.6 135 1.66 .44
TopContact metal .25 510 .70 .56
ChargeStart whoosh .83 98 2.85 .75
RamHit blast .58 87 .42 .82
TornadoGather suction .88 235 2.12 .67
TornadoLoop wind 3.4 475 .92 .45
TornadoLift whoosh .59 290 2.50 .64
PursuitSiren siren 3.6 444 1.58 .66
PursuitWarning alert .44 622 1.25 .82
ArrestClasp latch .42 281 .60 .68
ShiftJet jet .34 1650 .53 .60
SmokeVentLoop air 2.8 890 .80 .40
SmokeObscured veil .56 315 .53 .54
FireSiren horn 3.2 364 1.33 .65
WaterJetLoop water 2.65 1180 .84 .46
WaterContactLoop fluid 2.1 530 1.10 .38
HookCast cable .47 310 2.5 .63
HookLatch latch .26 485 .62 .66
HookThrow whip .45 275 .45 .68
HookReel winch .58 155 1.69 .56
DartThrow whip .30 680 .66 .62
DartPin metal .205 810 .67 .50
PinSignal chime .29 659 1.5 .57
PinnedWarning alert .55 532 .78 .83
DartBurst blast .55 110 .46 .77
BallCapture chime .21 392 1.50 .48
BallDrop click .22 275 .78 .48
BallLaunch whoosh .33 170 2.05 .63
BallBounce drum .18 215 .58 .51
BallHit metal .32 190 .64 .63
BallArrival chime .78 392 2.00 .55
BallExpire veil .68 630 .39 .49
BallCharged arc .42 560 1.75 .60
ExplosiveBurst blast .90 81 .39 .85
BlackHoleSeedHit suction .52 438 .36 .67
MeteorMark alert .53 330 1.50 .58
MeteorFall whoosh .79 910 .25 .66
MeteorImpact blast 1.12 60 .39 .84
BombMount latch .40 235 1.38 .64
BombTransfer latch .43 320 1.69 .67
FuseBeat click .095 966 .76 .60
TimedBombBurst blast .93 102 .38 .82
MissileMotorLoop jetloop 2.6 330 1.4 .48
MissileOffscreenWarning radar .36 830 1.22 .83
MissileImpact blast .68 116 .38 .78
PunchWindup winch .57 118 1.85 .60
PunchExtend spring .36 250 .54 .61
PunchHit drum .42 109 .39 .77
ElectricWallLoop coil 2.45 168 1.12 .27
ElectricDischarge arc .33 750 .56 .65
ElectricFieldOpen arc .72 320 2.15 .57
ElectricFieldLoop coil 2.75 114 1.70 .32
VortexOpen suction .89 310 .36 .66
GravityLoop wind 3.75 186 .70 .42
GravityPulse drum .60 105 .46 .65
OilSpread splash .70 396 .56 .52
SlickContact splash .24 735 .75 .48
HealFieldOpen chime .78 330 1.50 .51
HealingReceived chime .37 660 1.25 .48
ForecastRoll sequencer 2.0 349 1.50 .50
ForecastLock resolve .41 494 1.50 .58
SupplyIncoming radar .67 493 1.50 .59
PortalEnter suction .38 420 .46 .59
PortalExit whoosh .44 245 2.40 .59
PortalBlocked latch .23 146 .58 .55
CrowdLoop crowd 7.2 430 1.0 .22
CrowdReaction cheer 1.88 520 1.32 .39
FeverCheer cheer 3.5 610 1.52 .53
FireworkLaunch spray 1.04 1300 1.50 .65
FireworkCrackle stars 1.10 3150 .85 .58
"""
LOOP = {line.split()[0] for line in SCORE.splitlines() if line and
        (line.split()[0].endswith('Loop') or line.split()[0] in ('PursuitSiren','FireSiren','ForecastRoll'))}


def band(rng, n, low, high):
    f = np.fft.rfftfreq(n, 1 / RATE)
    response = (1 - np.exp(-(f / low) ** 2)) * np.exp(-(f / high) ** 2)
    x = np.fft.irfft(np.fft.rfft(rng.normal(size=n)) * response, n)
    return x / max(0.001, np.std(x))


def phase(freq):
    return TAU * np.cumsum(freq) / RATE


def crowd(t, rng, cheer):
    # Separate stands of overlapping open-vowel voices, with scattered claps.
    bed = band(rng, len(t), 240, 2300) * .17
    for _ in range(52):
        note = rng.uniform(110, 315)
        wobble = rng.uniform(.64, 2.8)
        breath = .32 + .68 * (.5 + .5*np.sin(t*rng.uniform(1.8,6.2)+rng.uniform(0,6)))**2
        p = phase(note*(1+.030*np.sin(TAU*wobble*t+rng.uniform(0,6)) + .074*cheer*np.sin(t*1.9)))
        v = np.zeros(len(t))
        formant = rng.uniform(510,950)
        for h in range(1,12):
            hz = h*note
            w = (.17/h + .58*np.exp(-((hz-formant)/210)**2) + .20*np.exp(-((hz-1390)/320)**2))
            v += w*np.sin(h*p+rng.uniform(0,6))
        bed += v*breath*.085
    taps = np.zeros(len(t))
    for k in rng.integers(0,len(t),int(t[-1]*(23 if cheer else 7))):
        tail = min(2600,len(t)-k)
        taps[k:k+tail] += rng.uniform(.05,.23)*np.exp(-np.arange(tail)/rng.uniform(130,480))
    return bed + band(rng, len(t), 1250, 5700)*taps


def instrument(kind, name, dur, f, ratio, rng, loop):
    pad = int(.19*RATE) if loop else 0
    t = np.arange(round(dur*RATE)+pad)/RATE
    n, x = len(t), t/dur
    noise = band(rng,n,130,6100)
    p = phase(f*np.power(ratio, np.clip(x,0,1)))
    tone = np.sin(p)
    tail = np.exp(-4*x)
    if kind in ('crowd','cheer'):
        y = crowd(t,rng,kind=='cheer')
        if not loop:
            y *= (1-np.exp(-t*11)) * np.exp(-1.9*x**2)
    elif kind in ('siren','horn'):
        # Continuous breath through bends, a growling lower reed and horn formants.
        beat = .5-.5*np.cos(TAU*t/(dur/2))
        lift = beat if kind=='siren' else .5+.5*np.tanh(5*(beat-.5))
        pitch = f*(1+(ratio-1)*lift)*(1+.004*np.sin(2*np.pi*5.6*t))
        a = phase(pitch)
        y = (.55*np.sin(a)+.30*np.sin(2*a+.13)+.17*np.sin(3*a)
             +.07*np.sin(4*a+.2)+.08*np.sin(.5*a))*(.80+.20*beat)
        y += .085*np.sin(phase(pitch*1.008))+.028*noise*(.45+.55*lift)
    elif kind in ('motor','jetloop','coil','winch','spring'):
        base = f*(1+.013*np.sin(2*np.pi*2.1*t)) if loop else f*(1+(ratio-1)*(1-np.exp(-4*x)))
        a = phase(base)
        rev = np.sin(a+.76*np.sin(2*a))
        y = .44*rev + .29*np.sin(2*a+.14*np.sin(3*a)) + .13*np.sin(4*a+.4)
        y += (.034 if kind=='coil' else .11)*noise*(.62+.38*np.sin(a/8))
        if kind=='spring': y += .32*np.sin(phase(f*3*np.exp(-3*x)))*np.exp(-5*x)
        if kind=='jetloop': y = .39*y + .27*band(rng,n,500,3600)*(.72+.28*np.cos(12*t))
        if kind=='winch': y *= .4+.6*(.5+.5*np.cos(phase(28+95*x)))**2
        if not loop: y *= np.maximum(0,1-x)**1.3
    elif kind in ('rubber','wind','air','water','fluid','splash','veil','suction','whoosh','whip','jet','spray'):
        wide = band(rng,n,max(45,f*.42),max(450,f*2.8))
        narrow = band(rng,n,max(70,f*.9),max(600,f*4.8))
        swell = .50+.50*np.sin((x*.88+.10)*np.pi)**2
        y = .33*wide*(.5+.5*swell)+.15*narrow*swell
        if kind in ('rubber','wind','suction','veil','whoosh','whip'):
            glide = phase(f*(1+.028*np.sin(24*t))*(1+(ratio-1)*np.minimum(x,1)))
            y += (.27*np.sin(glide+.6*np.sin(1.49*glide))+.12*np.sin(glide*.51))*swell
        if kind in ('water','fluid','splash'):
            for k in rng.integers(0,n,max(5,int(dur*30))):
                size = min(n-k,int(RATE*rng.uniform(.022,.075)))
                z = np.arange(size)/RATE
                y[k:k+size] += rng.uniform(.20,.55)*np.sin(phase(f*rng.uniform(.8,3)*np.exp(-16*z)))*np.exp(-z*58)
        if kind=='spray': y += .40*np.exp(-22*x)*np.sin(phase(70+140*np.exp(-22*x)))
        if not loop: y *= np.sin(np.pi*np.clip(x,0,1))**(.7 if kind in ('suction','whoosh','veil') else .27)
    elif kind in ('drum','metal','latch','blast','cable','arc','click','stars'):
        y = np.zeros(n)
        hits = [0]
        if kind=='latch': hits += [.29*dur,.49*dur]
        if kind=='cable': hits += list(np.arange(.07,dur*.71,.042))
        if kind=='stars': hits = sorted(rng.uniform(0,dur*.91,63))
        if kind=='arc': hits += list(rng.uniform(.015,dur*.74,12))
        for i,start in enumerate(hits):
            k = int(start*RATE)
            z = t[:n-k]
            base = f*(1 if i==0 else rng.uniform(.65,1.35))
            length = dur*(.95 if kind in ('blast','drum') else .52)
            if kind=='stars': length = rng.uniform(.012,.065)
            env = np.exp(-z*6/max(length,.012))
            a = phase(base*(ratio+(1.85-ratio)*np.exp(-z*23)))
            hit = .52*np.sin(a)+.24*np.sin(1.63*a)+.11*np.sin(2.71*a)
            if kind=='blast': hit = .74*np.sin(a)+.5*band(rng,n-k,95,3500)*np.exp(-z*3)
            hit += (.82 if kind in ('stars','arc') else .41)*noise[k:]*np.exp(-z*(32 if kind=='blast' else 80))
            y[k:] += hit*env*(1 if i==0 else rng.uniform(.3,.75))
        if kind=='blast':
            y += .20*band(rng,n,80,850)*np.exp(-x*3.9)
    else:
        # Distinct positive ascending confirmations and private double/triple alerts.
        if kind=='sequencer':
            notes = [(k*dur/12,[1,1.25,1.5,2][k%4]) for k in range(14)]
        elif kind in ('alert','radar'):
            notes = [(0,1),(.27*dur,1),(.56*dur,ratio)] if name!='PinnedWarning' else [(0,1),(.17*dur,1.14),(.50*dur,ratio)]
        else:
            notes = [(0,1),(.23*dur,ratio**.55),(.43*dur,ratio)]
        y=np.zeros(n)
        for start,note in notes:
            k=int(start*RATE)
            if k>=n: continue
            z=t[:n-k]; a=TAU*f*note*z
            env=(1-np.exp(-z*350))*np.exp(-z*(42 if kind=='sequencer' else 5.8/dur))
            y[k:] += env*(.61*np.sin(a+.34*np.sin(2*a)*np.exp(-z*15))+.18*np.sin(2*a)+.08*np.sin(3.02*a))
    if not loop:
        # Short reflections leave transients legible on small speakers.
        for time,amount in ((.027,.13),(.054,.08),(.086,.04)):
            shift=round(time*RATE)
            if shift<n: y[shift:] += amount*y[:-shift].copy()
        y *= np.minimum(1,t/.003)*np.minimum(1,np.maximum(0,(dur-t)/min(.065,dur*.20)))
    else:
        blend = .5-.5*np.cos(np.linspace(0,np.pi,pad))
        y[:pad]=y[-pad:]*(1-blend)+y[:pad]*blend
        y=y[:-pad]
    return y


def write_wave(path,y):
    pcm=np.round(np.clip(y,-.995,.995)*32767).astype('<i2')
    with wave.open(str(path),'wb') as out:
        out.setparams((1 if y.ndim==1 else y.shape[1], 2, RATE, 0,'NONE','not compressed'))
        out.writeframes(pcm.tobytes())


def main():
    OUTPUT.mkdir(parents=True,exist_ok=True)
    manifest={}
    for row in SCORE.splitlines():
        if not row.strip(): continue
        name,kind,dur,f,ratio,volume=row.split()
        rng=np.random.default_rng(zlib.crc32(name.encode()))
        render=lambda: instrument(kind,name,float(dur),float(f),float(ratio),rng,name in LOOP)
        y=np.column_stack((render(),render())) if kind in ('crowd','cheer') else render()
        y -= np.mean(y,axis=0)
        rms=float(np.sqrt(np.mean(y*y)))
        y=np.tanh(y*min(.18/max(.001,rms),1.8))
        y *= min(1.,.84/max(.001,float(np.max(np.abs(y)))))
        write_wave(OUTPUT/('SW_'+name+'.wav'),y)
        manifest[name] = dict(loop=name in LOOP, volume=float(volume))
    (OUTPUT/'Bank.json').write_text(json.dumps(manifest,indent=2)+'\n',encoding='utf8')
    print(f'{len(manifest)} sound waves, {len(LOOP)} sustained voices')

if __name__ == '__main__':
    main()
