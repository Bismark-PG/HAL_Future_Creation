int panel = (int)floor(UV.x * 10.);
float3 glow = BaseLift;
if (panel == 3) glow += float3(1.46,.72,.095)*(.67+.33*saturate(Signal));
if (panel == 4) glow += float3(1.22,.42,.02);
if (panel == 5) glow += float3(1.05,.018,.012)*(.68+.84*Signal);
if (panel == 6) glow += float3(2.8,.16,.05)*(.59+Signal);
return glow;
