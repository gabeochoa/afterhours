# Wire-versioning policy

For games with networked or recorded state. afterhours ships no
transport; the game owns its wire schema. This policy keeps
independently built peers compatible.

## Two versions, two owners

- **Library protocol version** — the transport contract. It moves only
  when the transport itself changes, never for game schema changes.
- **Game wire label** (e.g. `protocol_hash("mygame-v3")`) — the schema
  identity. Bump it for any message-layout, enum-order, or semantic
  change. Never reuse a message type value.

A peer matching neither value gets a `Bye("version mismatch")`. Log and
report the distinct reason — unsupported library protocol,
unsupported game build, malformed message, match full — not one shared
text for all of them.

## Strict by default

Decoders require the exact expected type and an exhausted reader, so
adding a field is a breaking change, not an append. That holds until a
message's decoders and tests stop requiring exhaustion — decide per
message, and until then rebuild all peers together. Enum order is wire
order: keep the value mapping beside the enum and never insert
mid-enum without bumping the label.

## Shared-code hash

Binaries simulating same rules must agree which rules they built. `tools/compat_hash.py` discovers shared sources and bakes their hash into a header:

```make
GENERATED := src/generated/shared_code_hash.h
$(GENERATED): FORCE
	python3 vendor/afterhours/tools/compat_hash.py --root . \
	  --entry src/systems/battle_registry.cpp \
	  --source src/components --ext .json \
	  --ignore-include 'raylib.h' --out $@
FORCE:
client server: $(GENERATED)
```

Entries follow quoted includes through every platform branch, plus companion implementations. Missing includes error until `--ignore-include`; empty sets error. Paths and exact bytes count, order/timestamps do not. Header rewrites only on change; `--list` shows set, `--check` fails stale. Inspect list: transitive coupling can pull UI until `--exclude`.

Carry it beside, not instead of, both versions:

```cpp
#include "generated/shared_code_hash.h"

struct Hello {
  std::uint32_t protocol_version;  // transport
  std::uint32_t game_hash;          // wire label
  std::string code_hash = SHARED_CODE_HASH;  // shared gameplay sources
};

// On receipt, in this order, with a distinct reason each time:
// protocol_version -> "unsupported protocol"
// game_hash        -> "unsupported game build"
// code_hash        -> "gameplay code mismatch, rebuild both sides"
```

Exact equality rejects any in-set edit, comments and line endings included. Keep set to gameplay; older-client support wants wire label plus migration. In saves it identifies rules but has no ordering, so keep explicit save version.
