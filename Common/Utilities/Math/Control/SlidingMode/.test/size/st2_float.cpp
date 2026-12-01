#include <Utilities/DataTypes.h>
#include <Utilities/Math/Control/SlidingMode/SuperTwisting.h>
#include <cstddef>
#include <cstring>


// The largest configuration built so far in float: the perturbation bound (the gains computed from it), output limits and an output
// rate limit, with the fixed rate. The loop is the one of the smallest probe.


namespace {


using Block = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Perturbation(4.0f)
		.OutputLimits(-10.0f, 10.0f)
		.OutputRateLimit(100.0f)
		.FixedRate(1000);
}>;


static Block block;


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 checksum = 0;
	for (std::size_t index = 0; index < length; index++) {
		float sample = static_cast<float>(data[index]) * (1.0f / 255.0f) - 0.5f;
		block.SetSliding(sample);
		float output = block.Resolve();
		uint32 bits = 0;
		std::memcpy(&bits, &output, sizeof(bits));
		checksum += bits;
	}

	return checksum;
}
