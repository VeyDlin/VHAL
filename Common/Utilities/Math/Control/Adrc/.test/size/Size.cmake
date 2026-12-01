# Measures what the ADRC block costs on a Cortex-M4 (hard FPU, FPv4-SP) and a Cortex-M0+ (no FPU), at -Os, in bytes. Each row is a probe
# program minus the baseline program, which runs the same loop with the block replaced by the identity, so the row is the block's own
# code and state, with the loop's summation of the output. The script prints a markdown table, and it fails when a text cost grows above
# its limit, or a program does not build. It prints the VHAL_SKIP marker and passes when the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
set(vhalSizeMain "${VHAL_ROOT}/Common/Utilities/Math/Control/.test/size/SizeMain.cpp")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(vhalArmVersion)
if(vhalArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the ADRC size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeIncludes
  -I "${VHAL_ROOT}/Common/Utilities/Math/Control/Adrc/.test/shim"
  -I "${VHAL_ROOT}/Periphery"
  -I "${VHAL_ROOT}/Common")

# The probes: name, its baseline, and the label of the row.
set(adrcRows
  "adrc1_float|base_float|First order, float, the proportional law and the observer (smallest configuration)"
  "adrc2_float|base_float|Second order, float, output limits and output rate limit (typical configuration)"
  "adrc4_float|base_float|Second order, float, output limits, rate limit and disturbance clamp (largest configuration)")

# The text limits of the rows in bytes of cost, per CPU: the measured costs of the build, which is deterministic. A row over its limit
# fails the script.
set(adrcLimit_adrc1_float_cortex-m4 104)
set(adrcLimit_adrc1_float_cortex-m0plus 2452)
set(adrcLimit_adrc2_float_cortex-m4 232)
set(adrcLimit_adrc2_float_cortex-m0plus 3172)
set(adrcLimit_adrc4_float_cortex-m4 268)
set(adrcLimit_adrc4_float_cortex-m0plus 3216)

set(adrcCpus cortex-m4 cortex-m0plus)
set(adrcProbes base_float adrc1_float adrc2_float adrc4_float)

vhalSizeTable(ADRC "### ADRC block, cost against the baseline of the same sample type, -Os" "${adrcCpus}" "${adrcProbes}"
  "${adrcRows}" adrcLimit)
