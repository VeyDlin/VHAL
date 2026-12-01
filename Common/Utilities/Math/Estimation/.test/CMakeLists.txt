# Host tests of the state estimators: the phase-locked loop against its closed form, the ramp and the feedforward, the wrap of a
# wrapped encoder, and the refused settings. The shim replaces the umbrella header VHAL.h and comes first, then Periphery (for the
# System declaration), then Common.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_size(size/Size.cmake)

vhal_check(../../Filter/.test/CheckWikiSnippets.cmake ARGS Estimation)

vhal_fail(
  CompileFail
  INCLUDES
    shim
    "${VHAL_ROOT}/Common")
