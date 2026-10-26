#pragma once

// Minimal stand-in for the defines.h that ESPHome generates per build, used only by the host glue check.
// The copy in ESPHome's source tree turns on every feature for static analysis, which pulls in libraries
// (ArduinoJson, ...) a plain host compile does not have.

#include "esphome/core/macros.h"

#define USE_HOST
#define ESPHOME_THREAD_MULTI_ATOMICS
