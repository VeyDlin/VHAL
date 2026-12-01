# Measures what the state-space block costs on a Cortex-M4 (hard FPU, FPv4-SP) and a Cortex-M0+ (no FPU), at -Os, in bytes. Each row is a
# probe program minus the baseline program of its sample type, which runs the same loop with the block replaced by the identity, so the
# row is the block's own code and state, with the loop's summation of the output. The float rows run on float and the double row on
# double. The script prints a markdown table, and it fails when a text cost grows above its limit, or a program does not build. It
# prints the VHAL_SKIP marker and passes when the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
set(vhalSizeMain "${VHAL_ROOT}/Common/Utilities/Math/Control/.test/size/SizeMain.cpp")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(vhalArmVersion)
if(vhalArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the state-space size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeIncludes
  -I "${VHAL_ROOT}/Common/Utilities/Math/Control/StateSpace/.test/shim"
  -I "${VHAL_ROOT}/Periphery"
  -I "${VHAL_ROOT}/Common")

# The probes: name, its baseline, and the label of the row.
set(stateSpaceRows
  "ss1_float|base_float|One state, float, scalar Update (smallest configuration)"
  "ss2_float|base_float|Typical: two states, one input, one output, state feedback, float"
  "ss4_float|base_float|Four states, two inputs, two outputs, feedback and reference, float (largest configuration)"
  "ss4_double|base_double|Four states, two inputs, two outputs, feedback and reference, double")

# The text limits of the rows in bytes of cost, per CPU: the measured costs of the build, which is deterministic. A row over its limit
# fails the script.
set(stateSpaceLimit_ss1_float_cortex-m4 108)
set(stateSpaceLimit_ss1_float_cortex-m0plus 1216)
set(stateSpaceLimit_ss2_float_cortex-m4 212)
set(stateSpaceLimit_ss2_float_cortex-m0plus 2520)
set(stateSpaceLimit_ss4_float_cortex-m4 692)
set(stateSpaceLimit_ss4_float_cortex-m0plus 2940)
set(stateSpaceLimit_ss4_double_cortex-m4 1224)
set(stateSpaceLimit_ss4_double_cortex-m0plus 5152)

set(stateSpaceCpus cortex-m4 cortex-m0plus)
set(stateSpaceProbes base_float base_double ss1_float ss2_float ss4_float ss4_double)

vhalSizeTable("state-space" "### State-space block, cost against the baseline of the same sample type, -Os" "${stateSpaceCpus}"
  "${stateSpaceProbes}" "${stateSpaceRows}" stateSpaceLimit)
