// A narrow gilt leading line, with just enough ink underneath to survive a bright tile.
float u = saturate(UV.x);
float v = UV.y * 2.0 - 1.0;
float bow = sin(3.14159 * u);
float aa = clamp(fwidth(v)*.65, .009, .11);
float d = abs(v-.075*bow);
float width = .02+.107*u;
float coreLine = 1.-smoothstep(width-aa,width+aa,d);
float glint = 1.-smoothstep(0.,width+.5*aa,d);
float fringe = (1.-smoothstep(.1*u,.47*u+.02,d))*.54;
float flank = 1.-smoothstep(.009,.045+aa,abs(v+.39*bow));
float streak = max(coreLine,flank*bow*.58);
float3 gold = lerp(float3(1.6,.47,.045),float3(2.8,1.9,.66),glint);
return float4(lerp(float3(.026,.012,.038),gold,streak),max(fringe,streak)*smoothstep(.0,.42,u));
