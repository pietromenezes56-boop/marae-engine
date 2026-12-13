#include <string.h>

#include "user_data.h"

static const char* data = "my user data";
static const char* otherData = "other user data";

void* testReallocateFn(void* ptr, size_t newSize, void* userData) {
  if (strcmp(userData, data) != 0) return NULL;

  if (newSize == 0)
  {
    free(ptr);
    return NULL;
  }

  return realloc(ptr, newSize);
}

static void test(LiodasVM* vm)
{
  LiodasConfiguration configuration;
  liodasInitConfiguration(&configuration);

  // Should default to NULL.
  if (configuration.userData != NULL)
  {
    liodasSetSlotBool(vm, 0, false);
    return;
  }

  configuration.reallocateFn = testReallocateFn;
  configuration.userData = (void*)data;

  LiodasVM* otherVM = liodasNewVM(&configuration);

  // Should be able to get it.
  if (liodasGetUserData(otherVM) != data)
  {
    liodasSetSlotBool(vm, 0, false);
    liodasFreeVM(otherVM);
    return;
  }

  // Should be able to set it.
  liodasSetUserData(otherVM, (void*)otherData);

  if (liodasGetUserData(otherVM) != otherData)
  {
    liodasSetSlotBool(vm, 0, false);
    liodasFreeVM(otherVM);
    return;
  }

  liodasSetSlotBool(vm, 0, true);
  liodasFreeVM(otherVM);
}

LiodasForeignMethodFn userDataBindMethod(const char* signature)
{
  if (strcmp(signature, "static UserData.test") == 0) return test;

  return NULL;
}
