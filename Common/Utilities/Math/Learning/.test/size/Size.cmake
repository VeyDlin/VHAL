# Measures what the radial-basis network costs on a Cortex-M4 and a Cortex-M0+, in bytes, at -Os. A Cortex-M4 row uses its single-precision
# FPU (the hard float ABI of VhalSize.cmake), and a Cortex-M0+ row the soft-float library of the compiler. Each row is
# a probe program minus the empty baseline, so the row is the network's own code and state. The script prints a markdown table, and it
# fails when a text cost grows above its limit, or a program does not build. It prints the VHAL_SKIP marker and passes when the ARM compiler
# is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(vhalArmVersion)
if(vhalArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the radial-basis size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeIncludes
  -I "${VHAL_ROOT}/.test/shim"
  -I "${VHAL_ROOT}/Periphery"
  -I "${VHAL_ROOT}/Common")

# The probes: name, its baseline, and the label of the row.
set(learningRows
  "smallestFloat|empty|Smallest: four centres on one axis, float, output and weight setter"
  "learningFloat|empty|Learning: eight centres on one axis, float, the learning law, the weight bound and the freeze"
  "iqSmallest|empty|Smallest IQ24: four centres on one axis, the output, the weight setter and the weight bound"
  "iqLearning|empty|Learning IQ24: four centres on one axis, the learning law at 1000 Hz and the weight bound"
  "largestDouble|empty|Largest: 8 by 8 centres on two axes, double, the learning law, the weight bound and the freeze")

# The text limits of the rows in bytes of cost, per CPU: the measured costs of the build, which is deterministic. A row over its limit
# fails the script.
set(learningLimit_smallestFloat_cortex-m4 408)
set(learningLimit_smallestFloat_cortex-m0plus 5096)
set(learningLimit_learningFloat_cortex-m4 508)
set(learningLimit_learningFloat_cortex-m0plus 5236)
set(learningLimit_iqSmallest_cortex-m4 2068)
set(learningLimit_iqSmallest_cortex-m0plus 4488)
set(learningLimit_iqLearning_cortex-m4 3896)
set(learningLimit_iqLearning_cortex-m0plus 10520)
set(learningLimit_largestDouble_cortex-m4 3536)
set(learningLimit_largestDouble_cortex-m0plus 9812)

set(learningCpus cortex-m4 cortex-m0plus)
set(learningProbes smallestFloat learningFloat iqSmallest iqLearning largestDouble empty)

vhalSizeTable(Learning "### Radial-basis network, cost against the empty program, -Os" "${learningCpus}" "${learningProbes}"
  "${learningRows}" learningLimit)
