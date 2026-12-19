// Host test only. Use the SDK's real UDS declarations without pulling in
// the ARM-specific inline assembly from libctru's umbrella header.
#pragma once
#include <3ds/types.h>
#include <3ds/result.h>
#include <3ds/services/uds.h>
u64 svcGetSystemTick(void);
