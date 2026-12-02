# Host tests of the autotuning module: the tuning rules (Ziegler-Nichols, Tyreus-Luyben and SIMC), with the first-order plus delay model
# they take. Each Test*.cpp file is one executable, built with the Common include root. CheckWikiSnippets.cmake (the Filter folder's
# copy, with the module as its argument) compiles the C++ blocks of the Tuning wiki pages, the Extremum folder's included.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Common/Utilities/Math/Filter/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_check(../../Filter/.test/CheckWikiSnippets.cmake ARGS Tuning)

vhal_fail(
  BuilderErrors
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Common/Utilities/Math/Filter/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_size(SizeProfiles.cmake)
