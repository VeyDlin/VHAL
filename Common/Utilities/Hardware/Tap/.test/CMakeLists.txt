# Host tests of the tap detector: knocks on synthetic 1 kHz traces, the face classification, the acceptance checks and the thresholds.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_size(size/Size.cmake)
