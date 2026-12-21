#version 450 core
// Ordered RGB565 composition of clipped GI word and indexed planes.
layout(local_size_x=8,local_size_y=8,local_size_z=1) in;
layout(std430,binding=0) readonly buffer SpriteInput {uint data[];};
layout(std430,binding=1) buffer SpriteOutput {uint pixels[];};
uint rounded(uint value,uint factor){return (value*factor+31u)/63u;}
uint truncated(uint value,uint factor){return (value*factor-uint(factor>32u && value!=0u))/63u;}
uint applyPixel(uint value,uint destination){
    if(value==0u)return destination;
    if((value&0xc0000000u)==0xc0000000u){
        uint source=value&65535u,front=(value>>16)&63u,back=(value>>22)&63u;
        uint r=rounded((source>>10)&62u,front)+rounded((destination>>10)&62u,back);
        uint g=rounded((source>>5)&63u,front)+rounded((destination>>5)&63u,back);
        uint b=rounded((source&31u)*2u,front)+rounded((destination&31u)*2u,back);
        return (((r<<10)&0xf800u)|(g<<5)|(b>>1))&65535u;
    }
    if((value&0x30000000u)!=0u){
        uint a=(value>>16)&63u,source=value&65535u;
        uint result=source;
        if(a!=63u && !((value&0x20000000u)!=0u && a==62u)){
            uint r=truncated(source>>11,a)+truncated(destination>>11,63u-a);
            uint g=truncated((source>>5)&63u,a)+truncated((destination>>5)&63u,63u-a);
            uint b=truncated(source&31u,a)+truncated(destination&31u,63u-a);
            result=(r<<11)|(g<<5)|b;
        }
        if((value&0x00400000u)!=0u){
            uint shift=(value>>23)&7u;
            const uint masks[7]=uint[7](0xffffu,0x7befu,0x39e7u,0x18e3u,0x0861u,0x0020u,0u);
            result=(result>>shift)&masks[min(shift,6u)];
        }
        return result;
    }
    if((value&0x80000000u)!=0u){
        uint inverse=(value>>16)&63u;
        uint r=rounded((destination>>10)&62u,inverse)&62u;
        uint g=rounded((destination>>5)&63u,inverse);
        uint b=rounded((destination&31u)*2u,inverse)>>1;
        return (value+((r<<10)|(g<<5)|b))&65535u;
    }
    if((value&0x01000000u)!=0u){
        uint a=(value>>16)&63u;
        uint r=rounded((destination>>10)&62u,a)>>1;
        uint g=rounded((destination>>5)&63u,a);
        uint b=rounded((destination&31u)*2u,a)>>1;
        return (r<<11)|(g<<5)|b;
    }
    if((value&0x00800000u)!=0u)return (((value&65535u)>>1)&0x7befu)+((destination>>1)&0x7befu);
    if((value&0x00400000u)!=0u)return ((((value&65535u)>>2)&0x39e7u)+destination-((destination>>2)&0x39e7u))&65535u;
    if((value&0x08000000u)!=0u)return (destination+value)&65535u;
    return value&65535u;
}
uint samplePlane(uint plane,uint x,uint y){
    if(x>=data[0])return 0u;
    uint at=12u+plane*5u;
    if(x<data[at] || y<data[at+1u])return 0u;
    uint sx=x-data[at],sy=y-data[at+1u];
    if(sx>=data[at+2u] || sy>=data[at+3u])return 0u;
    uint payload=data[at+4u];
    if((payload&0x80000000u)!=0u)return payload&0x7fffffffu;
    return data[payload+sy*data[at+2u]+sx];
}
uint shadePair(uint x,uint y,uint destination){
    // The packet starts at an even RGB565 x, so both half-words belong to
    // the same 16x16 tile. Its plane indices retain the original draw order.
    uint tile=(y>>4)*data[8]+(x>>4),offset=data[10],indices=data[11];
    for(uint i=data[offset+tile];i<data[offset+tile+1u];++i){
        uint plane=data[indices+i];
        uint low=samplePlane(plane,x,y),high=samplePlane(plane,x+1u,y);
        if((low&0xfe000000u)==0x04000000u && (high&0xfe000000u)==0x02000000u){
            // OKGF adds the two packed words as a DWORD, including carry.
            destination+=(low&65535u)|((high&65535u)<<16);
        }else{
            destination=applyPixel(low,destination&65535u)|(applyPixel(high,destination>>16)<<16);
        }
    }
    return destination;
}
uint rowRead(uint row,uint x){
    uint value=pixels[row+(x>>1)];
    return (value>>((x&1u)*16u))&65535u;
}
void rowWrite(uint row,uint x,uint value){
    uint at=row+(x>>1),shift=(x&1u)*16u;
    pixels[at]=(pixels[at]&~(65535u<<shift))|((value&65535u)<<shift);
}
void shadeRow(uint row,uint y){
    // One thread owns the entire row when the original ADD_WORD run crosses
    // an aligned RGB565 word boundary. Plane order and carries stay serial.
    for(uint i=0u;i<data[3];++i){
        uint at=12u+i*5u;
        if(y<data[at+1u] || y-data[at+1u]>=data[at+3u])continue;
        uint start=data[at],end=start+data[at+2u];
        for(uint x=start;x<end;++x){
            uint value=samplePlane(i,x,y);
            if((value&0xfe000000u)==0x04000000u && x+1u<end){
                uint high=samplePlane(i,x+1u,y);
                if((high&0xfe000000u)==0x02000000u){
                    uint result=(rowRead(row,x)|(rowRead(row,x+1u)<<16))+((value&65535u)|((high&65535u)<<16));
                    rowWrite(row,x,result);rowWrite(row,x+1u,result>>16);++x;continue;
                }
            }
            if(value!=0u)rowWrite(row,x,applyPixel(value,rowRead(row,x)));
        }
    }
}
void main(){
    uint pairX=gl_GlobalInvocationID.x,y=gl_GlobalInvocationID.y;
    uint stride=data[4],originX=data[5],originY=data[6];
    if((originX&1u)!=0u)return;
    uint pairs=stride==0u?data[2]:data[7];
    if(pairX>=pairs || y>=data[1])return;
    if((data[9]&0x80000000u)!=0u){
        if(pairX==0u)shadeRow(stride==0u?y*data[2]:(originY+y)*stride+(originX>>1),y);
        return;
    }
    uint at=stride==0u?y*data[2]+pairX:(originY+y)*stride+(originX>>1)+pairX;
    uint value=pixels[at],x=pairX*2u-(originX&1u);
    pixels[at]=shadePair(x,y,value);
}
