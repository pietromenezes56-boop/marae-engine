#include <stdio.h>
#include <string.h>

#include "foreign_class.h"

static int finalized = 0;

static void apiFinalized(LiodasVM* vm)
{
  liodasSetSlotDouble(vm, 0, finalized);
}

static void counterAllocate(LiodasVM* vm)
{
  double* value = (double*)liodasSetSlotNewForeign(vm, 0, 0, sizeof(double));
  *value = 0;
}

static void counterIncrement(LiodasVM* vm)
{
  double* value = (double*)liodasGetSlotForeign(vm, 0);
  double increment = liodasGetSlotDouble(vm, 1);

  *value += increment;
}

static void counterValue(LiodasVM* vm)
{
  double value = *(double*)liodasGetSlotForeign(vm, 0);
  liodasSetSlotDouble(vm, 0, value);
}

static void pointAllocate(LiodasVM* vm)
{
  double* coordinates = (double*)liodasSetSlotNewForeign(vm, 0, 0, sizeof(double[3]));

  // This gets called by both constructors, so sniff the slot count to see
  // which one was invoked.
  if (liodasGetSlotCount(vm) == 1)
  {
    coordinates[0] = 0.0;
    coordinates[1] = 0.0;
    coordinates[2] = 0.0;
  }
  else
  {
    coordinates[0] = liodasGetSlotDouble(vm, 1);
    coordinates[1] = liodasGetSlotDouble(vm, 2);
    coordinates[2] = liodasGetSlotDouble(vm, 3);
  }
}

static void pointTranslate(LiodasVM* vm)
{
  double* coordinates = (double*)liodasGetSlotForeign(vm, 0);
  coordinates[0] += liodasGetSlotDouble(vm, 1);
  coordinates[1] += liodasGetSlotDouble(vm, 2);
  coordinates[2] += liodasGetSlotDouble(vm, 3);
}

static void pointToString(LiodasVM* vm)
{
  double* coordinates = (double*)liodasGetSlotForeign(vm, 0);
  char result[100];
  sprintf(result, "(%g, %g, %g)",
      coordinates[0], coordinates[1], coordinates[2]);
  liodasSetSlotString(vm, 0, result);
}

static void resourceAllocate(LiodasVM* vm)
{
  int* value = (int*)liodasSetSlotNewForeign(vm, 0, 0, sizeof(int));
  *value = 123;
}

static void resourceFinalize(void* data)
{
  // Make sure we get the right data back.
  int* value = (int*)data;
  if (*value != 123) exit(1);

  finalized++;
}

static void badClassAllocate(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 1);
  liodasSetSlotString(vm, 0, "Something went wrong");
  liodasAbortFiber(vm, 0);
}

LiodasForeignMethodFn foreignClassBindMethod(const char* signature)
{
  if (strcmp(signature, "static ForeignClass.finalized") == 0) return apiFinalized;
  if (strcmp(signature, "Counter.increment(_)") == 0) return counterIncrement;
  if (strcmp(signature, "Counter.value") == 0) return counterValue;
  if (strcmp(signature, "Point.translate(_,_,_)") == 0) return pointTranslate;
  if (strcmp(signature, "Point.toString") == 0) return pointToString;

  return NULL;
}

void foreignClassBindClass(
    const char* className, LiodasForeignClassMethods* methods)
{
  if (strcmp(className, "Counter") == 0)
  {
    methods->allocate = counterAllocate;
    return;
  }

  if (strcmp(className, "Point") == 0)
  {
    methods->allocate = pointAllocate;
    return;
  }

  if (strcmp(className, "Resource") == 0)
  {
    methods->allocate = resourceAllocate;
    methods->finalize = resourceFinalize;
    return;
  }

  if (strcmp(className, "BadClass") == 0)
  {
    methods->allocate = badClassAllocate;
    return;
  }
}
