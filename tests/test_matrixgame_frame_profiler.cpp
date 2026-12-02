#include "../port/matrixgame/native-engine/native_frame_profiler.hpp"
#include "../port/matrixgame/native-engine/native_frame_report_window.hpp"
#include "../port/matrixgame/native-engine/native_profile.hpp"
#include "../port/matrixgame/native-engine/frame_intervals.hpp"
#include <cassert>
#include <stdexcept>
namespace fp=srhd_awa::matrixgame::frame_profiler;
using srhd_awa::matrixgame::FrameReportWindow;
int main(){
 srhd_awa::matrixgame::FrameIntervals intervals;
 assert(!intervals.Read().percentiles_valid);
 for (auto sample : {100001, 100000, 50001, 50000, 33334, 33333, 16667})
  intervals.Add(sample);
 const auto gaps = intervals.Read();
 assert(gaps.count == 7 && gaps.maximum_us == 100001 && gaps.percentiles_valid);
 assert(gaps.p50_us == 50000 && gaps.p95_us == 100001 && gaps.p99_us == 100001);
 assert(gaps.over_33ms == 5 && gaps.over_50ms == 3 && gaps.over_100ms == 1);
 for (int i = 0; i < 1024; ++i) intervals.Add(16667);
 assert(!intervals.Read().percentiles_valid && intervals.Read().maximum_us == 100001);
 intervals.Reset();
 assert(intervals.Read().count == 0 && intervals.Read().maximum_us == 0);

 using namespace std::chrono_literals;
 const auto start=srhd_awa::matrixgame::profile_clock::Timestamp{};
 using Status=FrameReportWindow::Status;
 FrameReportWindow window;
 fp::Reset();
 assert(window.ObserveFrame(start).status==Status::Started);
 for(int i=0;i<1000;++i){fp::Scope parent(fp::Component::Draw);fp::Scope child(fp::Component::DrawWater);}
 assert(fp::entries[unsigned(fp::Component::Draw)].calls==1000);
 assert(fp::entries[unsigned(fp::Component::DrawWater)].calls==1000);
 assert(window.ObserveFrame(start+4999ms).status==Status::Collecting);
 assert(fp::entries[unsigned(fp::Component::Draw)].calls==1000);
 try{fp::Scope scope(fp::Component::DrawObjects);throw std::runtime_error("test");}catch(const std::runtime_error&){}
 assert(fp::entries[unsigned(fp::Component::DrawObjects)].calls==1);
 const auto sample=window.ObserveFrame(start+5s);
 assert(sample.status==Status::Complete && sample.milliseconds==5000 && sample.frames==2);
 fp::Report(sample.milliseconds);
 for(const auto& entry:fp::entries)assert(entry.calls==0);
 {fp::Scope previous_battle(fp::Component::Draw);}
 window.Reset();
 fp::Reset();
 const auto next_battle=start+1min;
 {fp::Scope first_draw(fp::Component::Draw);}
 assert(window.ObserveFrame(next_battle).status==Status::Started);
 fp::Reset();
 for(const auto& entry:fp::entries)assert(entry.calls==0);
 {fp::Scope next_draw(fp::Component::Draw);}
 assert(window.ObserveFrame(next_battle+4s).status==Status::Collecting);
 assert(fp::entries[unsigned(fp::Component::Draw)].calls==1);
 const auto second=window.ObserveFrame(next_battle+5200ms);
 assert(second.status==Status::Complete && second.milliseconds==5200 && second.frames==2);
 fp::Report(second.milliseconds);
 assert(fp::entries[unsigned(fp::Component::Draw)].calls==0);
 const auto rolled=window.ObserveFrame(next_battle+10200ms);
 assert(rolled.status==Status::Complete && rolled.milliseconds==5000 && rolled.frames==1);

 namespace platform=srhd_awa::matrixgame::platform3g;
 platform::ProfileTotals total, detail;
 {
  platform::ProfileScope scope(total, &detail);
  const auto duration=scope.Stop();
  assert(scope.Stop()==duration && total.us==duration && detail.maximum_us==duration);
 }
 assert(total.calls==1 && detail.calls==1);
}
