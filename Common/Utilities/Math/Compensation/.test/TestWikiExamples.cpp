#include <Utilities/Math/Compensation/Cogging/Cogging.h>
#include <Utilities/Math/Compensation/Friction/Friction.h>
#include <Utilities/Math/Compensation/Gravity/Gravity.h>
#include <Utilities/Math/Compensation/Repetitive/Repetitive.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <cstddef>


// Every C++ block of the compensation wiki pages compiles here, and the blocks' examples hold. Each block has its own namespace, because
// the blocks reuse names; the code is the block as it is on its page, with the includes moved to the top. The checks compare with values
// that the page's own formulas give: Friction at its speeds (the bounds are the float rounding of a few operations, 3e-7 N m, derived in
// the friction test), Gravity within the 5e-7 N m bound of its test, and the Repetitive block one period after its first error.
namespace {


bool Near(double value, double expected, double tolerance) {
	return std::fabs(value - expected) <= tolerance;
}


}


namespace FrictionCoulomb {


using Friction = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f);
}>;


float Torque(Friction& friction, float speedTurns) {
	return friction.Compensate(speedTurns);
}


}


namespace FrictionBand {


using Friction = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>()
		.Coulomb(0.01f)
		.Viscous(0.002f)
		.Band(1.0e-3f);
}>;


}


namespace FrictionRetune {


using Friction = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f).Viscous(0.002f);
}>;


ResultStatus Retune(Friction& friction, float coulomb) {
	return friction.SetCoulomb(coulomb);
}


}


namespace FrictionFeedforward {


using Friction = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f).Viscous(0.002f);
}>;


float FeedforwardCurrent(const Friction& friction, float speedTurns, float torqueConstant) {
	return friction.Compensate(speedTurns) / torqueConstant;
}


}


namespace FrictionStribeck {


using FrictionStribeck = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>()
		.Coulomb(0.01f)
		.Stribeck(0.015f, 1.0f, 2);
}>;


float Compensate(FrictionStribeck& friction, float speedTurnsPerSecond) {
	return friction.Compensate(speedTurnsPerSecond);
}


}


namespace FrictionLuGreTorque {


using FrictionLuGre = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>()
		.Coulomb(1.0f)
		.Viscous(0.4f)
		.Stribeck(2.0f, 0.01f, 2)
		.LuGre(1.0e5f, 632.46f)
		.FixedRate(1000);
}>;


float Compensate(FrictionLuGre& friction, float speedTurnsPerSecond) {
	return friction.Compensate(speedTurnsPerSecond);
}


}


namespace FrictionLuGreReset {


using FrictionLuGre = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>()
		.Coulomb(1.0f)
		.Viscous(0.4f)
		.Stribeck(2.0f, 0.01f, 2)
		.LuGre(1.0e5f, 632.46f)
		.FixedRate(1000);
}>;


void ResetLuGre(FrictionLuGre& friction) {
	friction.Reset();
}


}


namespace GravityLink {


using Gravity = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<float>().Link(0.5f, 0.1f);
}>;


float Torque(const Gravity& gravity, float angleTurns) {
	return gravity.Torque(angleTurns);
}


}


namespace GravityOffsetBlock {


using GravityOffset = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<float>()
		.Link(0.5f, 0.1f)
		.Offset(0.2f);
}>;


}


namespace GravityCommand {


using GravityOffset = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<float>()
		.Link(0.5f, 0.1f)
		.Offset(0.2f);
}>;


float Command(const GravityOffset& gravity, float angleTurns, float pidOutput) {
	const float feedforward = gravity.Torque(angleTurns);

	return feedforward + pidOutput;
}


}


namespace GravitySetOffset {


using GravityOffset = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<float>()
		.Link(0.5f, 0.1f)
		.Offset(0.2f);
}>;


ResultStatus SetCounterweight(GravityOffset& gravity, float torque) {
	return gravity.SetOffset(torque);
}


}


namespace CoggingTable {


using Cogging = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<float>().Points(12).Table();
}>;


float Torque(const Cogging& cogging, float angleTurns) {
	return cogging.Torque(angleTurns);
}


}


namespace CoggingLearnBlock {


using CoggingLearn = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<float>()
		.Points(64)
		.Table()
		.Learning(0.1, 0.5);
}>;


}


namespace CoggingIqBlock {


using CoggingIq = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<IQ<20>>()
		.Points(64)
		.Table()
		.Learning(0.1, 0.5);
}>;


IQ<20> Torque(const CoggingIq& cogging, IQ<20> angleTurns) {
	return cogging.Torque(angleTurns);
}


}


namespace CoggingLearnRun {


using CoggingLearn = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<float>()
		.Points(64)
		.Table()
		.Learning(0.1, 0.5);
}>;


void LearnRun(CoggingLearn& cogging, const float* angles, const float* torques, int count) {
	cogging.StartLearning();

	for (int i = 0; i < count; i++) {
		cogging.Learn(angles[i], torques[i]);
	}

	cogging.StopLearning();
}


float Command(const CoggingLearn& cogging, float angleTurns, float pidOutput) {
	return pidOutput + cogging.Torque(angleTurns);
}


}


namespace RepetitivePage {


using Repetitive = Compensation::Repetitive<+[] {
	return Compensation::RepetitiveBuilder<float>()
		.Period(200)
		.QFilter(1)
		.Learning(0.5f);
}>;


float Correction(Repetitive& repetitive, float referenceMinusFeedback) {
	return repetitive.Process(referenceMinusFeedback);
}


}


int main() {
	// Friction, the Coulomb page example: the torque is the Coulomb torque at a speed above zero, and zero at standstill.
	{
		FrictionCoulomb::Friction friction;

		VHAL_CHECK(Near(FrictionCoulomb::Torque(friction, 1.0f), 0.01, 3.0e-7));
		VHAL_CHECK(FrictionCoulomb::Torque(friction, 0.0f) == 0.0f);
	}

	// Friction, the band example: at 0.5 turn/s inside a band of 1 turn/s the sign is 0.5, so the torque is 0.01 * 0.5 + 0.002 * 0.5e-3.
	{
		FrictionBand::Friction friction;

		VHAL_CHECK(Near(friction.Compensate(0.5e-3f), 0.005001, 3.0e-7));
	}

	// Friction, the retune example: a new Coulomb torque is taken, and the value is the one the setter took.
	{
		FrictionRetune::Friction friction;

		VHAL_CHECK(FrictionRetune::Retune(friction, 0.02f) == ResultStatus::ok);
		VHAL_CHECK(Near(friction.Compensate(1.0f), 0.022, 3.0e-7));
	}

	// Friction, the feedforward current: the torque over the torque constant, at 1 turn/s the torque is 0.01 + 0.002, so 0.024 over 0.5.
	// The quotient doubles the torque's bound, so the bound here is 6e-7.
	{
		FrictionFeedforward::Friction friction;

		VHAL_CHECK(Near(FrictionFeedforward::FeedforwardCurrent(friction, 1.0f, 0.5f), 0.024, 6.0e-7));
	}

	// Friction, the Stribeck example: at 1 turn/s the curve is Fc + (Fs - Fc) e^(-1) = 0.01 + 0.005 e^(-1), with a band of zero. The
	// exponential's relative error is below 1e-6 (ConstexprMath), so its share is 0.005 e^(-1) 1e-6 = 2e-9 N m; the float rounding of the
	// few operations is about 3e-9 N m. The bound is 1e-7 N m.
	{
		FrictionStribeck::FrictionStribeck friction;

		VHAL_CHECK(Near(FrictionStribeck::Compensate(friction, 1.0f), 0.01 + 0.005 * std::exp(-1.0), 1.0e-7));
	}

	// Friction, the LuGre example: at rest from rest the bristle is zero, so the first torque is zero, and the torque is finite at a speed.
	{
		FrictionLuGreTorque::FrictionLuGre friction;

		VHAL_CHECK(FrictionLuGreTorque::Compensate(friction, 0.0f) == 0.0f);
		VHAL_CHECK(std::isfinite(FrictionLuGreTorque::Compensate(friction, 1.0f)));
	}

	// Friction, the LuGre reset: after a step the bristle is set back to rest, so the next torque at rest is zero again.
	{
		FrictionLuGreReset::FrictionLuGre friction;

		static_cast<void>(friction.Compensate(1.0f));
		FrictionLuGreReset::ResetLuGre(friction);
		VHAL_CHECK(friction.Compensate(0.0f) == 0.0f);
	}

	// Gravity, the link example: the moment m g l is 0.4903325 N m at the horizontal, zero at the vertical and its negative at 180 degrees.
	{
		GravityLink::Gravity gravity;

		VHAL_CHECK(Near(GravityLink::Torque(gravity, 0.0f), 0.4903325, 5.0e-7));
		VHAL_CHECK(Near(GravityLink::Torque(gravity, 0.25f), 0.0, 5.0e-7));
		VHAL_CHECK(Near(GravityLink::Torque(gravity, 0.5f), -0.4903325, 5.0e-7));
	}

	// Gravity, the offset block: the offset is added to the link's torque, so at the horizontal it is 0.4903325 + 0.2.
	{
		GravityOffsetBlock::GravityOffset gravity;

		VHAL_CHECK(Near(gravity.Torque(0.0f), 0.6903325, 5.0e-7));
	}

	// Gravity, the command: the feedforward plus the PID output.
	{
		GravityCommand::GravityOffset gravity;

		VHAL_CHECK(Near(GravityCommand::Command(gravity, 0.0f, 0.1f), 0.7903325, 5.0e-7));
	}

	// Gravity, the set-offset block: a valid offset is taken, and the next torque includes it.
	{
		GravitySetOffset::GravityOffset gravity;

		VHAL_CHECK(GravitySetOffset::SetCounterweight(gravity, 0.5f) == ResultStatus::ok);
		VHAL_CHECK(Near(gravity.Torque(0.0f), 0.9903325, 5.0e-7));
	}

	// Cogging, the table example: the table starts at zero, so the torque is zero at every angle.
	{
		CoggingTable::Cogging cogging;

		VHAL_CHECK(CoggingTable::Torque(cogging, 0.3f) == 0.0f);
	}

	// Cogging, the learning blocks: the learned table is built with the page's spelling, and with no learning run the torque is the table's.
	{
		CoggingLearnBlock::CoggingLearn learn;

		VHAL_CHECK(learn.Torque(0.0f) == 0.0f);
	}

	// Cogging, the IQ block: the same table in IQ<20>, at angle zero.
	{
		CoggingIqBlock::CoggingIq cogging;

		VHAL_CHECK(CoggingIqBlock::Torque(cogging, IQ<20>::FromFloat(0.0f)).raw == 0);
	}

	// Cogging, the learning run block: with no samples the table is unchanged, and the command is the PID output alone.
	{
		CoggingLearnRun::CoggingLearn learn;

		CoggingLearnRun::LearnRun(learn, nullptr, nullptr, 0);
		VHAL_CHECK(CoggingLearnRun::Command(learn, 0.0f, 0.25f) == 0.25f);
	}

	// Repetitive, the page example: with an error of one, the correction is zero for the first period, then the learned value 0.5, and at
	// the second period 1.0 (the learning gain 0.5 adds one half per period).
	{
		RepetitivePage::Repetitive repetitive;

		for (int k = 0; k < 200; ++k) {
			VHAL_CHECK(RepetitivePage::Correction(repetitive, 1.0f) == 0.0f);
		}

		VHAL_CHECK(RepetitivePage::Correction(repetitive, 1.0f) == 0.5f);

		for (int k = 0; k < 199; ++k) {
			static_cast<void>(RepetitivePage::Correction(repetitive, 1.0f));
		}

		VHAL_CHECK(RepetitivePage::Correction(repetitive, 1.0f) == 1.0f);
	}

	return VhalCheck::Finish("TestWikiExamples");
}
