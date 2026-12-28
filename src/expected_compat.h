#pragma once

// ah_std::expected is std::expected where the library has it, tl's otherwise.

#if __has_include(<expected>)
#include <expected>
#if defined(__cpp_lib_expected)
namespace ah_std = std;
#else
#include "../expected.hpp"
namespace ah_std = tl;
#endif
#else
#include "../expected.hpp"
namespace ah_std = tl;
#endif
