# Host tests of the PID controller: each module against its equation, the builder's order and schedule, the new controller against the
# golden sequences of the class before the modules, the refused configurations as compile-fail snippets, and the size of the controller.
# The shim replaces the umbrella header VHAL.h and comes first, then Periphery (for the System declaration), then Common.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_fail(compile
  INCLUDES
    shim
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_size(size/Size.cmake)
