# Measures what the super-twisting block costs on a Cortex-M4 (hard FPU, FPv4-SP) and a Cortex-M0+ (no FPU), at -Os, in bytes. Each row is a
# probe program minus the baseline program, which runs the same loop with the block replaced by the identity, so the row is the block's
# own code and state. The script prints a markdown table, and it fails when a text cost grows above its limit, or a program does not
# build. It prints the VHAL_SKIP marker and passes when the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
set(vhalSizeMain "${VHAL_ROOT}/Common/Utilities/Math/Control/.test/size/SizeMain.cpp")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(vhalArmVersion)
if(vhalArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the super-twisting size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeIncludes
  -I "${VHAL_ROOT}/Common/Utilities/Math/Control/SlidingMode/.test/shim"
  -I "${VHAL_ROOT}/Periphery"
  -I "${VHAL_ROOT}/Common")

# The probes: name, its baseline, and the label of the row.
set(stRows
  "st1_float|base_float|Smallest: the two gains as given, fixed rate (float)"
  "st3_float|base_float|Typical: perturbation bound and output limits, no rate limit (float)"
  "st2_float|base_float|Largest: perturbation bound, output limits, output rate limit (float)")

# The text limits of the rows in bytes of cost, per CPU: the measured costs of the build, which is deterministic. A row over its limit
# fails the script. The limits are set from the first measured run and never widened afterwards.
set(stLimit_st1_float_cortex-m4 112)
set(stLimit_st1_float_cortex-m0plus 3824)
set(stLimit_st3_float_cortex-m4 144)
set(stLimit_st3_float_cortex-m0plus 3868)
set(stLimit_st2_float_cortex-m4 196)
set(stLimit_st2_float_cortex-m0plus 3952)

set(stCpus cortex-m4 cortex-m0plus)
set(stProbes base_float st1_float st3_float st2_float)

vhalSizeTable("super-twisting" "### Super-twisting block, cost against the baseline of the same sample type, -Os" "${stCpus}"
  "${stProbes}" "${stRows}" stLimit)
