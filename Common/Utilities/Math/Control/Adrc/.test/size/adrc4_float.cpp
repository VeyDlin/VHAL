#include <Utilities/DataTypes.h>
#include <Utilities/Math/Control/Adrc/Adrc.h>
#include <cstddef>
#include <cstring>


// The largest configuration of the modules built so far, in float: a second-order observer with output limits, the output rate limit
// and the disturbance clamp. The tracking differentiator is not built yet. The loop converts each byte to a measurement, steps the block,
// and sums the bits of the applied input.


namespace {


using Block = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.SecondOrder()
		.InputGain(1.0f)
		.Bandwidths(20.0f, 100.0f)
		.OutputLimits(-1.0f, 1.0f)
		.OutputRateLimit(2.0f)
		.DisturbanceClamp(5.0f)
		.FixedRate(1000);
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
