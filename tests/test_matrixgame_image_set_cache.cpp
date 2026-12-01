#include "native_image_set_cache.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>
using srhd_awa::matrixgame::platform3g::NativeImageSetCache;
struct Image{int value;};
int main(){
 using Cache=NativeImageSetCache<Image,8>;Cache cache;Cache::Images images{};std::uint64_t address{};
 std::array<std::shared_ptr<Image>,8> pool;for(unsigned i=0;i<8;++i)pool[i]=std::make_shared<Image>(Image{int(i)});
 assert(!cache.Find(images,address));cache.Publish(images,0x1000);assert(cache.Find(images,address) && address==0x1000);
 for(unsigned mask=0;mask<256;++mask){
  for(unsigned i=0;i<8;++i)images[i]=mask&(1u<<i)?pool[i]:nullptr;
  cache.Publish(images,0x2000+mask);assert(cache.Find(images,address) && address==0x2000+mask);
  for(unsigned i=0;i<8;++i){auto changed=images;changed[i]=changed[i]?nullptr:pool[i];assert(!cache.Find(changed,address));}
 }
 struct Pair{Image a{1},b{2};};auto pair=std::make_shared<Pair>();
 auto a=std::shared_ptr<Image>(pair,&pair->a),b=std::shared_ptr<Image>(pair,&pair->b);
 images={};images[0]=a;cache.Publish(images,0x3000);images[0]=b;assert(!cache.Find(images,address));
 images[0]=a;assert(cache.Find(images,address));std::weak_ptr<Image> weak=a;
 images={};a.reset();b.reset();pair.reset();assert(weak.expired() && !cache.Find(images,address));
 cache.Invalidate();assert(!cache.Find(images,address));cache.Publish(images,0x4000);assert(cache.Find(images,address) && address==0x4000);
 // The batch, rather than the cache slots or individual draws, owns each
 // uploaded descriptor set until completion.
 cache.Invalidate();
 std::vector<Cache::Images> batch;
 std::weak_ptr<Image> first_owner;
 for(unsigned i=0;i<5;++i){
  images[0]=std::make_shared<Image>(Image{int(i)});
  if(i==0)first_owner=images[0];
  batch.push_back(std::move(images));
  cache.Publish(batch.back(),0x5000+i,true);
 }
 assert(!cache.Find(batch[0],address,true));
 assert(cache.Find(batch[1],address,true) && address==0x5001);
 assert(!cache.Find(batch[1],address,false));
 images[0]=std::shared_ptr<Image>(batch[1][0].get(),[](Image*){});
 assert(!cache.Find(images,address,true));
 images={};
 assert(cache.Find(batch[4],address,true) && address==0x5004);
 cache.Invalidate();
 assert(!cache.Find(batch[4],address,true) && !first_owner.expired());
 batch.clear();
 assert(first_owner.expired());
 // Find an older set displaced from the four recent slots. Several
 // candidate identities keep the test independent of allocator addresses.
 for(unsigned i=0;i<32;++i){
  Cache::Images set{};
  set[0]=std::make_shared<Image>(Image{int(i)});
  batch.push_back(set);
  cache.Publish(set,0x6000+i,true,true);
 }
 unsigned extended_hits=0;
 for(unsigned i=0;i<28;++i){
  assert(!cache.Find(batch[i],address,true));
  if(cache.Find(batch[i],address,true,true)){
   assert(address==0x6000+i);
   auto alias=batch[i];
   alias[0]=std::shared_ptr<Image>(batch[i][0].get(),[](Image*){});
   assert(!cache.Find(alias,address,true,true));
   ++extended_hits;
  }
 }
 assert(extended_hits>0);
 assert(!cache.FindEmpty());
 cache.PublishEmpty(0x7000,1);
 assert(!cache.FindEmpty() && cache.FindEmpty(1)==0x7000);
 cache.Publish(batch[0],0x7100,true,true,1);
 assert(cache.Find(batch[0],address,true,true,1) && address==0x7100);
 if(cache.Find(batch[0],address,true,true))assert(address!=0x7100);
 cache.PublishEmpty(0x7000);
 assert(cache.FindEmpty()==0x7000);
 for(unsigned i=0;i<32;++i)cache.Publish(batch[i],0x8000+i,true,true);
 assert(cache.FindEmpty()==0x7000);
 cache.Invalidate();
 assert(!cache.FindEmpty());
 for(const auto& set:batch)assert(!cache.Find(set,address,true,true));
 std::puts("image set 256 masks, identity, alias, expiry and retirement PASS; CPU ONLY");
}
