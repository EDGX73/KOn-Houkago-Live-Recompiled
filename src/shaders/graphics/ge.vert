#version 450
// Projected GE geometry on an enlarged plane. Positions are in fixed
// 1920x1088 units whatever the internal scale; the GE has already divided by
// W, so varyings are linear on screen and perspective is undone per fragment.
layout(location=0) in vec2 inPos;
layout(location=1) in vec2 inUV;
layout(location=2) in vec4 inColor;
layout(location=3) in float inZ;
layout(location=4) in float inW;
layout(location=0) out vec4 vColor;
layout(location=1) out vec2 vUV;
layout(location=2) out float vP;
void main(){
    gl_Position=vec4(inPos.x/960.0-1.0,inPos.y/544.0-1.0,clamp(inZ/65535.0,0.0,1.0),1.0);
    vColor=inColor;vUV=inUV*inW;vP=inW;
}
