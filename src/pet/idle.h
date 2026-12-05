#pragma once

#include <stdint.h>

// Breath frame, or the matching blink frame. Sleep holds the rest pose.
int idleFrame(uint32_t nowMs, bool asleep);
