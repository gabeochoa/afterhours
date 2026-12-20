// Reading a whole file, replacing one atomically, and the virtual-file
// callbacks. Core, because the UI's theme loading and the files plugin
// both call it and neither should have to build the other.

#include "../plugins/file_io_impl.h"
