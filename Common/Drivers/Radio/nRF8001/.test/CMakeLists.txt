# Host tests of the nRF8001 adapter: the setup bytes, the transport and the adapter over a simulated chip (FakeNrf8001.h). The shim
# replaces the umbrella header VHAL.h and comes first, then Periphery (for the BLE and System declarations), then Common.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Common/Drivers/Radio/nRF8001"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_declared(Test*.cpp TestAciSetup.cpp TestBLEAdapterNRF8001.cpp)

vhal_headers(
  "${VHAL_ROOT}/Common/Drivers/Radio/nRF8001/Aci/AciProtocol.h"
  "${VHAL_ROOT}/Common/Drivers/Radio/nRF8001/Aci/AciSetup.h"
  "${VHAL_ROOT}/Common/Drivers/Radio/nRF8001/Aci/AciTransport.h"
  "${VHAL_ROOT}/Common/Drivers/Radio/nRF8001/INrf8001BondStorage.h"
  "${VHAL_ROOT}/Common/Drivers/Radio/nRF8001/BLEAdapterNRF8001.h"
  INCLUDES
    "${CMAKE_CURRENT_LIST_DIR}/shim"
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")
