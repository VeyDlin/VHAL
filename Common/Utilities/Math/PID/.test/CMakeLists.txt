# Host tests of the PID controller: the modules of the builder against their equations, the rules and messages of the builder, the
# golden sequences of the class before the modules, and the cascade. The shim replaces the umbrella header VHAL.h and comes first, then
# Periphery (for the System declaration), then Common.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")
