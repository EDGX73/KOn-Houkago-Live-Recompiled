#version 450
// A finished RGBA image (one word per pixel) to the window, turned to the
// panel's own orientation so the display hardware shows it as it is.
layout(set=0,binding=0,std430) readonly buffer Image {uint words[];};
layout(push_constant) uniform Push {ivec4 cfg;} pc; // row stride, width, height, quarter turns
layout(location=0) out vec4 outColor;
void main(){
    ivec2 f=ivec2(gl_FragCoord.xy),last=pc.cfg.yz-1;
    ivec2 p=pc.cfg.w==1?ivec2(f.y,last.y-f.x):pc.cfg.w==2?last-f:pc.cfg.w==3?ivec2(last.x-f.y,f.x):f;
    outColor=vec4(unpackUnorm4x8(words[p.y*pc.cfg.x+p.x]).rgb,1.0);
}
