// Sokol variant of shader_fallback_test: same collector and e2e assertion,
// sokol expectations (no fallback program, rejected sources still recorded).
// Note: the multi-TU sokol rule's .d covers only sokol_impl.cc, so touch
// this file after editing shader_fallback_test.cpp to force a rebuild.
#include "shader_fallback_test.cpp"
