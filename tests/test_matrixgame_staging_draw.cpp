// Validate real staging extents before an SDK draw, including strip topology.
#ifdef NDEBUG
#error This runtime contract requires active assertions.
#endif
#include "staging_draw.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace srhd_awa::matrixgame;
template<class F> void Refused(F call){bool rejected=false;try{call();}catch(const std::exception&){rejected=true;}assert(rejected);}
int main(){
    buffers::Context context;
    auto* vertex=context.CreateVertex(64,2);
    auto* index=context.CreateIndex(8,buffers::IndexWidth::U16);
    {auto* p=static_cast<float*>(vertex->Map(0,48));for(int i=0;i<12;++i)p[i]=float(i);vertex->Unmap();}
    {auto* p=static_cast<std::uint16_t*>(index->Map(0,8));for(int i=0;i<4;++i)p[i]=i;index->Unmap();}
    context.BindVertex(vertex,0,16);context.BindIndex(index);
    auto validate=[&](auto... args){staging_draw::ValidateIndexed(context,args...,true);};
    auto validate_blocks=[&](auto... args){staging_draw::ValidateIndexed(context,args...,true,true);};
    staging_draw::VertexRange(context.Vertex(),0,3);
    staging_draw::VertexRange(context.Vertex(),3,0);
    Refused([&]{staging_draw::VertexRange(context.Vertex(),0,4);});
    Refused([&]{staging_draw::VertexRange(context.Vertex(),3,2);});
    vertex->Map(0,16);Refused([&]{staging_draw::VertexRange(context.Vertex(),0,1);});vertex->Unmap();
    staging_draw::ValidateIndexed(context,4,0,0,3,0,1);
    validate(4,0,0,3,0,1);
    validate_blocks(4,0,0,3,0,1);
    validate(4,0,0,4,0,1); // Partial declared range, all referenced vertices valid.
    assert(staging_draw::ContiguousIndexedVertices(context.Vertex(),0,0,4).empty());
    Refused([&]{validate(5,0,0,4,0,2);});
    {auto* p=static_cast<std::uint16_t*>(index->Map(0,8));p[0]=1;p[1]=1;p[2]=1;p[3]=3;index->Unmap();}
    staging_draw::ValidateIndexed(context,4,0,0,3,0,1);
    Refused([&]{staging_draw::ValidateIndexed(context,5,0,0,4,0,2);});
    {auto* p=static_cast<std::uint16_t*>(index->Map(0,8));for(int i=0;i<4;++i)p[i]=i;index->Unmap();}
    Refused([&]{staging_draw::ValidateIndexed(context,5,0,0,4,0,2);}); // Fourth vertex is unpublished.
    {auto* p=static_cast<float*>(vertex->Map(48,16));for(int i=0;i<4;++i)p[i]=float(i+12);vertex->Unmap();}
    staging_draw::ValidateIndexed(context,5,0,0,4,0,2);
    validate(5,0,0,4,0,2);
    const auto contiguous=staging_draw::ContiguousIndexedVertices(context.Vertex(),-1,1,4);
    assert(contiguous.size()==64 && contiguous.data()==vertex->Storage().data());
    const auto bytes=staging_draw::ValidatedIndexBytes(index,1,3);
    std::array<std::uint32_t,3> locals{};
    unsigned visited=0;
    staging_draw::VisitIndexedVertices(bytes,2,1,4,true,[&](std::uint32_t local){locals[visited++]=local;});
    assert((locals==std::array<std::uint32_t,3>{0,1,2} && visited==3));
    try{
        // Earlier decoder failure must not hide a later invalid index.
        staging_draw::VisitIndexedVertices(bytes,2,1,2,true,[](std::uint32_t){throw std::invalid_argument("bad vertex");});
        assert(false);
    }catch(const std::out_of_range&){}
    try{
        staging_draw::VisitIndexedVertices(bytes,2,1,4,true,[](std::uint32_t){throw std::invalid_argument("bad vertex");});
        assert(false);
    }catch(const std::invalid_argument&){}
    Refused([&]{validate(4,0,1,3,0,1);}); // Contiguous proof still checks index bounds.
    Refused([&]{validate_blocks(4,0,1,3,0,1);});
    Refused([&]{validate(4,-1,0,4,0,1);});
    staging_draw::VertexRange(context.Vertex(),1,3);
    staging_draw::ValidateIndexed(context,4,0,1,3,1,1);
    Refused([&]{staging_draw::ValidateIndexed(context,4,-1,0,3,0,1);});
    Refused([&]{staging_draw::ValidateIndexed(context,4,0,1,3,0,1);});
    Refused([&]{staging_draw::ValidateIndexed(context,5,0,0,4,0,3);});
    Refused([&]{staging_draw::ValidateIndexed(context,4,0,0,4,0,0xffffffffu);});
    Refused([&]{staging_draw::ValidateIndexed(context,99,0,0,4,0,1);});
    Refused([&]{staging_draw::Vertex({vertex,std::numeric_limits<std::size_t>::max(),16},1);});
    Refused([&]{staging_draw::Vertex({vertex,0,std::numeric_limits<std::size_t>::max()},0x7fffffff);});
    auto* wide=context.CreateIndex(12,buffers::IndexWidth::U32);
    {auto* p=static_cast<std::uint32_t*>(wide->Map(0,12));p[0]=0;p[1]=70000;p[2]=2;wide->Unmap();}
    context.BindIndex(wide);
    Refused([&]{staging_draw::ValidateIndexed(context,4,0,0,3,0,1);}); // No u16 truncation.
    {auto* p=static_cast<std::uint32_t*>(wide->Map(0,12));p[0]=2;p[1]=1;p[2]=0;wide->Unmap();}
    staging_draw::ValidateIndexed(context,4,0,0,3,0,1);
    validate(4,0,0,3,0,1);
    validate_blocks(4,0,0,3,0,1);
    {
        std::array<std::uint32_t,193> source;
        source.fill(0xfffffff0u);
        auto validate_tail=[&](std::uint32_t minimum,std::uint32_t count){
            staging_draw::ValidateDeclaredIndexBlocks<std::uint32_t>(std::as_bytes(std::span{source}),minimum,count);
        };
        validate_tail(0xfffffff0u,16);
        source.back()=0;
        Refused([&]{validate_tail(0xfffffff0u,16);});
        Refused([&]{validate_tail(0xfffffff0u,17);});
    }
    visited=0;
    staging_draw::VisitIndexedVertices(staging_draw::ValidatedIndexBytes(wide,0,3),4,0,3,true,
        [&](std::uint32_t local){locals[visited++]=local;});
    assert((locals==std::array<std::uint32_t,3>{2,1,0} && visited==3));
    {
        std::array<std::uint32_t,2> edge{0xfffffff0u,0xffffffffu};
        const auto bytes=std::as_bytes(std::span{edge});
        visited=0;
        auto capture=[&](std::uint32_t local){locals[visited++]=local;};
        staging_draw::VisitIndexedVertices(bytes,4,0xfffffff0u,16,true,capture);
        assert(visited==2 && locals[0]==0 && locals[1]==15);
        edge[1]=0;
        Refused([&]{staging_draw::VisitIndexedVertices(bytes,4,0xfffffff0u,17,true,[](auto){});});
        Refused([&]{staging_draw::VisitIndexedVertices(bytes,4,0xfffffff0u,0xffffffffu,true,[](auto){});});
        std::array<std::uint16_t,1> narrow{0};
        Refused([&]{staging_draw::VisitIndexedVertices(std::as_bytes(std::span{narrow}),2,1,0xffffffffu,true,[](auto){});});
    }
    wide->Map(0,12);Refused([&]{staging_draw::ValidateIndexed(context,4,0,0,3,0,1);});wide->Unmap();
    assert(staging_draw::ElementCount(2,2)==4 && staging_draw::ElementCount(3,2)==3 && staging_draw::ElementCount(6,2)==4);
    vertex->Release();index->Release();wide->Release();context.ClearBindings();assert(!context.AllocatedBytes());
    std::puts("staging initialized ranges, strips, base/minimum, overflow, u32 and cleanup PASS; GPU NOT RUN");
}
