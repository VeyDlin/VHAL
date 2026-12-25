# Host tests of the Ethernet link contract. The loopback link is the implementation under test: it lends its own storage as the
# received frame, so the test sees what a zero-copy link hands over and what happens to the view. The header check compiles the
# contract alone, and the wiki check compiles the page's snippets.
#
# The contract header includes Adapter/Utilities/NetworkTypes.h, so Periphery is on the include path, as it is for the other
# network tests.

file(GLOB networkHeaders "${VHAL_ROOT}/Common/Protocols/Network/*.h")

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery"
    ".")

vhal_headers(
  ${networkHeaders}
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery")

vhal_fail(
  BuilderErrors
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery")

vhal_check(../../../Drivers/Memory/Nor/.test/CheckWikiSnippets.cmake ARGS Common/Protocols/Network/EthernetLink.md)
