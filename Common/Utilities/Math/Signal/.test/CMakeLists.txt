# Host tests of the signal utilities: the dead zone, and the duty windows of the time-proportional and burst-firing outputs. The
# refusal snippets of the BuilderErrors folder must fail with their messages.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_fail(
  BuilderErrors
  INCLUDES
    shim
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_check(../../Filter/.test/CheckWikiSnippets.cmake ARGS Signal)

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/Math/Signal/Range.h"
  "${VHAL_ROOT}/Common/Utilities/Math/Signal/DelayLine.h"
  INCLUDES
    "${VHAL_ROOT}/Common")
