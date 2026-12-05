# Host tests of the thermistor curves, the divider model, the parts and the compile-time threshold. The fail folder holds the
# snippets that must not compile: a table that is not monotonic or not positive, too few points, a point count that does not
# match, and an invalid divider. The size folder measures a Beta read, a table read and a threshold that is a constant.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_headers(
  "${VHAL_ROOT}/Common/Drivers/Thermistor/Result.h"
  "${VHAL_ROOT}/Common/Drivers/Thermistor/Curve/Beta.h"
  "${VHAL_ROOT}/Common/Drivers/Thermistor/Curve/SteinhartHart.h"
  "${VHAL_ROOT}/Common/Drivers/Thermistor/Curve/Table.h"
  "${VHAL_ROOT}/Common/Drivers/Thermistor/Input/Divider.h"
  "${VHAL_ROOT}/Common/Drivers/Thermistor/Read.h"
  "${VHAL_ROOT}/Common/Drivers/Thermistor/Parts/B57541G1103F000.h"
  "${VHAL_ROOT}/Common/Drivers/Thermistor/Parts/B57861S0103.h"
  "${VHAL_ROOT}/Common/Drivers/Thermistor/Parts/GT103J1K.h"
  "${VHAL_ROOT}/Common/Drivers/Thermistor/Parts/NTCSP163JF103FT1S.h"
  INCLUDES
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_fail(
  Fail
  INCLUDES
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_size(size/Size.cmake)

vhal_check(../../Memory/NOR/.test/CheckWikiSnippets.cmake ARGS Common/Drivers/Thermistor)
