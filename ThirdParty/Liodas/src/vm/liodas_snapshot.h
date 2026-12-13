#ifndef liodas_snapshot_h
#define liodas_snapshot_h

#include "liodas_vm.h"
#include "liodas_value.h"

// Precompiled core module snapshot support.
//
// On first boot the core library (liodas_core.liodas) is compiled and
// interpreted normally; the resulting object graph is then serialized to a
// cache file. Subsequent VM creations deserialize the graph directly,
// skipping parsing, compiling, and interpreting the core source entirely.
// Primitive methods are not serialized: they are re-bound by name after
// loading, and METHOD_NONE slots left by the process are refilled from
// superclasses (liodasSnapshotFixup).
//
// The cache is keyed by a fingerprint of the core source, relevant struct
// sizes, and the build timestamp, so stale caches are ignored automatically.
// Set the environment variable LIODAS_SNAPSHOT=0 to disable, or point it at
// an explicit file path.

// Attempts to load the core module from the snapshot cache.
// On success, stores the module in vm->modules under the null key, restores
// vm->methodNames, and returns true with [outModule] set.
// Returns false if no usable snapshot exists (caller falls back to the
// normal compile+interpret path).
bool liodasSnapshotLoad(LiodasVM* vm, ObjModule** outModule);

// Serializes the core module graph to the cache file. Best-effort: any
// failure simply means no cache is written.
void liodasSnapshotSave(LiodasVM* vm, ObjModule* coreModule);

// After a snapshot load and primitive re-binding, fills METHOD_NONE slots
// in every class's method table with the corresponding method inherited
// from its superclass. Required because primitive methods were stripped
// during serialization.
void liodasSnapshotFixup(LiodasVM* vm, ObjModule* coreModule);

// Returns the embedded core module source (used for the fingerprint).
const char* liodasCoreModuleSource(void);

// Computes the fingerprint identifying a compatible snapshot: hash of the
// core source, object struct sizes, and build timestamp.
uint64_t liodasSnapshotFingerprint(void);

#endif
