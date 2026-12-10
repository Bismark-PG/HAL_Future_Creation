// Pixel derivatives measure the actual Image aspect, including DPI/window resizing.
float aspect = length(ddy(UV)) / max(length(ddx(UV)), 1.e-7);
float side = max(TriangleSize, 0.02);
float2 p = (UV - 0.5) * float2(aspect, 1.0) / side;
// A triangular lattice, split across each parallelogram's shared diagonal.
float2 lattice = float2(p.x - p.y / 1.7320508075688772, p.y / 0.8660254037844386);
int2 cell = int2(floor(lattice));
float2 local = frac(lattice);
uint facing = (local.x + local.y > 1.0) ? 1u : 0u;
// Integer avalanche hashing avoids the spatial correlation of sine/dot hashes.
uint h = uint(cell.x) * 1597334677u ^ uint(cell.y) * 3812015801u
       ^ facing * 2798796415u ^ uint(round(Seed)) * 1979697957u;
h ^= h >> 16; h *= 2146121005u; h ^= h >> 15; h *= 2221713035u; h ^= h >> 16;
float phase = float(h & 0x00ffffffu) / 16777216.0;
h ^= 2891336453u; h ^= h >> 16; h *= 2146121005u; h ^= h >> 15;
float rateRandom = float(h & 0x00ffffffu) / 16777216.0;
h ^= 1181783497u; h ^= h >> 16; h *= 2221713035u; h ^= h >> 16;
float peakRandom = float(h & 0x00ffffffu) / 16777216.0;
float loopSeconds = max(LoopPeriod, 1.0);
// Quantize frequency, rather than resetting an arbitrary oscillator at the seam.
// At 60 s / 1x, cycles 6..12 give independent periods 10..5 s.
float slowCycles = max(1.0, ceil(loopSeconds * max(AnimationSpeed, 0.0) / 11.0));
float fastCycles = max(slowCycles, floor(loopSeconds * max(AnimationSpeed, 0.0) / 5.0));
float cycles = slowCycles + floor(rateRandom * (fastCycles - slowCycles + 1.0));
cycles = AnimationSpeed > 0.0 ? cycles : 0.0;
float seconds = lerp(RealSeconds, PreviewTime, saturate(UsePreviewTime));
float angle = 6.283185307179586 * (frac(seconds / loopSeconds) * cycles + phase);
float pulse = pow(saturate(0.5 + 0.5 * sin(angle)), 2.5);
float alpha = lerp(0.12, 0.50, peakRandom) * max(BrightnessIntensity, 0.0) * pulse;
// Screen blending is internal: the UI material outputs the entire opaque background.
return 1.0 - (1.0 - saturate(BaseColor)) * (1.0 - saturate(HighlightColor) * saturate(alpha));
