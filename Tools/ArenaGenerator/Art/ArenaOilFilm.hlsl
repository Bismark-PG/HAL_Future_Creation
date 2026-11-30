// UV2.x measures signed distance from the gameplay disc in cm. UV2.y is the
// extra painted margin supplied by BuildDisc. All pattern coordinates are local.
float radius = max(TravelCm > 0.0 ? TravelCm : length(Position.xy) - Edge.x, 1.0);
float2 p = Position.xy / radius;
float t = Phase * 6.2831853;
float style = saturate(CartoonMix);
float2 drift = float2(sin(t + 2.2 * p.y + 0.8 * p.x), cos(t - 2.5 * p.x));
float2 q = p + 0.086 * drift + 0.035 * float2(cos(3.0 * p.y - t), sin(3.2 * p.x + t));
float2 uv = 0.50 + 0.36 * float2(dot(q, float2(0.90, 0.44)), dot(q, float2(-0.44, 0.90)));
float3 swatch = pow(max(Texture2DSample(FlowTexture, FlowTextureSampler, uv).rgb, 0.00005), 0.4545);
float relief = smoothstep(0.035, 0.58, dot(swatch, float3(0.23, 0.65, 0.12)));

// Film thickness makes teal, violet and copper travel together on one folded band.
float x = dot(q, float2(0.81, 0.59));
float y = dot(q, float2(-0.59, 0.81));
float bend = 0.36 * sin(2.85 * x + 0.32 * sin(t)) - 0.19 * sin(4.1 * x - 0.26 * cos(t));
float fold = y - bend - 0.10 + 0.090 * sin(3.4 * y + 4.5 * x + 0.4 * cos(t))
           + 0.045 * sin(6.1 * x + 3.5 * y + 0.6 * sin(t)) + 0.032 * (relief - 0.42);
float f = fold * (1.0 + 0.4 * sin(3.5 * x + 0.45 * sin(t))) + 0.035 * (ViewWS.x - ViewWS.y);
float shade = 0.36 + 0.64 * smoothstep(-0.88, 0.20, 0.78 * x - 0.62 * y + 0.26 * relief);
float softBand = exp(-32.0 * f * f);
float band = lerp(softBand, smoothstep(0.09, 0.68, softBand), style) * shade;
float sideBand = 0.22 * exp(-32.0 * abs(f + 0.43 + 0.10 * sin(4.7 * x)));
float hue = 8.4 * f + 2.05 * x + 0.55 * relief;
float3 film = lerp(Teal.rgb, Violet.rgb, smoothstep(-0.70, 0.62, sin(hue + 0.55)));
film = lerp(film, Copper.rgb, smoothstep(0.18, 0.98, sin(hue - 1.50)));

// Group the fine threads and give the strongest highlight a clean, tapered shoulder.
float spacing = lerp(39.0, 24.0, style);
float threads = 0.25 + 0.58 * smoothstep(lerp(-0.40, 0.03, style), lerp(0.92, 0.62, style),
                                         cos(spacing * f + 4.4 * x + 2.85 * relief));
threads += 0.17 * (1.0 - style) * pow(saturate(0.5 + 0.5 * cos(103.0 * f + 5.1 * x + 3.3 * relief)), 3.0);
float streak = exp(-67.0 * abs(f + 0.08));
streak = lerp(streak, 1.0 - smoothstep(0.010, 0.041, abs(f + 0.08)), style);
float3 silver = float3(0.058, 0.068, 0.070);
float3 reflection = film * (band * threads + sideBand) * 0.46;
reflection += swatch * swatch * float3(0.055, 0.067, 0.065) * (1.0 - 0.42 * style);
reflection += silver * streak * shade * (0.13 + 0.25 * relief);
reflection += float3(0.030, 0.036, 0.031) * exp(-86.0 * abs(f - 0.041)) * shade * smoothstep(0.20, 0.75, relief);
float3 oil = float3(0.00056, 0.00079, 0.00105) + float3(0.0014, 0.0017, 0.0018) * relief;

// The wet lip follows the playable circle. Its scallops fit inside the authored paint margin.
float angle = atan2(p.y, p.x);
float wobble = 0.48 * sin(3.0 * angle + 0.4) + 0.28 * sin(5.0 * angle - 1.5)
             + 0.18 * sin(7.0 * angle + 0.6) + 0.06 * sin(12.0 * angle + 0.4 * sin(t));
float margin = max(0.0, Edge.y) * saturate(PaintEnabled);
float depth = -Edge.x + margin * (0.50 + 0.48 * wobble);
float lipSize = max(0.15, min(7.0, radius * 0.012));
// The thin outer film still marks the full footprint. Its thicker, irregular inner bank
// catches the glint instead of drawing a perfect luminous ring around the game cylinder.
float bankWidth = min(radius * 0.048, 42.0) * (0.56 - 0.44 * wobble) * saturate(PaintEnabled);
float bankDepth = depth - bankWidth;
float lip = exp(-abs(bankDepth / lipSize - 0.8) * 1.35);
float lipShade = exp(-abs(bankDepth / lipSize - 2.6) * 0.5);
float rimBody = exp(-abs(bankDepth / lipSize - 5.2) * 0.16);
float facing = 0.54 + 0.46 * cos(angle - 0.95);
float glancing = 0.30 + 0.70 * pow(0.5 + 0.5 * cos(3.0 * angle - 1.3 + 0.25 * sin(t)), 1.4);
float3 edgeColor = lerp(Teal.rgb, Violet.rgb, 0.5 + 0.5 * sin(2.0 * angle + 0.28 * cos(t)));
reflection += edgeColor * (0.053 * rimBody + 0.68 * lip) * (0.26 + 0.74 * facing) * glancing;
float3 color = (oil + max(FilmGain, 0.0) * reflection) * (1.0 - 0.4 * lipShade);
float feather = smoothstep(0.0, lipSize, depth);
float thickness = smoothstep(-lipSize, 1.4 * lipSize, bankDepth);
float coverage = lerp(0.42, 0.81 + 0.13 * band - 0.09 * rimBody, thickness);
return float4(color, feather * coverage);
