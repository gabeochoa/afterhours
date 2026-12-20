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

The wire label says the schemas match. When two binaries simulate the
same rules — a client and its battle server, peers in lockstep, a pool
verifying a submitted team by re-simulating it — they also have to
agree on which rules they built, and a hand-bumped string only says so
when somebody remembers. `tools/compat_hash.py` discovers the shared
source set and bakes a hash of it into a generated header:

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

Entries pull in their quoted includes transitively, including every
platform branch, and a header's implementation file comes with it,
since a header-only walk misses exactly the file where an ability's
numbers live. A quoted include that can't be found is an error until
`--ignore-include` declares it external, and discovering nothing is an
error too. Paths and exact bytes are hashed, so a rename or a comment
moves the hash, while file order and timestamps don't. The header is
rewritten only on a change, which is why running the tool on every
build costs no recompiles; `--list` shows the set it found, and
`--check` fails on a stale header. Read that list once before trusting
it: transitive includes follow the game's real coupling, so a battle
registry that reaches a tooltip header will hash the tooltip until
`--exclude` says otherwise.

Carry it as its own handshake field, beside the two versions above
rather than instead of them:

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

Exact equality is deliberately blunt. Any edit inside the source set
rejects an older peer, comments included, so keep the set to gameplay
and leave menus, art, and platform code out of it. A game that has to
accept last week's client wants the wire label and a migration
instead, not a looser hash. The same caution applies to saves: storing
`code_hash` in a save header tells you which code wrote it and can
refuse a save from different rules, but it carries no ordering and
can't say how to migrate, so it sits beside an explicit save version
rather than replacing one. Checkout line endings are bytes like any
others, so peers built from CRLF and LF trees won't match.
