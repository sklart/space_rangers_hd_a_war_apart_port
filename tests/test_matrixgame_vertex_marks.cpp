#include "native_vertex_marks.hpp"
#include <cassert>
#include <cstdio>
using srhd_awa::matrixgame::platform3g::NativeVertexMarks;
int main(){
 for(unsigned count:{1u,63u,64u,65u,255u,256u,257u,511u,512u,513u,1024u,8193u}){
  NativeVertexMarks marks(count);
  assert(!marks.Covers(count));
  for(unsigned i=0;i<count;++i)assert(marks.MarkFirst(i));
  assert(marks.Covers(count));
  for(unsigned i=0;i<count;++i)assert(!marks.MarkFirst(i));
  for(unsigned i=count;i>0;--i)assert(!marks.MarkFirst(i-1));
  assert(marks.VisitUnmarkedPrefix(count,[](auto,auto){assert(false);})==0);
  NativeVertexMarks sparse(count);
  for(unsigned i=0;i<count;++i)if(i%91<23)assert(sparse.MarkFirst(i));
  for(const auto prefix:{count/2,count}){
   std::vector<bool> holes(prefix);
   const auto n=sparse.VisitUnmarkedPrefix(prefix,[&](std::size_t first,std::size_t length){
    assert(length && first+length<=prefix);
    for(auto i=first;i<first+length;++i){assert(!holes[i]);holes[i]=true;}
   });
   unsigned expected=0;
   for(unsigned i=0;i<prefix;++i){assert(holes[i]==(i%91>=23));expected+=holes[i];}
   assert(n==expected);
  }
  NativeVertexMarks unreferenced(count);
  assert(!unreferenced.Covers(count));
  assert(unreferenced.VisitUnmarkedPrefix(count,[&](auto first,auto length){
   assert(first%64==0 && length==std::min<std::size_t>(64,count-first));
  })==count);
 }
 NativeVertexMarks empty(0); // No index is valid for an empty table.
 assert(empty.Covers(0));
 srhd_awa::matrixgame::platform3g::NativeVertexScratch<std::uint64_t> scratch;
 for(unsigned round=0;round<3;++round){
  NativeVertexMarks a(8193,scratch),b(8193,scratch),nested(8193,scratch);
  for(unsigned i=0;i<8193;++i){assert(a.MarkFirst(i));assert(b.MarkFirst(i));assert(nested.MarkFirst(i));}
  for(unsigned i=0;i<8193;++i){assert(!a.MarkFirst(i));assert(!b.MarkFirst(i));assert(!nested.MarkFirst(i));}
 }
 std::puts("vertex mark boundaries, duplicate detection and heap path PASS; CPU ONLY");
}
