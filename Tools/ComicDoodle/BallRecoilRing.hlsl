// Launch recoil ring: the kick a car takes when it shoots a ball, drawn as a ring of flame round the front of the car.
// The side of the ring toward the car's nose is a thin calm line; the side toward its rear is thick and carries a row of
// flame spikes blown back along the car. Same paint as the comet trail: white-hot, pale, launcher colour, hard edges,
// redrawn a few times per second. It never fades as a whole: the white goes first, the spikes shrink, the line thins and
// breaks into pieces.
// Drawn on a camera facing quad that C++ squashes along the car's heading as seen on screen and slides from the nose to
// the middle of the car (HALBallComicFX::RecoilRingQuad): +U is the nose side.
// The car sits in the middle of the ring: the nose side is drawn over it, the rear side is hidden wherever something
// stands taller than a set height above the floor (the car itself, a ball, another car).
// Inputs are Custom node pins supplied by Tools/ComicDoodle/CreateComicDoodleAssets.py.
//   UV          0..1
//   Time        seconds
//   Exposure    scene exposure scale (Eye Adaptation node)
//   ViewRel     this pixel's world position minus the camera's
//   SceneDepth  depth of the opaque scene behind this pixel
//   PixelDepth  depth of this pixel
//   Color       launcher identity colour, linear (written once per launch by C++)
//   Age         0 when the ring appears .. 1 when it is gone (every frame by C++)
//   FloorBelowCamera  height of the camera above the floor under the car, cm (every frame by C++)

float2 p = UV * 2.0 - 1.0;
float age = saturate(Age);
float pose = floor(Time * max(Fps, 1.0));
float radius = clamp(Radius, 0.1, 0.9);
float teeth = max(floor(Teeth), 4.0);

float r = length(p);
float ang = atan2(p.y, p.x);
float back = pow(saturate(-cos(ang)), max(BackPower, 0.05));          // 0 on the nose side .. 1 straight behind

float turn = (ang / 6.2831853 + 0.5) * teeth;
float tooth = fmod(floor(turn), teeth);
float f = frac(turn);
float tip = 1.0 - abs(f - 0.5) * 2.0;                                 // 0 between two spikes .. 1 at a tip
float len = (0.55 + 0.7 * frac(sin((tooth * 3.7 + pose * 5.1) * 53.17) * 43758.5453)) * back;
float thin = pow(1.0 - age, max(ThinPower, 0.01));
float erode = saturate((age - ErodeStart) / max(1.0 - ErodeStart, 1e-3)) * max(ErodeAmount, 0.0);
float kept = step(erode, frac(sin((tooth * 9.1 + 3.0) * 91.7) * 43758.5453)) * thin;

// How far outside the ring line each band reaches, in ring radii: an even line all round, plus what the rear side adds.
float front = max(FrontThickness, 0.0) * kept;
float rear = max(RearThickness, 0.0) * back * kept;
float spike = max(SpikeLength, 0.0) * len * tip * kept;
// The quad is squashed along the car, which would squash the line on the nose side to nothing: read the squash off the
// screen and widen the line by it, so it is as thick on the nose as at the top and bottom.
float squash = saturate(length(float2(ddx(p.y), ddy(p.y))) / max(length(float2(ddx(p.x), ddy(p.x))), 1e-6));
float even = 1.0 / max(length(float2(cos(ang) * squash, sin(ang))), 0.2);
float3 lineOut = float3(1.0, 0.62, 0.3) * front * even;               // paint, pale band, white core
float3 rearOut = float3(rear + spike, rear * 0.62 + spike * 0.45, rear * 0.3);
// The inner edge is the true ring. What the rear side adds is also stretched back along the car, so the spikes reach
// further behind than the squashed quad would let them.
float3 stretch = 1.0 + max(RearReach, 0.0) * rearOut;
float3 r2 = sqrt((p.x * p.x) / (stretch * stretch) + p.y * p.y);
float aa = max(fwidth(r), 1e-4);
float inside = smoothstep(radius - aa, radius + aa, r);
float3 band = inside * smoothstep(aa, -aa, r2 - radius * (1.0 + lineOut + rearOut)) * step(1e-4, kept);
float bodyMask = band.x;
float midMask = band.y * step(age, MidEnd);
float coreMask = band.z * step(age, CoreEnd);

float3 paint = Color * max(FillGain, 0.0);
float3 mid = lerp(Color, float3(1.0, 1.0, 1.0), saturate(MidLift)) * max(FillGain, 0.0);
float3 hot = float3(1.0, 1.0, 1.0) * max(CoreGain, 0.0);
float3 rgb = lerp(lerp(paint, mid, midMask), hot, coreMask);

// The rear half passes behind whatever stands on the floor at this pixel.
float sceneHeight = FloorBelowCamera + ViewRel.z * SceneDepth / max(PixelDepth, 1.0);
float shown = p.x < 0.0 ? step(sceneHeight, max(OccludeHeight, 0.0)) : 1.0;

// Nothing drawn may touch the quad border.
float border = smoothstep(1.0, 0.96, max(abs(p.x), abs(p.y)));
// Paint, not light: divided by the scene exposure, like the trail it belongs to.
return float4(rgb * max(Brightness, 0.0) / max(Exposure, 1e-4), saturate(bodyMask * shown * border * saturate(Opacity) * step(age, 0.999)));
