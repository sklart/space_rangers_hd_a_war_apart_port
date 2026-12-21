#version 450 core
// Exact RGB565 lookup and truncated blending used by OKGF's planet rasterizer.
layout(local_size_x=8,local_size_y=8,local_size_z=1) in;
layout(std430,binding=0) readonly buffer PlanetInput { uint data[]; };
layout(std430,binding=1) buffer PlanetOutput { uint pixels[]; };

uint readByte(uint address) {
    return (data[address>>2] >> ((address&3u)*8u)) & 255u;
}
uint readWord(uint address) {
    return (data[address>>2] >> ((address&2u)*8u)) & 65535u;
}
uint scale63(uint channel,uint factor) {
    return (channel*factor-uint(factor>32u && channel!=0u))/63u;
}
uint blend565(uint source,uint destination,uint alpha) {
    uint r=scale63(source>>11,alpha)+scale63(destination>>11,63u-alpha);
    uint g=scale63((source>>5)&63u,alpha)+scale63((destination>>5)&63u,63u-alpha);
    uint b=scale63(source&31u,alpha)+scale63(destination&31u,63u-alpha);
    return (r<<11)|(g<<5)|b;
}
uint shadePixel(uint x,uint y,uint destination) {
    if(x>=data[0])return destination;
    uint row=data[4]+y*4u;
    uint first=data[row],count=data[row+1u];
    if(x<first || x-first>=count)return destination;
    uint sampleValue=data[data[row+2u]+x-first];
    uint sourceY=data[row+3u];
    uint sourceX=sampleValue&65535u;
    uint alphaEdge=(sampleValue>>16)&63u;
    bool edge=((sampleValue>>22)&1u)!=0u;
    uint lightBucket=(sampleValue>>23)&63u;
    for(uint i=0u;i<data[3];++i){
        uint layer=8u+i*6u;
        uint variant=data[layer+4u];
        uint bpp=variant==2u?1u:2u;
        uint sx=(data[layer+3u]+sourceX)&data[6];
        uint address=data[layer]+(sourceY-data[layer+2u])*data[layer+1u]+sx*bpp;
        uint index=readByte(address);
        uint bucket=lightBucket;
        uint alpha=edge?alphaEdge:63u;
        if(variant==3u)bucket=readByte(data[5]+bucket*64u+(readByte(address+1u)>>2));
        if(variant==4u){uint texAlpha=readByte(address+1u)>>2;alpha=edge?(alpha*texAlpha+31u)/63u:texAlpha;}
        uint color=readWord(data[layer+5u]+2u*(index*64u+bucket));
        destination=edge||variant==4u?blend565(color,destination,alpha):color;
    }
    return destination;
}
void main() {
    uint pairX=gl_GlobalInvocationID.x,y=gl_GlobalInvocationID.y;
    uint stride=data[32],originX=data[33],originY=data[34];
    uint pairs=stride==0u?data[2]:data[35];
    if(pairX>=pairs || y>=data[1])return;
    uint at=stride==0u?y*data[2]+pairX:(originY+y)*stride+(originX>>1)+pairX;
    uint value=pixels[at],x=pairX*2u-(originX&1u);
    pixels[at]=shadePixel(x,y,value&65535u)|(shadePixel(x+1u,y,value>>16)<<16);
}
