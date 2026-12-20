// compiled_hello is hello, built two ways.
//
// Including it rather than copying it is the whole point of the example:
// compiled mode changes no source call, so the only honest demo is the
// same file, and a copy would drift into a second hello that proves
// nothing about the first. See the makefile and docs/compiled_mode.md.

#include "../../ui/hello/main.cpp"
