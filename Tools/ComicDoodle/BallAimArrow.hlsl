// Held-ball aim arrow, drawn on a flat ground quad from its UV. No texture.
// Look: a chevron ( ^ along the shot) with round corners and ends, made of the same flame as the launched ball's comet (BallTrailComet.hlsl): holder colour at
// the edge, a pale band, a white-hot heart, flame tongues streaming from the tail toward the tip. It is the shot that
// has not been fired yet: the comet will leave along it.
// Only the flame moves - the arrow's direction is the quad's own +X and never moves; the tip stays crisp so it points.
// Inputs are Custom node pins supplied by Tools/ComicDoodle/CreateComicDoodleAssets.py.
//   UV      quad coordinates, 0..1; U runs along the arrow when FlipAxes is 0, V when it is 1
//   Aspect  quad length over width (written by C++)
//   Time    seconds
//   Color   holder identity colour, linear (written once per capture by C++)
//   Exposure  scene exposure scale (Eye Adaptation node)

float2 uv = FlipAxes > 0.5 ? UV.yx : UV;
// In half widths of the quad, so nothing is stretched: x from -Aspect at the tail end to +Aspect at the front, y -1..1 across.
float2 p = float2(uv.x * 2.0 - 1.0, uv.y * 2.0 - 1.0);
if (Reverse > 0.5) { p.x = -p.x; }
float aspect = max(Aspect, 0.1);
p.x *= aspect;
float aa = max(fwidth(p.x) + fwidth(p.y), 1e-4) * 0.75;
// A chevron: two round ended strokes from the tip back to the ends of the arms. The distance to them is exact, so every
// corner and end is round and the bands and the energy line follow the shape evenly.
// Placed from the tail end of the quad, so a longer quad only adds room ahead.
float tipX = max(TipX, 0.2) - aspect;
float backX = tipX - max(ArmLength, 0.1);
float2 arm = float2(backX - tipX, max(HeadWidth, 0.05));
float2 rel = float2(p.x - tipX, abs(p.y));
float along = saturate(dot(rel, arm) / dot(arm, arm));
float field = max(ShaftWidth, 0.02) - length(rel - arm * along);
// The clean shape, before the flame tears its arms: the energy line keeps its distance from this.
float shape = field;

// Flame tongues flowing toward the tip; strongest at the tail, gone at the head.
float2 n = float2(p.y * FlameDensity, p.x * FlameDensity * 0.6 - Time * ScrollSpeed);
float2 i0 = floor(n);
float2 f0 = frac(n);
f0 = f0 * f0 * (3.0 - 2.0 * f0);
float a = frac(sin(dot(i0, float2(127.1, 311.7))) * 43758.5453);
float b = frac(sin(dot(i0 + float2(1, 0), float2(127.1, 311.7))) * 43758.5453);
float c = frac(sin(dot(i0 + float2(0, 1), float2(127.1, 311.7))) * 43758.5453);
float e = frac(sin(dot(i0 + float2(1, 1), float2(127.1, 311.7))) * 43758.5453);
float noise = lerp(lerp(a, b, f0.x), lerp(c, e, f0.x), f0.y);
float tail = saturate((tipX - p.x) / (tipX - backX));                 // 0 at the tip .. 1 at the ends of the arms
field += (noise - 0.5) * max(FlameAmount, 0.0) * tail;
// A slow pulse of heat running from tail to tip: the shot gathering.
float pulse = sin((p.x - tipX) * 3.0 - Time * PulseSpeed) * 0.5 + 0.5;

float body = smoothstep(-aa, aa, field);
float midMask = smoothstep(MidDepth - aa, MidDepth + aa, field);
float coreMask = smoothstep(CoreDepth - aa, CoreDepth + aa, field - (1.0 - pulse) * max(PulseDepth, 0.0));
float3 paint = Color * max(FillGain, 0.0);
float3 mid = lerp(Color, float3(1.0, 1.0, 1.0), saturate(MidLift)) * max(FillGain, 0.0);
float3 hot = float3(1.0, 1.0, 1.0) * max(CoreGain, 0.0);
float3 rgb = lerp(lerp(paint, mid, midMask), hot, coreMask);
float aura = saturate(1.0 + field / max(AuraWidth, 0.01));
aura = aura * aura * saturate(AuraStrength) * (1.0 - body);
// Energy flow: thin copies of the chevron stream forward through it, one after another, fading in behind and out ahead.
// They start a little behind the arrow and run well past its tip: the travel has to be longer than the stroke is thick,
// or a copy has faded before it shows.
// It is the shot gathering along its line, so the arrow reads as energy and still points the same way.
float flow = 0.0;
int layers = int(clamp(round(FlowLayers), 0.0, 4.0));
[loop] for (int layer = 0; layer < layers; ++layer)
{
	float u = frac(Time * FlowSpeed + float(layer) / float(max(layers, 1)));
	// Drawn on steps, like the other doodle layers: a thin line that glides is smeared away by temporal anti-aliasing.
	if (FlowSteps > 0.5) { u = (floor(u * round(FlowSteps)) + 0.5) / round(FlowSteps); }
	float2 moved = float2(rel.x - lerp(-0.15, 1.0, u) * max(FlowTravel, 0.0), rel.y);
	float reach = saturate(dot(moved, arm) / dot(arm, arm));
	float copy = smoothstep(-aa, aa, max(FlowLine, 0.0) - length(moved - arm * reach));
	flow = max(flow, copy * smoothstep(0.0, 0.2, u) * (1.0 - smoothstep(0.75, 1.0, u)));
}
float around = flow * saturate(FlowOpacity) * step(0.0005, FlowLine) * (1.0 - body);
float alpha = body + max(aura, around);
rgb = lerp(paint, rgb, body);
// Paint, not light: divided by the scene exposure, so the arrow shows at the Brightness set here in every arena instead of
// growing brighter (and blooming) wherever a dim arena opens the exposure up.
return float4(rgb * max(Brightness, 0.0) / max(Exposure, 1e-4), saturate(alpha * saturate(Opacity)));
