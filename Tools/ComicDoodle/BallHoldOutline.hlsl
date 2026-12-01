// Held-ball ownership outline, traced along the real silhouette of the car that holds a ball. Post process, no texture.
// The holder's visible meshes write a reserved custom stencil value (UHALHoldOutlineSubsystem); this pass grows that mask
// by a few distances and keeps the bands between them. Two lines in the holder's colour, the same pair as the orbit rings on
// the ball (BallHoldRing.hlsl): an inner line on the car's contour and an outer line whose distance ripples round the car.
// Every length is in body widths as they appear on screen, so the outline reads the same on every car and at every zoom.
// Inputs are Custom node pins supplied by Tools/ComicDoodle/CreateComicDoodleAssets.py.
//   Scene14 scene colour, Scene1 scene depth, Scene13 custom depth, Scene25 custom stencil (at this pixel)
//   Time    seconds
//   Exposure  scene exposure scale (Eye Adaptation node)
//   Target<n>Shape  stencil value, pop scale, body width as a share of the viewport height (written by C++)
//   Target<n>Place  centre of the car in viewport UV, and how far from it the outline can reach (viewport heights)
//   Target<n>Color  holder identity colour, linear

struct HoldOutline
{
	float Tolerance;
	float2 ViewSize;
	float2 BufferUV(float2 p, int textureId) { return ClampSceneTextureUV(ViewportUVToSceneTextureUV(p, textureId), textureId); }
	// 1 when the pixel at px shows the car and nothing at the asking pixel stands in front of it (the held ball, another car).
	float Hit(float2 px, float stencil, float sceneDepth)
	{
		float2 p = px / ViewSize;
		if (any(p < 0) || any(p > 1)) { return 0; }
		float id = SceneTextureLookup(BufferUV(p, 25), 25, false).r;
		if (abs(id - stencil) > 0.25) { return 0; }
		float d = SceneTextureLookup(BufferUV(p, 13), 13, false).r;
		return step(d, sceneDepth + Tolerance);
	}
	// 1 when the car is within the radius of this pixel: the car is far wider than any radius used, so its edge crosses the ring.
	float Near(float2 px, float radius, float stencil, float sceneDepth)
	{
		float hit = 0;
		[loop] for (int i = 0; i < 16; i++)
		{
			float a = i * 0.39269908;
			hit = max(hit, Hit(px + float2(cos(a), sin(a)) * radius, stencil, sceneDepth));
		}
		return hit;
	}
};

HoldOutline fx;
fx.Tolerance = DepthTolerance;
fx.ViewSize = GetSceneTextureViewSize(14).xy;
float2 px = GetViewportUV(Parameters) * fx.ViewSize;
float3 result = Scene14.rgb;
float sceneDepth = Scene1.r;

float3 shapes[4];
float3 places[4];
float3 colours[4];
shapes[0] = Target0Shape; shapes[1] = Target1Shape; shapes[2] = Target2Shape; shapes[3] = Target3Shape;
places[0] = Target0Place; places[1] = Target1Place; places[2] = Target2Place; places[3] = Target3Place;
colours[0] = Target0Color; colours[1] = Target1Color; colours[2] = Target2Color; colours[3] = Target3Color;

[loop] for (int t = 0; t < 4; t++)
{
	float stencil = shapes[t].x;
	float scale = shapes[t].y;
	if (stencil < 0.5 || scale <= 0.0) { continue; }
	float2 rel = px - places[t].xy * fx.ViewSize;
	// Only pixels round this car pay for the search.
	if (length(rel) > places[t].z * fx.ViewSize.y) { continue; }
	// On the car itself: the outline is drawn outside the silhouette only.
	if (abs(Scene25.r - stencil) < 0.25 && Scene13.r <= sceneDepth + fx.Tolerance) { continue; }

	float unit = shapes[t].z * fx.ViewSize.y;
	// A whole number of waves closes on itself round the car.
	float wave = sin(round(max(WaveCount, 0.0)) * atan2(rel.y, rel.x) - Time * WaveSpeed * 6.2831853) * max(WaveAmp, 0.0);
	float innerAt = max(InnerGap, 0.0) * scale * unit;
	float innerHalf = max(InnerLine * unit, 0.75);
	float outerAt = max(InnerGap + OuterGap + wave, 0.0) * scale * unit;
	float outerHalf = max(OuterLine * unit, 0.75);

	float innerLo = innerAt - innerHalf > 0.5 ? fx.Near(px, innerAt - innerHalf, stencil, sceneDepth) : 0.0;
	float innerHi = fx.Near(px, innerAt + innerHalf, stencil, sceneDepth);
	float outerLo = fx.Near(px, max(outerAt - outerHalf, 0.5), stencil, sceneDepth);
	float outerHi = fx.Near(px, outerAt + outerHalf, stencil, sceneDepth);
	float inner = innerHi * (1.0 - innerLo);
	float outer = outerHi * (1.0 - outerLo);
	// Faint wash between the car and the outer line.
	float wash = outerLo * saturate(FillOpacity);

	// Paint, not light. Inside a post process material that runs before the tone mapper the engine hands over scene colour
	// with the pre-exposure taken out, and puts it back on what the material returns (PostProcessMaterialShaders.usf). So
	// colours here are plain scene values, the same as the emissive of the rings in the world, and like those rings the
	// paint is divided by the scene exposure: it then shows at the Brightness set here in every arena. (Multiplying by the
	// pre-exposure here, as this did at first, applied the exposure twice: the outline burnt out wherever a dim arena opened
	// the exposure up, and never matched the ring round the ball.)
	float level = max(FillGain, 0.0) * max(Brightness, 0.0) / max(Exposure, 1e-4);
	float3 paint = colours[t] * level;
	float3 mid = lerp(colours[t], float3(1.0, 1.0, 1.0), saturate(MidLift)) * level;
	float alpha = saturate(max(max(inner, outer), wash)) * saturate(Opacity);
	result = lerp(result, lerp(paint, mid, inner), alpha);
}
return result;
