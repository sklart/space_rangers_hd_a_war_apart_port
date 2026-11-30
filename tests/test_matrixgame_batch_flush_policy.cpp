#include "native_batch_wait_profile.hpp"
#include <cassert>
#include <cstdio>
using namespace srhd_awa::matrixgame::platform3g;
int main(){
 for(unsigned i=0;i<unsigned(BatchWaitCause::Count);++i){
  auto cause=static_cast<BatchWaitCause>(i);
  assert(!UseSdkFlushForDrawLimit(false,cause));
  assert(UseSdkFlushForDrawLimit(true,cause)==(i>=1 && i<=3));
 }
 std::puts("draw/upload SDK flush policy and non-draw exclusions PASS; CPU ONLY");
}
