// Launch shock ring: the burst a ball leaves at the point it was shot from, in the comet trail's own paint.
// Drawn on a camera facing quad that C++ squashes along the shot as seen on screen and grows over the ring's life
// (HALBallComicFX::LaunchRingQuad), so the circle drawn here reads as a ring standing across the travel.
// Bands from the middle of the line outward: white-hot, pale, launcher colour. Hard edges, redrawn a few times per second.
// It never fades as a whole: the white goes first, the line thins, then breaks into pieces that burn away.
// Inputs are Custom node pins supplied by Tools/ComicDoodle/CreateComicDoodleAssets.py.
//   UV        0..1
//   Time      seconds
//   Exposure  scene exposure scale (Eye Adaptation node)
//   Color     launcher identity colour, linear (written once per launch by C++)
//   Age       0 when the ring appears .. 1 when it is gone (every frame by C++)
//   Seed      differs per ring, so two rings of one launch never tear in the same places (once per launch by C++)

float2 p = UV * 2.0 - 1.0;
float r = length(p);
float age = saturate(Age);
float pose = floor(Time * max(Fps, 1.0));
float count = max(floor(Segments), 3.0);
float turn = (atan2(p.y, p.x) / 6.2831853 + 0.5) * count;
float seg = floor(turn);
float f = frac(turn);
f = f * f * (3.0 - 2.0 * f);
float segA = fmod(seg, count);
float segB = fmod(seg + 1.0, count);

// Flame tongues on the outer edge: a new drawing every pose.
float tongue = lerp(frac(sin((segA + pose * 7.0 + Seed * 13.0) * 53.17) * 43758.5453),
	frac(sin((segB + pose * 7.0 + Seed * 13.0) * 53.17) * 43758.5453), f);
// Where the ring tears first as it burns out: fixed for the life of the ring, so the gaps open instead of flickering.
float tear = lerp(frac(sin((segA + Seed * 31.0) * 91.7) * 43758.5453), frac(sin((segB + Seed * 31.0) * 91.7) * 43758.5453), f);

float radius = clamp(Radius, 0.1, 0.9);
float thin = pow(1.0 - age, max(ThinPower, 0.01));
float inner = max(Thickness, 1e-3) * thin;
float outer = inner * (1.0 + (tongue - 0.5) * 2.0 * saturate(Jag));
float d = r - radius;
float edge = d > 0.0 ? d / max(outer, 1e-4) : -d / max(inner, 1e-4);     // 0 on the line .. 1 at its edge
float erode = saturate((age - ErodeStart) / max(1.0 - ErodeStart, 1e-3)) * max(ErodeAmount, 0.0);
float heat = 1.0 - edge - tear * erode;

float hw = clamp(fwidth(heat), 1e-4, 0.2);
float bodyMask = smoothstep(-hw, hw, heat);
float midMask = smoothstep(MidLevel - hw, MidLevel + hw, heat) * step(age, MidEnd);
float coreMask = smoothstep(CoreLevel - hw, CoreLevel + hw, heat) * step(age, CoreEnd);

float3 paint = Color * max(FillGain, 0.0);
float3 mid = lerp(Color, float3(1.0, 1.0, 1.0), saturate(MidLift)) * max(FillGain, 0.0);
float3 hot = float3(1.0, 1.0, 1.0) * max(CoreGain, 0.0);
float3 rgb = lerp(lerp(paint, mid, midMask), hot, coreMask);

// Nothing drawn may touch the quad border.
float border = smoothstep(1.0, 0.96, r);
// Paint, not light: divided by the scene exposure, like the trail it belongs to.
return float4(rgb * max(Brightness, 0.0) / max(Exposure, 1e-4), saturate(bodyMask * border * saturate(Opacity) * step(age, 0.999)));
