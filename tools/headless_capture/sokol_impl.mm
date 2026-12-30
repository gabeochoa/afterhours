// Sokol for the headless harness. It never opens a window, but afterhours'
// Metal backend names the sapp_ and sglue_ symbols, so it links them anyway.
#include <afterhours/src/backends/sokol/impl.h>
