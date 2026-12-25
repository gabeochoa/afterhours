#pragma once


#include "../../../src/config.h"

namespace compiled_probe {

int add(int a, int b);

// Defaults on declaration only.
int scale(int value, int factor = 2);

extern int shared_value;

struct Counter {
  Counter();
  ~Counter();

  int bump();

  int value = 0;
};

inline int twice(int value) { return value * 2; }

}

#ifndef AH_COMPILED
#include "probe_impl.h"
#endif
