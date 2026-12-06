// PathUV stays anchored to the driven stroke as the ribbon grows, bends and changes width.
float s = PathUV.x;
float v = PathUV.y;
float t = Phase * 6.2831853;
float stream = v + 0.17 * sin(1.8*s + 0.32*sin(t)) + 0.09 * sin(3.4*s - 0.23*cos(t));
stream += 0.035 * (ViewWS.x - ViewWS.y);
float fold = stream - 0.18;
// Let the soft reflections widen, split and fade along the stroke.
float spread = 0.25 + 0.075 * cos(1.3*s - 0.35*sin(t));
float ribbon = exp2(-2.0 * (fold/spread) * (fold/spread));
float split = 0.24 + 0.31 * sin(1.1*s + 0.28*cos(t));
float secondFold = (fold + split) / (0.15 + 0.04*sin(s));
float second = exp2(-1.8 * secondFold * secondFold);
float highlight = (1.0 - smoothstep(0.0, 0.10, abs(fold + 0.045))) *
                  smoothstep(-0.1, 0.95, sin(1.5*s - 0.35*cos(t)));
float depth = -Edge.x + Edge.y * saturate(PaintEnabled) * (0.36 + 0.25*sin(4.1*s + 3.2*v) + 0.09*cos(6.4*s - v));
float lip = exp(-0.43 * abs(depth - 2.4));
float3 film = Body.rgb * (0.75 + 0.33*cos(2.8*stream + 0.4*sin(t)));
film += Jade.rgb * ((0.28 + 0.10*cos(1.2*s))*ribbon + 0.19*second + 0.19*lip);
film += Mint.rgb * (0.22*highlight + 0.09*lip);
float opacity = smoothstep(0.0, 3.0, depth) * (0.60 + 0.19*ribbon + 0.07*second + 0.07*highlight);
return float4(film, opacity);
