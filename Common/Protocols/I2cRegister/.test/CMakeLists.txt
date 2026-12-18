# Host tests of the I2C register view: a bound register map served through a fake I2C slave, and the header check of the view. The frame's
# shim (VhalSystem.h) supplies the System functions the map's critical sections call. Periphery comes before Common, then this folder.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
    "."
  OPTIONS -Wconversion)

file(GLOB i2cRegisterHeaders "${VHAL_ROOT}/Common/Protocols/I2cRegister/*.h")

vhal_headers(
  ${i2cRegisterHeaders}
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)
