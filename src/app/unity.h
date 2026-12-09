// LLM maintained
// unity: the skcc.h implementation and all files of the command line tool
// in one translation unit. The tool uses the private parts of skcc.h (static
// functions), so its .c files are included here, not compiled on their own.
// Include this file once, before any other include (src/app/main.c, tests/main.c),
// and driver/bytecode.c at the end of the translation unit: it includes
// windows.h on Windows, whose macros must not reach the other files.
#pragma once
#if defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L     // popen (driver/bytecode.c)
#endif
#define SKCC_IMPL
// all backends
#define SKCC_ENABLE_GLSL
#define SKCC_ENABLE_HLSL
#define SKCC_ENABLE_MSL
#define SKCC_ENABLE_WGSL
#define SKCC_ENABLE_SPIRV_VK
#include "skcc.h"
#include "driver/fs.c"
#include "driver/cli.c"
#include "out/out.c"
#include "out/common.c"
#include "out/clang.c"
#include "out/zig.c"
#include "out/bare.c"
#include "out/yaml.c"
#include "driver/driver.c"
