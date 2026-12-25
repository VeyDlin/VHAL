# Host tests of RunSteps: the first status that is not ok is returned and the steps after it do not run, for member, free and lambda
# steps. Each snippet of BuilderErrors must fail to compile.

vhal_test(GLOB Test*.cpp INCLUDES "${VHAL_ROOT}/Common")

vhal_fail(BuilderErrors INCLUDES "${VHAL_ROOT}/Common")
