// CPU image decoding, encoding, pixel operations and texture bridges.
// Backend rather than core: the bridges and text-into-image call the
// drawing helpers, so this unit is only as portable as the backend a
// game already chose.

#include "../image_impl.h"
