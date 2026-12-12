# Host tests of the compile-time checks, the type-list searches, and the builder error snippets.

vhal_test(
  TestRequire.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    .)

# A named builder lambda, built at -O0. Without the `if consteval` branches in Require.h this does not link (#167). The builder is
# the Mqtt client's, and FakeTransport is the Mqtt test transport.
vhal_test(
  TestNamedBuilderLink.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Common/Protocols/Network/Mqtt/.test"
    "${VHAL_ROOT}/Periphery"
  OPTIONS
    -O0)

vhal_test(
  TestTypeList.cpp
  INCLUDES
    "${VHAL_ROOT}/Common")

vhal_test(
  TestTypeListReadme.cpp
  INCLUDES
    "${VHAL_ROOT}/Common")

vhal_fail(BuilderErrors INCLUDES "${VHAL_ROOT}/Common")

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/CompileTime/TypeList.h"
  INCLUDES
    "${VHAL_ROOT}/Common")

vhal_declared(Test*.cpp TestRequire.cpp TestTypeList.cpp TestTypeListReadme.cpp TestNamedBuilderLink.cpp)
