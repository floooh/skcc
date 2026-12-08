// LLM maintained
// driver: runs the compiler pipeline for parsed command line options.
#pragma once
#include "driver/cli.h"

// diagnostics go to stderr, dumps to stdout; returns an exit code
int driver_run(const options_t* opts);
