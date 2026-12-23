#version 450
// Variants: TEX (modulate), PERSP (screen-linear u*p, v*p and p).
// Depth comes from the rasterizer: writing gl_FragDepth would give the same
// value and disable early depth rejection. A discard disables it as well, so
// pipelines without alpha test compile it away through ALPHA_TEST.
layout(constant_id=0) const bool ALPHA_TEST=true;
layout(set=0,binding=0) uniform mediump sampler2D uTex;
layout(location=0) in vec4 vColor;
layout(location=1) in vec2 vUV;
layout(location=2) in float vP;
layout(push_constant) uniform Push {uvec4 alpha;} pc; // mask, reference, enabled, fixed source factor (bit 31: in use)
layout(location=0) out mediump vec4 outColor;
void main(){
#ifdef TEX
#ifdef PERSP
    mediump vec4 t=texture(uTex,vUV/vP);
#else
    mediump vec4 t=texture(uTex,vUV);
#endif
    // Alpha is exact: it feeds the test. Color rounds once, to 565.
    float a=clamp(floor((floor(vColor.a+0.5)+1.0)*floor(t.a*255.0+0.5)*(1.0/256.0)),0.0,255.0);
    mediump vec3 k=vColor.rgb*(1.0/256.0)+1.0/256.0;
    mediump vec3 c=k*t.rgb-0.5/255.0;
#else
    float a=floor(vColor.a+0.5);
    mediump vec3 c=vColor.rgb*(1.0/255.0);
#endif
    if(ALPHA_TEST && (uint(clamp(a,0.0,255.0))&pc.alpha.x)<=pc.alpha.y)discard;
    // Blend 0xAA: the fixed source factor scales the color before the fixed-
    // destination blend (ONE, CONSTANT_COLOR).
    if(pc.alpha.w!=0u){
        mediump vec3 factor=vec3(uvec3(pc.alpha.w,pc.alpha.w>>8u,pc.alpha.w>>16u)&255u)*(1.0/255.0);
        c*=factor;
    }
    outColor=vec4(c,a*(1.0/255.0));
}
