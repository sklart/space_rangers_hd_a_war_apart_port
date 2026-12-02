// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "controller_profiles.hpp"
#include "types/EC_BlockPar.hpp"

namespace srhd_awa::platform::rangers_robot_input_settings {
inline constexpr std::u16string_view TurnSensitivityKey = u"RobotTurnSensitivity";
inline constexpr std::u16string_view AimSensitivityKey = u"RobotAimSensitivity";

inline int Load(EC_BlockPar::TBlockParEC* config) {
  auto percent = controller_profiles::DefaultRobotTurnSensitivity;
  if (config && config->CountParams(pas::WideString(TurnSensitivityKey)))
    percent = controller_profiles::ParseRobotTurnSensitivity(pas::view(config->GetParam(TurnSensitivityKey)));
  controller_profiles::SetRobotTurnSensitivity(percent);
  auto aim = controller_profiles::DefaultRobotAimSensitivity;
  if (config && config->CountParams(pas::WideString(AimSensitivityKey)))
    aim = controller_profiles::ParseRobotAimSensitivity(pas::view(config->GetParam(AimSensitivityKey)));
  controller_profiles::SetRobotAimSensitivity(aim);
  return percent;
}

inline void Save(EC_BlockPar::TBlockParEC& config, int percent) {
  percent = controller_profiles::ClampRobotTurnSensitivity(percent);
  config.SetOrAddParam(pas::WideString(TurnSensitivityKey), pas::wide_int_to_str(percent));
  controller_profiles::SetRobotTurnSensitivity(percent);
}

inline void SaveAim(EC_BlockPar::TBlockParEC& config, int percent) {
  percent = controller_profiles::ClampRobotAimSensitivity(percent);
  config.SetOrAddParam(pas::WideString(AimSensitivityKey), pas::wide_int_to_str(percent));
  controller_profiles::SetRobotAimSensitivity(percent);
}
}
