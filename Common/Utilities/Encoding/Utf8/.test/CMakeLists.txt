# Host tests of the UTF-8 check: the whole-text check and the incremental Validator, with the byte ranges of RFC 3629 and the
# constant-expression uses. All run everywhere.

vhal_test(GLOB Test*.cpp INCLUDES "${VHAL_ROOT}/Common")

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/Encoding/Utf8/Utf8.h"
  INCLUDES
    "${VHAL_ROOT}/Common")
