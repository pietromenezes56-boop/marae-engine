#ifndef liodas_debug_h
#define liodas_debug_h

#include "liodas_value.h"
#include "liodas_vm.h"

// Prints the stack trace for the current fiber.
//
// Used when a fiber throws a runtime error which is not caught.
void liodasDebugPrintStackTrace(LiodasVM* vm);

// The "dump" functions are used for debugging Liodas itself. Normal code paths
// will not call them unless one of the various DEBUG_ flags is enabled.

// Prints a representation of [value] to stdout.
void liodasDumpValue(Value value);

// Prints a representation of the bytecode for [fn] at instruction [i].
int liodasDumpInstruction(LiodasVM* vm, ObjFn* fn, int i);

// Prints the disassembled code for [fn] to stdout.
void liodasDumpCode(LiodasVM* vm, ObjFn* fn);

// Prints the contents of the current stack for [fiber] to stdout.
void liodasDumpStack(ObjFiber* fiber);

#endif
