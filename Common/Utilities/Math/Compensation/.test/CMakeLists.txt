# Host tests of the compensation blocks: the friction compensation, its setters and refusals, and the builder rules. The refusal
# snippets of the BuilderErrors folder must fail with their messages.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_fail(
  BuilderErrors
  INCLUDES
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/Math/Compensation/Friction/Friction.h"
  INCLUDES
    "${VHAL_ROOT}/Common")

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/Math/Compensation/Gravity/Gravity.h"
  INCLUDES
    "${VHAL_ROOT}/Common")

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/Math/Compensation/Cogging/Cogging.h"
  INCLUDES
    "${VHAL_ROOT}/Common")

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/Math/Compensation/Repetitive/Repetitive.h"
  INCLUDES
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_check(CheckWikiSnippets.cmake)

vhal_size(SizeProfiles.cmake)
