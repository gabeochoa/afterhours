// The ECS non-template half, in dependency order: the id free list and
// Entity, the collection, the helper's two walks, then demangling and the
// system manager. One unit rather than four, because they are one module
// and core is never optional: splitting them would parse the same headers
// four times to give the archive a granularity no game can use, and the
// manager would stop seeing the collection bodies it calls every frame.
// The impl headers are still one per public header, so a header-only
// consumer pays only for what it included.

#include "../core/entity_impl.h"
#include "../core/entity_collection_impl.h"
#include "../core/entity_helper_impl.h"
#include "../core/system_impl.h"
