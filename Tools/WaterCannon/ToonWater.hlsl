// UV.y 0..1 wraps once around the jet, with the seam underneath.
// Spray and contact foam carry their own blue-to-white ramp above 2.
if (UV.y > 2.01)
{
    float fold = saturate((UV.y-2.02)/.96);
    float3 film = lerp(Shadow*float3(.40,.32,.84),Middle,smoothstep(.14,.46,fold));
    float3 foam = lerp(film,lerp(Middle,Crest,.48),smoothstep(.45,.58,fold));
    return lerp(foam,Crest*1.20,smoothstep(.62,.80,fold));
}

// Across the arched fan the crown faces upward and the thin flanks roll
// down into deep blue. Preserve that value structure from the game camera.
float a = (UV.y-.5)*6.283185;
float u = UV.x - Travel;
float s = sin(a);
float top = saturate(cos(a)*4.);
float edge = abs(s);
float ripple = .046*sin(1.86*u+4.2*s) + .026*sin(3.18*u-5.9*s);
float side = s + ripple*(1.-edge*.72);
float lit = saturate(.98 - abs(side+.085)*1.26);
float3 deep = Shadow*float3(.34,.29,.86);
float3 wing = lerp(deep,Middle*float3(.19,.42,.96),smoothstep(.04,.38,lit));
float3 body = lerp(wing,Middle*float3(.54,1.12,1.11),smoothstep(.37-Soft,.55+Soft,lit));
// One broad key, a shaded roll on the far side and a thin return light.
// Keep the value change across the width visible even directly overhead.
float ridge = smoothstep(.47,.95,lit);
float farSide = smoothstep(-.08,.43,side)*(1.-smoothstep(.45,.72,side));
body = lerp(body,Middle*float3(1.18,1.39,1.18),ridge*.74);
body = lerp(body,deep,.70*farSide);
float shoulder = 1.-smoothstep(.025,.196,abs(side+.255));
float sweep = sin(1.57*u+.6*sin(4.*s)) + .41*sin(3.41*u-7.*s);
body = lerp(body,Crest*1.07,shoulder*(.52+.36*smoothstep(-.38,.57,sweep)));
// The leading edges of the travelling ripples curve around the crown.
float phase = 1.68*u+3.9*side*side+.43*sin(2.97*u+2.4*side);
float arc = 1.-smoothstep(.03,.26,abs(sin(phase*.5)));
float patchiness = smoothstep(.34,1.,sin(6.7*side+1.32*u)+.37*sin(12.1*side-1.7*u));
body = lerp(body,Crest,arc*patchiness*(1.-smoothstep(.32,.84,edge))*.66);
body = lerp(deep,body,top);

// Detached glints travel lengthwise over the same connected surface.
float roll = side + .031*sin(2.2*u-5.*side);
float streak = 1.-smoothstep(.055,.29,abs(sin(11.*roll + .61*sin(1.49*u+3.7*s))));
float fleck = 1.-smoothstep(.03,.20,abs(sin(20.*roll-.66)));
float gate = sin(2.33*u+6.*s)+.52*sin(3.63*u-9.*s);
float lip = smoothstep(.947,.997,edge)*(.14+.52*smoothstep(-.35,.73,sweep));
float reflectionBand = 1.-smoothstep(.009,.048,abs(roll-.46));
float foam = streak*smoothstep(.11,1.,gate) + .78*fleck*smoothstep(.45,1.4,-gate);
float glint = reflectionBand*(.27+.71*smoothstep(-.74,.48,-sweep));
return lerp(body,Crest*1.08,saturate((foam+glint)*top + lip));
