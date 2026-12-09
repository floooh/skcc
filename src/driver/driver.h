// LLM maintained
// driver: runs the compiler pipeline (_skcc_job_t in skcc.h) for parsed
// command line options, and writes the output files.
#pragma once
#include "driver/cli.h"
#include <stdio.h>

// diagnostics go to stderr, dumps to stdout; returns an exit code
int driver_run(const options_t* opts);
// write all messages to fp, one per line
void driver_print_diags(const _skcc_diag_t* d, FILE* fp);
