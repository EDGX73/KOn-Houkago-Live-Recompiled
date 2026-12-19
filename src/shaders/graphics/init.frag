#version 450
// Loads a plane from words: original pixels (div = scale) or the enlarged
// plane of the compute path (div = 1).
layout(set=0,binding=0,std430) readonly buffer Color {uint colorWords[];};
layout(set=0,binding=1,std430) readonly buffer Depth {uint depthWords[];};
layout(push_constant) uniform Push {uvec4 cfg;} pc; // div, color stride, depth stride, 1 color | 2 depth
layout(location=0) out vec4 outColor;
void main(){
    uvec2 p=uvec2(gl_FragCoord.xy)/pc.cfg.x;
    outColor=vec4(0.0);
    if((pc.cfg.w&1u)!=0u){
        uint c=colorWords[p.y*pc.cfg.y+p.x];
        outColor=vec4(float(c&31u)/31.0,float((c>>5u)&63u)/63.0,float((c>>11u)&31u)/31.0,1.0);
    }
    gl_FragDepth=(pc.cfg.w&2u)!=0u?float(depthWords[p.y*pc.cfg.z+p.x]&0xFFFFu)/65535.0:0.0;
}
