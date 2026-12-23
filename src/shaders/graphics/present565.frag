#version 450
// A finished enlarged 565 plane to the window, sampled from its own image:
// scanout.comp's staircase smoothing and present.frag's quarter turns in one
// pass. smoothed() must keep giving the same values as scanout.comp.
layout(set=0,binding=0) uniform mediump sampler2D uColor;
layout(push_constant) uniform Push {ivec4 dims;ivec4 opt;} pc; // image width,height, window width,height / edges, quarter turns
layout(location=0) out vec4 outColor;

uint fetch565(ivec2 p){
    mediump vec3 c=texelFetch(uColor,clamp(p,ivec2(0),pc.dims.xy-1),0).rgb;
    c=c*vec3(31.0,63.0,31.0)+0.5;
    highp uvec3 k=uvec3(c);
    return k.r|(k.g<<5u)|(k.b<<11u);
}
uvec3 expand(uint w){
    uint r=w&31u,g=(w>>5u)&63u,b=(w>>11u)&31u;
    return uvec3((r<<3u)|(r>>2u),(g<<2u)|(g>>4u),(b<<3u)|(b>>2u));
}
vec3 smoothed(ivec2 p){
    vec3 m=vec3(expand(fetch565(p)));
    if(pc.opt.x==0 || p.x<=0 || p.y<=0 || p.x+1>=pc.dims.x || p.y+1>=pc.dims.y)return m;
    uint nw=fetch565(p-ivec2(0,1)),sw=fetch565(p+ivec2(0,1)),ww=fetch565(p-ivec2(1,0)),ew=fetch565(p+ivec2(1,0));
    // Two equal neighbours in a line mean no slope in that direction.
    if(nw==sw || ww==ew)return m;
    vec3 n=vec3(expand(nw)),s=vec3(expand(sw)),w=vec3(expand(ww)),e=vec3(expand(ew));
    const vec3 lum=vec3(0.299,0.587,0.114);
    float dy=dot(n-s,lum),dx=dot(w-e,lum);
    float slope=min(abs(dx),abs(dy)),contrast=max(abs(dx),abs(dy));
    if(slope<max(10.0,contrast*0.18))return m;
    vec3 a=dx>0.0?w:e,b=dy>0.0?n:s,c=dx>0.0?e:w,d=dy>0.0?s:n;
    float bright=dot(a-m,lum)+dot(b-m,lum),dark=dot(m-c,lum)+dot(m-d,lum);
    vec3 pair=bright>dark?a+b:c+d;
    float cov=0.24*smoothstep(10.0,56.0,slope)*(slope/contrast);
    return clamp(floor(mix(m,pair*0.5,cov)+0.5),0.0,255.0);
}
void main(){
    ivec2 f=ivec2(gl_FragCoord.xy),last=pc.dims.zw-1;
    ivec2 p=pc.opt.y==1?ivec2(f.y,last.y-f.x):pc.opt.y==2?last-f:pc.opt.y==3?ivec2(last.x-f.y,f.x):f;
    outColor=vec4(smoothed(p)*(1.0/255.0),1.0);
}
