#ifndef vm_h
#define vm_h

#include "uv.h"
#include "liodas.h"

// Executes the Liodas script at [path] in a new VM.
LiodasInterpretResult runFile(const char* path);

// Executes [source] as a module named [moduleName] in a new VM.
// Used by `liodas -e` for inline scripts.
LiodasInterpretResult runSource(const char* moduleName, const char* source);

// Runs the Liodas interactive REPL.
LiodasInterpretResult runRepl();

// Gets the currently running VM.
LiodasVM* getVM();

// Gets the event loop the VM is using.
uv_loop_t* getLoop();

// Get the exit code the CLI should exit with when done.
int getExitCode();

// Returns the path of the "liodas_modules" directory, or NULL if it has not
// been located. Used by the plugin loader to find `<module>.dll` files that
// live next to their `.liodas` sources.
const char* getModulesDirectory();

// Set the exit code the CLI should exit with when done.
void setExitCode(int exitCode);

// Adds additional callbacks to use when binding foreign members from Liodas.
//
// Used by the API test executable to let it wire up its own foreign functions.
// This must be called before calling [createVM()].
void setTestCallbacks(LiodasBindForeignMethodFn bindMethod,
                      LiodasBindForeignClassFn bindClass,
                      void (*afterLoad)(LiodasVM* vm));

#endif
