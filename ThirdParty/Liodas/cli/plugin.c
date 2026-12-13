#include "plugin.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Provided by vm.c: the directory containing liodas_modules/.
extern const char* getModulesDirectory(void);

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
  typedef HMODULE PluginHandle;
  #define pluginOpen(path) LoadLibraryA(path)
  #define pluginSym(handle, name) (void*)GetProcAddress(handle, name)
  #define pluginClose(handle) FreeLibrary(handle)
#else
  #include <dlfcn.h>
  typedef void* PluginHandle;
  #define pluginOpen(path) dlopen(path, RTLD_NOW | RTLD_LOCAL)
  #define pluginSym(handle, name) dlsym(handle, name)
  #define pluginClose(handle) dlclose(handle)
#endif

// Maximum number of plugin libraries kept open at once.
#define MAX_PLUGINS 32

typedef struct
{
  char module[64];
  PluginHandle handle;
} PluginEntry;

static PluginEntry plugins[MAX_PLUGINS];
static int numPlugins = 0;

// Returns the already-loaded plugin handle for [module], or NULL.
static PluginHandle findPlugin(const char* module)
{
  for (int i = 0; i < numPlugins; i++)
  {
    if (strcmp(plugins[i].module, module) == 0) return plugins[i].handle;
  }
  return NULL;
}

// Loads `<module>.dll` (or platform equivalent) and caches the handle.
// Returns NULL if the library cannot be found or loaded.
static PluginHandle loadPlugin(const char* module)
{
  PluginHandle existing = findPlugin(module);
  if (existing != NULL) return existing;
  if (numPlugins >= MAX_PLUGINS) return NULL;

  // Try a few candidate names/paths: bare library name (found via the normal
  // search path), then inside the liodas_modules directory next to the module's
  // .liodas source.
  char paths[8][512];
  int numPaths = 0;

  char fileName[128];
#ifdef _WIN32
  snprintf(fileName, sizeof(fileName), "%s.dll", module);
#else
  snprintf(fileName, sizeof(fileName), "%s.so", module);
#endif
  snprintf(paths[numPaths++], 512, "%s", fileName);
  snprintf(paths[numPaths++], 512, "%s.liodas.%s", module,
#ifdef _WIN32
           "dll"
#else
           "so"
#endif
  );
  snprintf(paths[numPaths++], 512, "%s", module);

  const char* modulesDir = getModulesDirectory();
  if (modulesDir != NULL)
  {
    snprintf(paths[numPaths++], 512, "%s/%s", modulesDir, fileName);
    snprintf(paths[numPaths++], 512, "%s/%s/%s", modulesDir, module, fileName);
  }

  PluginHandle handle = NULL;
  for (int i = 0; i < numPaths && handle == NULL; i++)
  {
    handle = pluginOpen(paths[i]);
  }
  if (handle == NULL) return NULL;

  snprintf(plugins[numPlugins].module, sizeof(plugins[numPlugins].module),
           "%s", module);
  plugins[numPlugins].handle = handle;
  numPlugins++;
  return handle;
}

// Appends to [out] a sanitized version of [signature]: every character that
// is not [A-Za-z0-9_] becomes '_'. Returns the number of characters written.
static int sanitizeSignature(char* out, const char* signature, int maxLen)
{
  int n = 0;
  for (const char* p = signature; *p != '\0' && n < maxLen - 1; p++)
  {
    char c = *p;
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_';
    out[n++] = ok ? c : '_';
  }
  out[n] = '\0';
  return n;
}

LiodasForeignMethodFn bindPluginForeignMethod(LiodasVM* vm, const char* module,
    const char* className, bool isStatic, const char* signature)
{
  PluginHandle handle = loadPlugin(module);
  if (handle == NULL) return NULL;

  // Export name: liodasf_<module>_<class>_<i|s>_<sanitized signature>
  char exportName[512];
  char cleanSig[256];
  sanitizeSignature(cleanSig, signature, sizeof(cleanSig));
  snprintf(exportName, sizeof(exportName), "liodasf_%s_%s_%c_%s",
           module, className, isStatic ? 's' : 'i', cleanSig);

  if (getenv("LIODAS_PLUGIN_DEBUG") != NULL)
  {
    fprintf(stderr, "[plugin] bind %s -> %s\n", signature, exportName);
  }

  LiodasForeignMethodFn method =
      (LiodasForeignMethodFn)pluginSym(handle, exportName);
  return method;
}

LiodasForeignClassMethods bindPluginForeignClass(LiodasVM* vm, const char* module,
    const char* className)
{
  LiodasForeignClassMethods methods;
  methods.allocate = NULL;
  methods.finalize = NULL;

  PluginHandle handle = loadPlugin(module);
  if (handle == NULL) return methods;

  char exportName[512];

  snprintf(exportName, sizeof(exportName), "liodasfc_%s_%s", module, className);
  methods.allocate = (LiodasForeignMethodFn)pluginSym(handle, exportName);

  snprintf(exportName, sizeof(exportName), "liodasffd_%s_%s", module, className);
  methods.finalize = (LiodasFinalizerFn)pluginSym(handle, exportName);

  return methods;
}
