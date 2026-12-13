#include <stdio.h>
#include <string.h>

#include "slots.h"

static void noSet(LiodasVM* vm)
{
  // Do nothing.
}

static void getSlots(LiodasVM* vm)
{
  bool result = true;
  if (liodasGetSlotBool(vm, 1) != true) result = false;

  int length;
  const char* bytes = liodasGetSlotBytes(vm, 2, &length);
  if (length != 5) result = false;
  if (memcmp(bytes, "by\0te", length) != 0) result = false;

  if (liodasGetSlotDouble(vm, 3) != 1.5) result = false;
  if (strcmp(liodasGetSlotString(vm, 4), "str") != 0) result = false;

  LiodasHandle* handle = liodasGetSlotHandle(vm, 5);

  if (result)
  {
    // Otherwise, return the value so we can tell if we captured it correctly.
    liodasSetSlotHandle(vm, 0, handle);
  }
  else
  {
    // If anything failed, return false.
    liodasSetSlotBool(vm, 0, false);
  }

  liodasReleaseHandle(vm, handle);
}

static void setSlots(LiodasVM* vm)
{
  LiodasHandle* handle = liodasGetSlotHandle(vm, 1);

  liodasSetSlotBool(vm, 1, true);
  liodasSetSlotBytes(vm, 2, "by\0te", 5);
  liodasSetSlotDouble(vm, 3, 1.5);
  liodasSetSlotString(vm, 4, "str");
  liodasSetSlotNull(vm, 5);

  // Read the slots back to make sure they were set correctly.

  bool result = true;
  if (liodasGetSlotBool(vm, 1) != true) result = false;

  int length;
  const char* bytes = liodasGetSlotBytes(vm, 2, &length);
  if (length != 5) result = false;
  if (memcmp(bytes, "by\0te", length) != 0) result = false;

  if (liodasGetSlotDouble(vm, 3) != 1.5) result = false;
  if (strcmp(liodasGetSlotString(vm, 4), "str") != 0) result = false;

  if (liodasGetSlotType(vm, 5) != LIODAS_TYPE_NULL) result = false;

  if (result)
  {
    // Move the value into the return position.
    liodasSetSlotHandle(vm, 0, handle);
  }
  else
  {
    // If anything failed, return false.
    liodasSetSlotBool(vm, 0, false);
  }

  liodasReleaseHandle(vm, handle);
}

static void slotTypes(LiodasVM* vm)
{
  bool result =
      liodasGetSlotType(vm, 1) == LIODAS_TYPE_BOOL &&
      liodasGetSlotType(vm, 2) == LIODAS_TYPE_FOREIGN &&
      liodasGetSlotType(vm, 3) == LIODAS_TYPE_LIST &&
      liodasGetSlotType(vm, 4) == LIODAS_TYPE_MAP &&
      liodasGetSlotType(vm, 5) == LIODAS_TYPE_NULL &&
      liodasGetSlotType(vm, 6) == LIODAS_TYPE_NUM &&
      liodasGetSlotType(vm, 7) == LIODAS_TYPE_STRING &&
      liodasGetSlotType(vm, 8) == LIODAS_TYPE_UNKNOWN;

  liodasSetSlotBool(vm, 0, result);
}

static void ensure(LiodasVM* vm)
{
  int before = liodasGetSlotCount(vm);

  liodasEnsureSlots(vm, 20);

  int after = liodasGetSlotCount(vm);

  // Use the slots to make sure they're available.
  for (int i = 0; i < 20; i++)
  {
    liodasSetSlotDouble(vm, i, i);
  }

  int sum = 0;

  for (int i = 0; i < 20; i++)
  {
    sum += (int)liodasGetSlotDouble(vm, i);
  }

  char result[100];
  sprintf(result, "%d -> %d (%d)", before, after, sum);
  liodasSetSlotString(vm, 0, result);
}

static void ensureOutsideForeign(LiodasVM* vm)
{
  // To test the behavior outside of a foreign method (which we're currently
  // in), create a new separate VM.
  LiodasConfiguration config;
  liodasInitConfiguration(&config);
  LiodasVM* otherVM = liodasNewVM(&config);

  int before = liodasGetSlotCount(otherVM);

  liodasEnsureSlots(otherVM, 20);

  int after = liodasGetSlotCount(otherVM);

  // Use the slots to make sure they're available.
  for (int i = 0; i < 20; i++)
  {
    liodasSetSlotDouble(otherVM, i, i);
  }

  int sum = 0;

  for (int i = 0; i < 20; i++)
  {
    sum += (int)liodasGetSlotDouble(otherVM, i);
  }

  liodasFreeVM(otherVM);

  char result[100];
  sprintf(result, "%d -> %d (%d)", before, after, sum);
  liodasSetSlotString(vm, 0, result);
}

static void foreignClassAllocate(LiodasVM* vm)
{
  liodasSetSlotNewForeign(vm, 0, 0, 4);
}

static void getListCount(LiodasVM* vm)
{
  liodasSetSlotDouble(vm, 0, liodasGetListCount(vm, 1));
}

static void getListElement(LiodasVM* vm)
{
  int index = (int)liodasGetSlotDouble(vm, 2);
  liodasGetListElement(vm, 1, index, 0);
}

static void getMapValue(LiodasVM* vm)
{
  liodasGetMapValue(vm, 1, 2, 0);
}

LiodasForeignMethodFn slotsBindMethod(const char* signature)
{
  if (strcmp(signature, "static Slots.noSet") == 0) return noSet;
  if (strcmp(signature, "static Slots.getSlots(_,_,_,_,_)") == 0) return getSlots;
  if (strcmp(signature, "static Slots.setSlots(_,_,_,_,_)") == 0) return setSlots;
  if (strcmp(signature, "static Slots.slotTypes(_,_,_,_,_,_,_,_)") == 0) return slotTypes;
  if (strcmp(signature, "static Slots.ensure()") == 0) return ensure;
  if (strcmp(signature, "static Slots.ensureOutsideForeign()") == 0) return ensureOutsideForeign;
  if (strcmp(signature, "static Slots.getListCount(_)") == 0) return getListCount;
  if (strcmp(signature, "static Slots.getListElement(_,_)") == 0) return getListElement;
  if (strcmp(signature, "static Slots.getMapValue(_,_)") == 0) return getMapValue;

  return NULL;
}

void slotsBindClass(const char* className, LiodasForeignClassMethods* methods)
{
  methods->allocate = foreignClassAllocate;
}
