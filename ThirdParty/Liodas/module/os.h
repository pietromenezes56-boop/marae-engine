#ifndef process_h
#define process_h

#include "liodas.h"

#define LIODAS_PATH_MAX 4096

// Stores the command line arguments passed to the CLI.
void osSetArguments(int argc, const char* argv[]);

#endif
