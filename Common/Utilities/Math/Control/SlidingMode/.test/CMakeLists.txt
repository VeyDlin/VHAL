# Host tests of the discrete super-twisting controller: the law with its gains, the output limits and rate limit, the run-time setters and
# the gain condition of Moreno and Osorio (CDC 2008, Theorem 3), with a finite-time convergence run on a perturbed double integrator.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_check(../../../Filter/.test/CheckWikiSnippets.cmake ARGS Control/SuperTwisting.md)

vhal_size(size/Size.cmake)

vhal_fail(
  BuilderErrors
  INCLUDES
    shim
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")
