#pragma once

// The smallest module that follows docs/compiled_mode.md, so the docs have
// something compiling behind them: config first, plain declarations, the
// impl header at the bottom only in header-only mode.

#include "../../../src/config.h"

namespace compiled_probe {

int add(int a, int b);

// Default arguments live on the declaration, never on the definition.
int scale(int value, int factor = 2);

// A variable is extern here and AH_DEF in the impl header.
extern int shared_value;

struct Counter {
  Counter();
  ~Counter();

  int bump();

  int value = 0;
};

// Trivial and hot, so it stays in the header in both modes.
inline int twice(int value) { return value * 2; }

} // namespace compiled_probe

#ifndef AH_COMPILED
#include "probe_impl.h"
#endif
