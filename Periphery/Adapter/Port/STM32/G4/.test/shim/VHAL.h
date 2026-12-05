#pragma once
// Desktop stand-in for the VHAL umbrella header, for the G4 host tests. The System functions come from the shared VhalSystem.h, so
// one definition serves every host label. The G4 register model (Stm32G4FlashSim.h) is included by each test before the adapter.
#include <VhalSystem.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
