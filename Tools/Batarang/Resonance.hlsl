// Flight glints, the pin strike and the final burst share one phase-driven quad;
// the expanding fire and cooling smoke are three separate, depth-tested volumes.
float2 p = UV * 2.0 - 1.0;
float aa = clamp(max(fwidth(p.x), fwidth(p.y)) * .7, .005, .07);
float t = saturate(Phase);
float radius = length(p);
float angle = atan2(p.y,p.x);
if (Burst < -.5)
{
    float sweep = smoothstep(.26,.94,abs(p.y)/max(.001,radius));
    float wingArc = .032*sweep-abs(radius-.84);
    float glow = (1.-smoothstep(.01,.15,abs(radius-.84)))*.33;
    return float4(2.55,1.4,.34,sweep*max(glow,smoothstep(-aa,aa,wingArc)));
}
if (Burst < .5)
{
    float front = 1.-pow(1.-t,3.);
    float spark = pow(abs(cos(4.5*angle+.32*sin(6.*angle))),7.);
    float reach = (.29+.65*front)*(.36+.59*spark);
    float gap = .65*front-.38*(1.-t);
    float rays = min(reach-radius,radius-gap);
    float hot = 1.-smoothstep(.10,.56,radius);
    float fill = max(smoothstep(-aa,aa,rays),hot*(1.-front));
    return float4(lerp(float3(2.5,.64,.045),float3(3.4,2.6,1.),hot),fill*(1.-smoothstep(.52,1.,t)));
}

// The asymmetric ivory flash peaks as the cloud buds are opening, then is gone.
float flashTime = smoothstep(.0,.055,t) * (1.-smoothstep(.14,.49,t));
float lobes = .38 + .62*pow(abs(cos(angle*3.5+.24)),3.3);
float flash = flashTime*(.15+.43*lobes) - radius;
float fragments = -2.;
float travel = 1.-pow(1.-t,2.3);
[unroll] for (int i=0; i<8; ++i)
{
    float a = (float)i*.785398 + .20*sin(i*5.3+.7);
    float2 dir = float2(cos(a),sin(a));
    float reach = .57+.28*(.5+.5*cos(i*2.91))+.10*dir.x;
    float2 d = p-dir*(.08+reach*travel);
    float lengthwise = dot(d,dir);
    float across = dot(d,float2(-dir.y,dir.x));
    float halfLen = (.06+.08*abs(dir.x))*(1.-.68*t);
    float halfWidth = (.020+.019*(.5+.5*sin(i*1.7)))*(1.-.57*t);
    float field = halfWidth*(1.-abs(lengthwise)/halfLen)-abs(across);
    fragments = max(fragments,field);
}
float chipTime = smoothstep(.015,.10,t)*(1.-smoothstep(.46,.91,t));
float chipAlpha = smoothstep(-aa,aa,fragments+.013)*chipTime;
float flashAlpha = smoothstep(-aa,aa,flash+.018)*flashTime;
float3 carbon = float3(.014,.013,.020);
float3 chips = lerp(carbon,float3(1.8,1.12,.44),smoothstep(-aa,aa,fragments));
float3 flame = lerp(float3(1.5,.32,.045),float3(2.7,2.1,1.35),smoothstep(.012,.09,flash));
float alpha = flashAlpha + chipAlpha*(1.-flashAlpha);
return float4((flame*flashAlpha + chips*chipAlpha*(1.-flashAlpha))/max(.001,alpha),alpha);
