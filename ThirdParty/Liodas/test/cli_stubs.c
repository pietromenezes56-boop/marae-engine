// Minimal stand-ins for the helpers the built-in modules expect from the
// CLI (cli/vm.c), so that liodas_test can link them without pulling in the
// whole CLI. The test runner publishes its VM through [liodasTestVM].

#include <stdlib.h>

#include "uv.h"
#include "liodas.h"

LiodasVM* liodasTestVM = NULL;

static uv_loop_t* loop = NULL;
static int exitCode = 0;

LiodasVM* getVM(void)
{
  return liodasTestVM;
}

uv_loop_t* getLoop(void)
{
  if (loop == NULL)
  {
    loop = (uv_loop_t*)malloc(sizeof(uv_loop_t));
    uv_loop_init(loop);
  }
  return loop;
}

int getExitCode(void)
{
  return exitCode;
}

void setExitCode(int code)
{
  exitCode = code;
}
