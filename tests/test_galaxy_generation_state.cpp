#include "galaxy_generation_state.hpp"
#include "combat_step_index.hpp"

#include <array>
#include <cassert>
#include <thread>
#include <vector>

namespace state = srhd_awa::platform::galaxy_generation_state;

int main() {
  const std::array<int, 9> event_steps{3, 0, 3, 1, -1, 200, 1, 199, 3};
  using srhd_awa::platform::CombatStepIndex;
  const CombatStepIndex index(200, event_steps.size(), [&](int event) {
    return event_steps[event];
  });
  for (int step = 0; step < 200; ++step) {
    std::vector<int> original, indexed;
    for (std::size_t event = 0; event < event_steps.size(); ++event)
      if (event_steps[event] == step) original.push_back(static_cast<int>(event));
    for (auto event = index.First(step); event != CombatStepIndex::End; event = index.Next(event))
      indexed.push_back(event);
    assert(original == indexed);
  }
  assert(index.First(-1) == CombatStepIndex::End && index.First(200) == CombatStepIndex::End);
  const CombatStepIndex empty(200, 0, [](int) { return 0; });
  assert(empty.First(0) == CombatStepIndex::End);

  state::Reset();
  assert(state::Stage() == 0 && !state::Failed());
  std::thread worker([] {
    state::SetStage(1);
    state::SetStage(6);
    state::Fail(6);
  });
  worker.join();
  assert(state::Stage() == 6 && state::Failed() && state::FailureStage() == 6);
  assert(state::Stage() != 8);  // An error cannot masquerade as completion.
  state::Reset();
  assert(state::Stage() == 0 && !state::Failed());
  std::thread success([] { state::SetStage(8); });
  success.join();
  assert(state::Stage() == 8 && !state::Failed());
}
