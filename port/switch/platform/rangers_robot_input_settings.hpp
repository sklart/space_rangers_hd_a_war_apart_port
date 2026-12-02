// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "controller_profiles.hpp"
#include "types/EC_BlockPar.hpp"

namespace srhd_awa::platform::rangers_robot_input_settings {
inline constexpr std::u16string_view TurnSensitivityKey = u"RobotTurnSensitivity";

inline int Load(EC_BlockPar::TBlockParEC* config) {
  auto percent = controller_profiles::DefaultRobotTurnSensitivity;
  if (config && config->CountParams(pas::WideString(TurnSensitivityKey)))
    percent = controller_profiles::ParseRobotTurnSensitivity(pas::view(config->GetParam(TurnSensitivityKey)));
  controller_profiles::SetRobotTurnSensitivity(percent);
  return percent;
}

inline void Save(EC_BlockPar::TBlockParEC& config, int percent) {
  percent = controller_profiles::ClampRobotTurnSensitivity(percent);
  config.SetOrAddParam(pas::WideString(TurnSensitivityKey), pas::wide_int_to_str(percent));
  controller_profiles::SetRobotTurnSensitivity(percent);
}
}
