#include <Utilities/DataTypes.h>
#include <Utilities/Math/PID/Controller.h>
#include <cstddef>
#include <cstring>


// The baseline of the largest configuration: the same proportional-integral controller, alone, on the same measurements. The
// predictor's row is its size minus this program's.


namespace {


using Block = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(0.5f)
		.FixedRate(10);
}>;


static Block block;


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 checksum = 0;
	block.SetReference(0.5f);
	for (std::size_t index = 0; index < length; index++) {
		float sample = static_cast<float>(data[index]) * (1.0f / 255.0f);
		float output = block.SetFeedback(sample).Resolve().Get();
		uint32 bits = 0;
		std::memcpy(&bits, &output, sizeof(bits));
		checksum += bits;
	}

	return checksum;
}
