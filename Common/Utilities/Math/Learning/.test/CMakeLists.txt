# Host tests of the radial-basis network: the basis functions and the output against a double reference, by number type, and the
# refused configurations as compile-fail snippets. The shim replaces the umbrella header VHAL.h and comes first.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_fail(compile
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_check(../../Filter/.test/CheckWikiSnippets.cmake ARGS Learning)

vhal_size(size/Size.cmake)
