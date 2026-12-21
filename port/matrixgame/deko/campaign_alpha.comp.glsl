#version 450 core
// Exact RGB565 alpha paths of OKGF and the original atmosphere compositor.
layout(local_size_x=8,local_size_y=8,local_size_z=1) in;
layout(std430,binding=0) readonly buffer AlphaInput { uint data[]; };
layout(std430,binding=1) buffer AlphaOutput { uint pixels[]; };
uint readByte(uint address) {return (data[address>>2]>>((address&3u)*8u))&255u;}
uint scale63(uint channel,uint factor) {return (channel*factor-uint(factor>32u && channel!=0u))/63u;}
uint blend565(uint source,uint destination,uint alpha) {
    uint r=scale63(source>>11,alpha)+scale63(destination>>11,63u-alpha);
    uint g=scale63((source>>5)&63u,alpha)+scale63((destination>>5)&63u,63u-alpha);
    uint b=scale63(source&31u,alpha)+scale63(destination&31u,63u-alpha);
    return (r<<11)|(g<<5)|b;
}
uint mul255(uint a,uint b){return (a*b+127u)/255u;}
uint pack565(uint r,uint g,uint b){return ((r<<8)&0xf800u)|((g<<3)&0x7e0u)|(b>>3);}
uint shadePixel(uint x,uint y,uint destination){
    if(x>=data[0])return destination;
    uint mode=data[3];
    uint address=data[5]+y*data[4];
    uint color=mode==0u?data[(address>>2)+x]:data[data[6]+readByte(address+x)];
    uint a=color>>24;
    if(mode==2u){
        if(a==0u)return destination;
        uint front=pack565(mul255(a,color&255u),mul255(a,(color>>8)&255u),mul255(a,(color>>16)&255u));
        uint inverse=255u-a;
        uint back=pack565(mul255(inverse,(destination>>8)&248u),mul255(inverse,(destination>>3)&252u),mul255(inverse,(destination<<3)&248u));
        return (front+back)&65535u;
    }
    a>>=2;
    if(a==0u)return destination;
    uint r=(mode==0u?(color>>16)&255u:color&255u)>>3;
    uint b=(mode==0u?color&255u:(color>>16)&255u)>>3;
    uint g=((color>>8)&255u)>>2;
    uint packedColor=(r<<11)|(g<<5)|b;
    return a>=62u?packedColor:blend565(packedColor,destination,a);
}
void main(){
    uint pairX=gl_GlobalInvocationID.x,y=gl_GlobalInvocationID.y;
    uint stride=data[8],originX=data[9],originY=data[10];
    uint pairs=stride==0u?data[2]:data[11];
    if(pairX>=pairs||y>=data[1])return;
    uint at=stride==0u?y*data[2]+pairX:(originY+y)*stride+(originX>>1)+pairX;
    uint value=pixels[at],x=pairX*2u-(originX&1u);
    pixels[at]=shadePixel(x,y,value&65535u)|(shadePixel(x+1u,y,value>>16)<<16);
}
