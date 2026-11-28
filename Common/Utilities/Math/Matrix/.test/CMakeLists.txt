# Host tests of the matrix type, the LU and Cholesky solvers, and the compile-fail snippets of the sizes and the scalar types.

vhal_test(GLOB Test*.cpp INCLUDES "${VHAL_ROOT}/Common")

vhal_fail(Fail INCLUDES "${VHAL_ROOT}/Common")

vhal_headers(
  ../Matrix.h
  ../Lu.h
  ../Cholesky.h
  INCLUDES "${VHAL_ROOT}/Common")

vhal_size(size/Size.cmake)
