#include <Utilities/DataTypes.h>
#include <Utilities/Math/Control/StateSpace/StateSpace.h>
#include <cstddef>
#include <cstring>


// The smallest configuration in float: one state, scalar input and output, no feedback. The loop converts each byte to a sample,
// steps the block, and sums the bits of the output.


namespace {


using Block = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(Matrix<1, 1, float>{{0.9f}}, Matrix<1, 1, float>{{0.1f}}, Matrix<1, 1, float>{{1.0f}}, Matrix<1, 1, float>{{0.0f}})
		.FixedRate(1000);
}>;


static Block block;


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 checksum = 0;
	for (std::size_t index = 0; index < length; index++) {
		float sample = static_cast<float>(data[index]) * (1.0f / 255.0f);
		float output = block.Update(sample);
		uint32 bits = 0;
		std::memcpy(&bits, &output, sizeof(bits));
		checksum += bits;
	}

	return checksum;
}
