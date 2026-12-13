#pragma once
#ifndef LIODAS_API_TESTS_H
#define LIODAS_API_TESTS_H

#include <stdio.h>
#include <string.h>

#include "liodas.h"

#include "benchmark.h"
#include "call.h"
#include "call_calls_foreign.h"
#include "call_liodas_call_root.h"
#include "error.h"
#include "get_variable.h"
#include "foreign_class.h"
#include "handle.h"
#include "lists.h"
#include "maps.h"
#include "new_vm.h"
#include "reset_stack_after_call_abort.h"
#include "reset_stack_after_foreign_construct.h"
#include "resolution.h"
#include "slots.h"
#include "user_data.h"

int APITest_Run(LiodasVM* vm, const char* inTestName);

LiodasForeignMethodFn APITest_bindForeignMethod(
    LiodasVM* vm, const char* module, const char* className,
    bool isStatic, const char* signature);

LiodasForeignClassMethods APITest_bindForeignClass(
    LiodasVM* vm, const char* module, const char* className);


#endif //LIODAS_API_TESTS_H