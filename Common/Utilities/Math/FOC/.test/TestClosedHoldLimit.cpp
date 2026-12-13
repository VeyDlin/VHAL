#include "ClosedLoopHarness.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>
#include <cstdio>


// The inverter's limit under the stationary hold (the detector ClosedLoop::InverterLimitActs). A current loop at 0.8 per unit on the nominal
// bus (the command is 4.1 V, the limit Vdc / sqrt3 = 13.9 V) never reaches the inverter's limit, so no tick may count it: the detector's
// tolerance (1e-12 relative, the rounding of the stationary rotation, see ClosedLoopHarness.h) must not count the rounding as a limit. On a
// 4 V bus the limit (2.3 V) is below the command, so the limit acts on the run: the detector must still see it.
namespace {


constexpr double holdReference = 0.8;
constexpr int holdTicks = 1000;
constexpr double lowBusVolts = 4.0;


template<typename T>
using HoldCurrentPid = ClosedLoop::CurrentPid<T>;


template<typename T>
using HoldLoop = FOC::Loop<+[] {
	return FOC::LoopBuilder<T>()
		.AbsoluteSensor(ClosedLoop::polePairs)
		.CurrentSense()
		.template CurrentLoop<HoldCurrentPid<T>, HoldCurrentPid<T>>()
		.SinePwm();
}>;


using LowBusPlant = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::Pmsm>(Simulation::Pmsm<double>::Parameters{ ClosedLoop::resistance, ClosedLoop::inductance, ClosedLoop::inductance,
			ClosedLoop::flux, ClosedLoop::polePairs })
		.Add<Simulation::Rotor>()
			.Inertia(ClosedLoop::rotorInertia)
		.Add<Simulation::ConstantLoad>()
		.Add<Simulation::Inverter>()
			.DcBus(lowBusVolts)
		.Add<Simulation::CurrentSensor>()
		.Substeps(4);
}>;


// The limits of a run of holdTicks ticks on the stationary hold, on the plant given.
template<typename T, typename PlantType>
ClosedLoop::LimitTally HoldRun(PlantType& plant) {
	HoldLoop<T> loop;
	loop.SetCurrentReference(FOCCheck::FromDouble<T>(0.0), FOCCheck::FromDouble<T>(holdReference));
	ClosedLoop::LimitTally tally;
	for (int tick = 0; tick < holdTicks; tick++) {
		tally.Add(ClosedLoop::Tick<ClosedLoop::VoltageHold::stationary>(plant, loop));
	}
	return tally;
}


template<typename T>
void HoldLimitChecks(const char* name) {
	ClosedLoop::Plant nominal;
	const ClosedLoop::LimitTally normal = HoldRun<T>(nominal);
	char label[200];
	std::snprintf(label, sizeof label, "%s the inverter limit does not act under the stationary hold on the nominal bus (%zu ticks)", name,
		normal.inverterTicks);
	FOCCheck::Expect(normal.inverterTicks == 0, label, __LINE__);

	LowBusPlant lowBus;
	const ClosedLoop::LimitTally low = HoldRun<T>(lowBus);
	std::snprintf(label, sizeof label, "%s the inverter limit is detected on the 4 V bus (%zu ticks)", name, low.inverterTicks);
	FOCCheck::Expect(low.inverterTicks > 0, label, __LINE__);
}


}


int main() {
	HoldLimitChecks<float>("float");
	HoldLimitChecks<IQ<24, 64>>("IQ24");
	HoldLimitChecks<double>("double");
	return FOCCheck::Finish();
}
