# Host tests of the SipHash-2-4 keyed hash.

vhal_declared(Test*.cpp TestSipHash.cpp)

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/Crypto/SipHash/SipHash.h"
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The reference vectors of SipHash-2-4 for every length from 0 to 63, with the reference key and messages, and two checks that the key and
# the last byte of the message take part in the hash.
vhal_test(TestSipHash.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

# The wiki snippet check of the SipHash page: every C++ block compiles as its own translation unit.
vhal_check(../../../../Drivers/Memory/Nor/.test/CheckWikiSnippets.cmake ARGS Common/Utilities/Crypto/SipHash)
