/*
 * Which optional modes the installed ERV has (installer setting, NVS).
 * The ERV protocol does not report it, so 기기 설정 > 기능 설정 sets it.
 * A missing mode is shown dim and cannot be picked anywhere; 자동 then
 * ventilates (전열) instead of cleaning. Default: both present.
 */
#pragma once

#include "RcDto.h"

namespace rc_caps {

void load();  // once at boot, after NVS init
bool bypass();
bool clean();
void set(bool bypass, bool clean);

// The UI mode can run on this unit (바이패스 + its 양압 / 음압 need bypass).
bool modeAllowed(RC::UiMode m);

}  // namespace rc_caps
