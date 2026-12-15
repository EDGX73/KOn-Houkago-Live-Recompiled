// Presentation only. Never feed filtered pixels back into the guest framebuffer.
// At staircase corners, estimate coverage from the two neighbours on the
// opposite side of the edge. Straight strokes and flat interiors stay intact.
// Enlarged planes live strictly inside Storage1 ([kPlaneBase..kBgraBase)).
vec3 presentRGB(uint rawWord) {
    uint v=decodeColor(rawWord,pc.b.x);
    return vec3(v&255u,(v>>8u)&255u,(v>>16u)&255u);
}
uint resolveEdges(uint x,uint y) {
    uint pitch=pc.a.w,i=(pc.a.y-kChunk)+y*pitch+x;
    uint rawWord=w1[i];
    uint raw=decodeColor(rawWord,pc.b.x);
    if(pc.c.y==0u || x<=pc.b.y || y<=pc.b.z || x+1u>=pc.b.w || y+1u>=pc.c.x)return raw;
    uint rn=w1[i-pitch],rs=w1[i+pitch],rw=w1[i-1u],re=w1[i+1u];
    if(rn==rawWord && rs==rawWord && rw==rawWord && re==rawWord)return raw;
    vec3 m=vec3(raw&255u,(raw>>8u)&255u,(raw>>16u)&255u);
    vec3 n=presentRGB(rn),s=presentRGB(rs),w=presentRGB(rw),e=presentRGB(re);
    const vec3 lum=vec3(0.299,0.587,0.114);
    float dy=dot(n-s,lum),dx=dot(w-e,lum);
    float slope=min(abs(dx),abs(dy)),contrast=max(abs(dx),abs(dy));
    if(slope<max(10.0,contrast*0.18))return raw;
    // On a thin diagonal, averaging all four neighbours erases the line.
    // Choose only the pair that agrees and is most different from the centre.
    vec3 a=dx>0.0?w:e,b=dy>0.0?n:s;
    vec3 c=dx>0.0?e:w,d=dy>0.0?s:n;
    float bright=dot(a+b-2.0*m,lum),dark=dot(2.0*m-c-d,lum);
    vec3 pair=bright>dark?a+b:c+d;
    float cov=0.24*smoothstep(10.0,56.0,slope)*(slope/contrast);
    uvec3 result=uvec3(mix(m,pair*0.5,cov)+0.5);
    return result.x|(result.y<<8u)|(result.z<<16u);
}
