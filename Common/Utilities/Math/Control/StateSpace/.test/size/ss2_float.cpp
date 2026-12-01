#include <Utilities/DataTypes.h>
#include <Utilities/Math/Control/StateSpace/StateSpace.h>
#include <cstddef>
#include <cstring>


// The typical configuration in float: two states, one input and one output, with state feedback and no reference. The loop converts
// each byte to an estimate, takes the input from the feedback, steps the block, and sums the bits of the output.


namespace {


using Block = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(Matrix<2, 2, float>{{0.9f, 0.1f, 0.0f, 0.8f}}, Matrix<2, 1, float>{{0.0f, 1.0f}}, Matrix<1, 2, float>{{1.0f, 0.0f}},
			Matrix<1, 1, float>{{0.0f}})
		.StateFeedback(Matrix<1, 2, float>{{0.2f, 0.5f}})
		.FixedRate(1000);
}>;


static Block block;


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 checksum = 0;
	ColumnVector<2, float> estimate{};
	for (std::size_t index = 0; index < length; index++) {
		float sample = static_cast<float>(data[index]) * (1.0f / 255.0f);
		estimate(0, 0) = sample;
		ColumnVector<1, float> command = block.Control(estimate);
		ColumnVector<1, float> output = block.Update(command);
		uint32 bits = 0;
		std::memcpy(&bits, &output(0, 0), sizeof(bits));
		checksum += bits;
	}

	return checksum;
}
