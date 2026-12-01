# Host tests of the SPI NOR driver and its chip model (SimSpiNor.h). The chip model is checked first, rule by rule, against the
# design's section 8.1; the driver's tests run over it.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)
