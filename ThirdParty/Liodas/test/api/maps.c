#include <string.h>

#include "maps.h"

static void newMap(LiodasVM* vm)
{
  liodasSetSlotNewMap(vm, 0);
}

static void invalidInsert(LiodasVM* vm)
{
  liodasSetSlotNewMap(vm, 0);
  
  liodasEnsureSlots(vm, 3);
  // Foreign Class is in slot 1
  liodasSetSlotString(vm, 2, "England");
  liodasSetMapValue(vm, 0, 1, 2); // expect this to cause errors
}

static void insert(LiodasVM* vm)
{
  liodasSetSlotNewMap(vm, 0);
  
  liodasEnsureSlots(vm, 3);

  // Insert String
  liodasSetSlotString(vm, 1, "England");
  liodasSetSlotString(vm, 2, "London");
  liodasSetMapValue(vm, 0, 1, 2);

  // Insert Double
  liodasSetSlotDouble(vm, 1, 1.0);
  liodasSetSlotDouble(vm, 2, 42.0);
  liodasSetMapValue(vm, 0, 1, 2);

  // Insert Boolean
  liodasSetSlotBool(vm, 1, false);
  liodasSetSlotBool(vm, 2, true);
  liodasSetMapValue(vm, 0, 1, 2);

  // Insert Null
  liodasSetSlotNull(vm, 1);
  liodasSetSlotNull(vm, 2);
  liodasSetMapValue(vm, 0, 1, 2);

  // Insert List
  liodasSetSlotString(vm, 1, "Empty");
  liodasSetSlotNewList(vm, 2);
  liodasSetMapValue(vm, 0, 1, 2);
}

static void removeKey(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 3);

  liodasSetSlotString(vm, 2, "key");
  liodasRemoveMapValue(vm, 1, 2, 0);
}

static void countLiodas(LiodasVM* vm)
{
  int count = liodasGetMapCount(vm, 1);
  liodasSetSlotDouble(vm, 0, count);
}

static void countAPI(LiodasVM* vm)
{
  insert(vm);
  int count = liodasGetMapCount(vm, 0);
  liodasSetSlotDouble(vm, 0, count);
}

static void containsLiodas(LiodasVM* vm)
{
  bool result = liodasGetMapContainsKey(vm, 1, 2);
  liodasSetSlotBool(vm, 0, result);
}


static void containsAPI(LiodasVM* vm)
{
  insert(vm);
  
  liodasEnsureSlots(vm, 1);
  liodasSetSlotString(vm, 1, "England");

  bool result = liodasGetMapContainsKey(vm, 0, 1);
  liodasSetSlotBool(vm, 0, result);
}

static void containsAPIFalse(LiodasVM* vm)
{
  insert(vm);

  liodasEnsureSlots(vm, 1);
  liodasSetSlotString(vm, 1, "DefinitelyNotARealKey");

  bool result = liodasGetMapContainsKey(vm, 0, 1);
  liodasSetSlotBool(vm, 0, result);
}


LiodasForeignMethodFn mapsBindMethod(const char* signature)
{
  if (strcmp(signature, "static Maps.newMap()") == 0) return newMap;
  if (strcmp(signature, "static Maps.insert()") == 0) return insert;
  if (strcmp(signature, "static Maps.remove(_)") == 0) return removeKey;
  if (strcmp(signature, "static Maps.count(_)") == 0) return countLiodas;
  if (strcmp(signature, "static Maps.count()") == 0) return countAPI;
  if (strcmp(signature, "static Maps.contains()") == 0) return containsAPI;
  if (strcmp(signature, "static Maps.containsFalse()") == 0) return containsAPIFalse;
  if (strcmp(signature, "static Maps.contains(_,_)") == 0) return containsLiodas;
  if (strcmp(signature, "static Maps.invalidInsert(_)") == 0) return invalidInsert;

  return NULL;
}

void foreignAllocate(LiodasVM* vm) {
  liodasSetSlotNewForeign(vm, 0, 0, 0);
}

void mapBindClass(
    const char* className, LiodasForeignClassMethods* methods)
{
  if (strcmp(className, "ForeignClass") == 0)
  {
    methods->allocate = foreignAllocate;
    return;
  }
}
