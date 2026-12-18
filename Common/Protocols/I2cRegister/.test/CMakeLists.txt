# Host tests of the I2C register view and remote: a bound register map served through a fake I2C slave, read and written by the remote
# through a fake I2C master, and the header checks of both. The builder error snippets of the remote and the view are one test per
# snippet. The frame's shim (VhalSystem.h) supplies the System functions the map's critical sections call. Periphery comes before
# Common, then this folder.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
    "."
  OPTIONS -Wconversion)

vhal_fail(
  BuilderErrors
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

file(GLOB i2cRegisterHeaders "${VHAL_ROOT}/Common/Protocols/I2cRegister/*.h")

vhal_headers(
  ${i2cRegisterHeaders}
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

# The wiki snippet check of the folder: every C++ block of the view, remote and overview pages compiles as its own translation unit.
vhal_check(../../../Drivers/Memory/Nor/.test/CheckWikiSnippets.cmake ARGS Common/Protocols/I2cRegister)
