#include "screens.h"

#include <yyjson/yyjson.h>

namespace game {

int saved_level() {
  yyjson_doc *doc = yyjson_read("{\"level\": 7}", 12, 0);
  if (doc == nullptr)
    return -1;
  const int level =
      static_cast<int>(yyjson_get_int(yyjson_obj_get(yyjson_doc_get_root(doc),
                                                     "level")));
  yyjson_doc_free(doc);
  return level;
}

} // namespace game
