#version 450
// Direct presentation of a finished enlarged R5G6B5 image to a Win32 swapchain
// (B8G8R8A8_UNORM), with scanout.comp's staircase smoothing fused into the
// same pass. smoothed() must keep giving the same values as scanout.comp and
// present565.frag. When specialization constant OVERLAY=true, samples a small
// straight-alpha BGRA overlay image (FPS/stats pill) instead.
layout(constant_id=0) const bool OVERLAY=false;
layout(set=0,binding=0) uniform mediump sampler2D uColor;
layout(push_constant) uniform Push {
    ivec4 src;  // x=src_w, y=src_h, z=sx0, w=sy0
    ivec4 crop; // x=sx1, y=sy1, z=edges, w=linear
    ivec4 dst;  // x=dst_x, y=dst_y, z=dst_w, w=dst_h
} pc; // 48 bytes
layout(location=0) out vec4 outColor;

uint fetch565(ivec2 p){
    mediump vec3 c=texelFetch(uColor,clamp(p,ivec2(0),pc.src.xy-1),0).rgb;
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
    if(pc.crop.z==0 || p.x<=0 || p.y<=0 || p.x+1>=pc.src.x || p.y+1>=pc.src.y)return m;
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
    if(OVERLAY){
        if(pc.dst.z<=0 || pc.dst.w<=0){outColor=vec4(0.0);return;}
        vec2 uv=(gl_FragCoord.xy-vec2(pc.dst.xy))/vec2(pc.dst.zw);
        outColor=texture(uColor,clamp(uv,vec2(0.0),vec2(1.0)));
        return;
    }
    ivec2 f=ivec2(gl_FragCoord.xy);
    int crop_w=pc.crop.x-pc.src.z,crop_h=pc.crop.y-pc.src.w;
    if(pc.dst.z<=0 || pc.dst.w<=0 || crop_w<=0 || crop_h<=0 ||
       f.x<pc.dst.x || f.y<pc.dst.y || f.x>=pc.dst.x+pc.dst.z || f.y>=pc.dst.y+pc.dst.w){
        outColor=vec4(0.0,0.0,0.0,1.0);
        return;
    }
    // Exact 1:1 path (including slight crops like 1088 -> 1080): zero blur.
    // Shares the single smoothed() site with nearest scaling to keep SPIR-V compact.
    bool one_to_one=(pc.dst.z==crop_w && pc.dst.w==crop_h);
    ivec2 lo=pc.src.zw,hi=pc.crop.xy-1;
    vec2 uv=vec2(pc.src.zw)+(gl_FragCoord.xy-vec2(pc.dst.xy))*(vec2(crop_w,crop_h)/vec2(pc.dst.zw))-0.5;
    if(one_to_one || pc.crop.w==0){
        ivec2 p=one_to_one
            ?ivec2(pc.src.z+(f.x-pc.dst.x),pc.src.w+(f.y-pc.dst.y))
            :clamp(ivec2(floor(uv+0.5)),lo,hi);
        outColor=vec4(smoothed(p)*(1.0/255.0),1.0);
        return;
    }
    // Bilinear interpolation over the 4 smoothed source neighbours.
    vec2 base=floor(uv);
    vec2 t=uv-base;
    ivec2 p0=ivec2(base);
    vec3 col=vec3(0.0);
    for(int j=0;j<2;++j){
        float wy=j==0?(1.0-t.y):t.y;
        for(int i=0;i<2;++i){
            float wx=i==0?(1.0-t.x):t.x;
            col+=smoothed(clamp(p0+ivec2(i,j),lo,hi))*(wx*wy);
        }
    }
    outColor=vec4(col*(1.0/255.0),1.0);
}
