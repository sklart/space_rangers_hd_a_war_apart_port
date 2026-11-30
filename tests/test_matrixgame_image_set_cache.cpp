#include "native_image_set_cache.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <memory>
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
 std::puts("image set 256 masks, identity, alias, expiry and retirement PASS; CPU ONLY");
}
