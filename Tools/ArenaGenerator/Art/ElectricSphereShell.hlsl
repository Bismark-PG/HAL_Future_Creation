// Niagara supplies mesh-local position and particle color/alpha for the active stage.
// Both discharge paths are attached to the dome. The camera only affects the thin rim.
float3 normal = normalize(LPos);
float facing = saturate(abs(dot(normalize(Parameters.TangentToWorld[2]), normalize(Parameters.CameraVector))));
float grazing = pow(1.0 - facing, max(RimFalloff, 0.1));
float rim = 1.0 - smoothstep(0.025, 0.15, facing);
// Begin can already repel a car. Leave a faint discharge on the growing mesh.
float charge = lerp(0.28, 1.0, saturate(Amt));
float glow = 0.0;
float wire = 0.0;

[unroll]
for (int k = 0; k < 2; ++k)
{
    float side = k == 0 ? -1.0 : 1.0;
    float direction = 0.72 + 0.33 * k + 0.12 * sin(Tm * 0.82 + 2.1 * k);
    float sine, cosine;
    sincos(direction, sine, cosine);
    float3 axis = normalize(float3(cosine, sine, 0.24));
    float3 tangent = float3(-sine, cosine, 0.0);
    float angle = atan2(dot(normal, tangent), dot(normal, cross(axis, tangent)));
    float latitude = dot(normal, axis);

    // Interpolate the tips of successive straight segments. Each channel changes
    // its bend at a different time, while the fork stays connected to its parent.
    float clock = Tm * 1.65 + k * 0.43;
    float epoch = floor(clock);
    float segment = (angle + 3.15) * max(Segments, 2.0);
    float2 endpoints = floor(segment) + float2(0, 1);
    float2 seed = endpoints * 1.318 + k * 3.71;
    float2 previous = frac(sin(seed + epoch * 1.917) * 4375.37);
    float2 next = frac(sin(seed + (epoch + 1.0) * 1.917) * 4375.37);
    float2 corners = lerp(previous, next, smoothstep(0.66, 0.94, frac(clock)));
    float fine = segment * 3.65;
    float2 tips = frac(sin((floor(fine) + float2(0, 1)) * 2.19 + k * 8.33) * 3191.57);
    float irregularity = (lerp(tips.x, tips.y, frac(fine)) - 0.5) * 0.18;
    float bend = (lerp(corners.x, corners.y, frac(segment)) - 0.5 + irregularity) * Amplitude;
    float midline = side * 0.48 + bend + 0.085 * sin(2.4 * angle + 1.7 * k);
    float distance = abs(latitude - midline);
    float span = abs(angle - side * 0.67) / max(Span, 0.1);
    float taper = 1.0 - smoothstep(0.78, 1.0, span);
    float width = max(Thickness, 0.001) * (0.40 + 0.60 * taper);
    float aa = 0.002;
#if PIXELSHADER
    aa = clamp(fwidth(latitude - midline) * 0.65, 0.001, 0.018);
#endif
    float trunk = (1.0 - smoothstep(max(width - aa, 0.0), width + aa, distance)) * taper;
    float halo = exp2(-distance / max(width * 2.0, aa)) * taper;

    float alongFork = (angle - side * 0.34) * side / max(ForkLength, 0.01);
    float forkFade = saturate(1.0 - alongFork) * step(0.0, alongFork);
    float forkLine = midline - side * alongFork * (0.25 + 0.028 * sin(segment * 2.5));
    float forkDistance = abs(latitude - forkLine);
    float forkWidth = width * 0.70 * sqrt(forkFade);
    float branch = (1.0 - smoothstep(max(forkWidth - aa, 0.0), forkWidth + aa, forkDistance)) * forkFade;
    float flicker = 0.86 + 0.14 * sin(Tm * 20.0 + k * 1.74);
    wire = max(wire, max(trunk, branch * 0.88) * flicker);
    glow = max(glow, max(halo, branch * 0.45) * flicker);
}

wire *= charge;
glow *= charge;
float3 particleHue = PColor / max(max(PColor.r, max(PColor.g, PColor.b)), 0.001);
float3 arcColor = lerp(ArcTint, particleHue * max(ArcTint.r, max(ArcTint.g, ArcTint.b)), 0.15);
float3 surface = ShellTint * (0.32 + grazing + rim * 1.35);
surface += ArcBoost * (glow * arcColor + wire * lerp(arcColor, float3(0.60, 0.69, 0.91), 0.75));
float opacity = ShellOpacity + RimOpacity * grazing + 0.22 * rim + 0.42 * glow + 0.80 * wire;
return float4(surface, saturate(opacity));
