#include <Utilities/DataTypes.h>
#include <Utilities/Math/Control/Smith/SmithPredictor.h>
#include <Utilities/Math/PID/Controller.h>
#include <cstddef>
#include <cstring>


// The largest configuration in float: a proportional-integral controller on the predicted output, a first-order model with an
// integrator in series, a delay of four periods and the run-time delay setter. The loop converts each byte to a measurement, steps the
// block, and sums the bits of the command.


namespace {


using Block = Control::SmithPredictor<PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(0.5f)
		.FixedRate(10);
}>, +[] {
	return Control::SmithBuilder<float>()
		.MaxDelay(16)
		.FirstOrder(1.0f, 2.0f)
		.Integrator()
		.NominalDelay(4);
}>;


static Block block;


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 checksum = 0;
	block.SetReference(0.5f);
	block.SetNominalDelay(static_cast<std::size_t>(data[0] & 0x0F) + 1);
	for (std::size_t index = 0; index < length; index++) {
		float sample = static_cast<float>(data[index]) * (1.0f / 255.0f);
		float output = block.Resolve(sample);
		uint32 bits = 0;
		std::memcpy(&bits, &output, sizeof(bits));
		checksum += bits;
	}

	return checksum;
}
