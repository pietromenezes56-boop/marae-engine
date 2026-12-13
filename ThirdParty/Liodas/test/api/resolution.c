#include <stdio.h>
#include <string.h>

#include "resolution.h"

static void writeFn(LiodasVM* vm, const char* text)
{
  printf("%s", text);
}

static void reportError(LiodasVM* vm, LiodasErrorType type,
                        const char* module, int line, const char* message)
{
  if (type == LIODAS_ERROR_RUNTIME) printf("%s\n", message);
}

static void loadModuleComplete(LiodasVM* vm, const char* module, LiodasLoadModuleResult result)
{
  free((void*)result.source);
}

static LiodasLoadModuleResult loadModule(LiodasVM* vm, const char* module)
{
  printf("loading %s\n", module);

  const char* source;
  if (strcmp(module, "main/baz/bang") == 0)
  {
    source = "import \"foo|bar\"";
  }
  else
  {
    source = "System.print(\"ok\")";
  }
   
  char* string = (char*)malloc(strlen(source) + 1);
  strcpy(string, source);

  LiodasLoadModuleResult result = {0};
    result.onComplete = loadModuleComplete;
    result.source = string;
  return result;
}

static void runTestVM(LiodasVM* vm, LiodasConfiguration* configuration,
                      const char* source)
{
  configuration->writeFn = writeFn;
  configuration->errorFn = reportError;
  configuration->loadModuleFn = loadModule;

  LiodasVM* otherVM = liodasNewVM(configuration);

  // We should be able to execute code.
  LiodasInterpretResult result = liodasInterpret(otherVM, "main", source);
  if (result != LIODAS_RESULT_SUCCESS)
  {
    liodasSetSlotString(vm, 0, "error");
  }
  else
  {
    liodasSetSlotString(vm, 0, "success");
  }

  liodasFreeVM(otherVM);
}

static void noResolver(LiodasVM* vm)
{
  LiodasConfiguration configuration;
  liodasInitConfiguration(&configuration);

  // Should default to no resolution function.
  if (configuration.resolveModuleFn != NULL)
  {
    liodasSetSlotString(vm, 0, "Did not have null resolve function.");
    return;
  }

  runTestVM(vm, &configuration, "import \"foo/bar\"");
}

static const char* resolveToNull(LiodasVM* vm, const char* importer,
                                 const char* name)
{
  return NULL;
}

static void returnsNull(LiodasVM* vm)
{
  LiodasConfiguration configuration;
  liodasInitConfiguration(&configuration);

  configuration.resolveModuleFn = resolveToNull;
  runTestVM(vm, &configuration, "import \"foo/bar\"");
}

static const char* resolveChange(LiodasVM* vm, const char* importer,
                                 const char* name)
{
  // Concatenate importer and name.
  size_t length = strlen(importer) + 1 + strlen(name) + 1;
  char* result = (char*)malloc(length);
  strcpy(result, importer);
  strcat(result, "/");
  strcat(result, name);

  // Replace "|" with "/".
  for (size_t i = 0; i < length; i++)
  {
    if (result[i] == '|') result[i] = '/';
  }

  return result;
}

static void changesString(LiodasVM* vm)
{
  LiodasConfiguration configuration;
  liodasInitConfiguration(&configuration);

  configuration.resolveModuleFn = resolveChange;
  runTestVM(vm, &configuration, "import \"foo|bar\"");
}

static void shared(LiodasVM* vm)
{
  LiodasConfiguration configuration;
  liodasInitConfiguration(&configuration);

  configuration.resolveModuleFn = resolveChange;
  runTestVM(vm, &configuration, "import \"foo|bar\"\nimport \"foo/bar\"");
}

static void importer(LiodasVM* vm)
{
  LiodasConfiguration configuration;
  liodasInitConfiguration(&configuration);

  configuration.resolveModuleFn = resolveChange;
  runTestVM(vm, &configuration, "import \"baz|bang\"");
}

LiodasForeignMethodFn resolutionBindMethod(const char* signature)
{
  if (strcmp(signature, "static Resolution.noResolver()") == 0) return noResolver;
  if (strcmp(signature, "static Resolution.returnsNull()") == 0) return returnsNull;
  if (strcmp(signature, "static Resolution.changesString()") == 0) return changesString;
  if (strcmp(signature, "static Resolution.shared()") == 0) return shared;
  if (strcmp(signature, "static Resolution.importer()") == 0) return importer;

  return NULL;
}

void resolutionBindClass(const char* className, LiodasForeignClassMethods* methods)
{
//  methods->allocate = foreignClassAllocate;
}
