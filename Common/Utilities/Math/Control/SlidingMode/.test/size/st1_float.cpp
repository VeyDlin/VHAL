#include <Utilities/DataTypes.h>
#include <Utilities/Math/Control/SlidingMode/SuperTwisting.h>
#include <cstddef>
#include <cstring>


// The smallest configuration in float: the two gains as given and the fixed rate, with no limits and no perturbation bound. The loop
// converts each byte to a sliding variable, steps the block, and sums the bits of the command.


namespace {


using Block = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Gains(1.0f, 0.5f)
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
