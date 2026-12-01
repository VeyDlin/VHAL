# Host tests of the autotuning module: the tuning rules (Ziegler-Nichols, Tyreus-Luyben and SIMC), with the first-order plus delay model
# they take. Each Test*.cpp file is one executable, built with the Common include root.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Common/Utilities/Math/Filter/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")
