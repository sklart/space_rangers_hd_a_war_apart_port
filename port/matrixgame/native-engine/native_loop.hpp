// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <chrono>
class CForm;
// Original L3GRun, with only platform message/yield/frame/clock boundaries.
int RunOriginalNativeLoop();
namespace srhd_awa::matrixgame::native_loop {
using Clock=std::chrono::steady_clock;
class Backend {
public:
    virtual ~Backend()=default;
    virtual void Pump()=0;
    virtual void Idle()=0;
    virtual void Draw(CForm&)=0;
    virtual Clock::time_point Now(){return Clock::now();}
    virtual void BeginRun() noexcept {}
    virtual void EndRun(bool) noexcept {}
};
class Scope {
public:
    explicit Scope(Backend&);~Scope();
    Scope(const Scope&)=delete;Scope& operator=(const Scope&)=delete;
private:Backend* backend_{};
};
class RunScope {
public:
    RunScope();
    ~RunScope();
    RunScope(const RunScope&)=delete;
    RunScope& operator=(const RunScope&)=delete;
private:
    Backend& backend_;
    int exceptions_;
};
void Pump();void Idle();void DrawCurrentForm();Clock::time_point Now();
}
