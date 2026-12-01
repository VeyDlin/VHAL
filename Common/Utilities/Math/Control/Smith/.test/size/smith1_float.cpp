#include <Utilities/DataTypes.h>
#include <Utilities/Math/Control/Smith/SmithPredictor.h>
#include <Utilities/Math/PID/Controller.h>
#include <cstddef>
#include <cstring>


// The smallest configuration in float: a proportional controller on the predicted output, a first-order model and a delay of four
// periods, with no integrator and no optional module. The loop converts each byte to a measurement, steps the block, and sums the bits
// of the command.


namespace {


using Block = Control::SmithPredictor<PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.FixedRate(10);
}>, +[] {
	return Control::SmithBuilder<float>()
		.MaxDelay(16)
		.FirstOrder(1.0f, 2.0f)
		.NominalDelay(4);
}>;


static Block block;


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 checksum = 0;
	block.SetReference(0.5f);
	for (std::size_t index = 0; index < length; index++) {
		float sample = static_cast<float>(data[index]) * (1.0f / 255.0f);
		float output = block.Resolve(sample);
		uint32 bits = 0;
		std::memcpy(&bits, &output, sizeof(bits));
		checksum += bits;
	}

	return checksum;
}
