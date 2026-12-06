#include "Chains.h"
#include "UploadModel.h"
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Protocols/VUB/Requests/Transfer.h>

// The bootloader's upload, as the device runs it: a sessionless Reliable chain with a window of one, and a requests layer with one ticket and
// one transfer, whose sink is a MemorySink over a RAM window. The requester sends a 2000-seed family of uploads over a faulty line (drops,
// duplicates and delays, in order). Each upload ends with the sink equal to the source, or with a reported error, and no byte is written twice
// with a different value.


// The requester of the upload: the PC side, with one open request.
using ShapeRequester = VUB::Stack<+[] {
	return VUB::Builder()
		.SendQueue(4)
		.Layer<VUB::Requests<UploadCommands, VUB::Handlers<>>>().Open(1).Transfers(1)
		.Layer<VUB::ReliableOf<40, 1>>().Sessionless().Retries(3).TimeoutMs(200).Window(1)
		.Link<::PacketEnd>()
		.MaxPayload(40)
		.ReceiveQueue(4)
		.OnReceive<&TestReceive>()
		.Clock<&TestClock>();
}>;


// The bootloader: one ticket, one transfer, and the same sessionless window-one Reliable chain as the requester.
using ShapeResponder = VUB::Stack<+[] {
	return VUB::Builder()
		.SendQueue(4)
		.Layer<VUB::Requests<UploadCommands, UploadResponderHandlers>>().Tickets(1).Transfers(1)
		.Layer<VUB::ReliableOf<40, 1>>().Sessionless().Retries(3).TimeoutMs(200).Window(1)
		.Link<::PacketEnd>()
		.MaxPayload(40)
		.ReceiveQueue(4)
		.OnReceive<&TestReceive>()
		.Clock<&TestClock>();
}>;


// The RAM window of the bootloader's sink: every byte is written, and each byte counts its writes. A write of a different value over a byte
// that was written before sets the conflict flag.
constexpr uint32 shapeMemoryBytes = 2048;


class ShapeMemory : public IRandomAccessMemory {
public:
	uint32 GetCapacity() const override {
		return shapeMemoryBytes;
	}


	ResultStatus Read(uint32 address, std::span<uint8> data) override {
		ResultStatus status = CheckRange(GetCapacity(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < data.size(); index++) {
			data[index] = bytes[address + index];
		}

		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 address, std::span<const uint8> data) override {
		ResultStatus status = CheckRange(GetCapacity(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < data.size(); index++) {
			const uint32 at = address + static_cast<uint32>(index);
			if (writes[at] > 0 && bytes[at] != data[index]) {
				conflict = true;
			}

			bytes[at] = data[index];
			writes[at]++;
		}

		return ResultStatus::ok;
	}


	void Reset() {
		bytes.fill(0);
		writes.fill(0);
		conflict = false;
	}


	std::array<uint8, shapeMemoryBytes> bytes{};
	std::array<uint8, shapeMemoryBytes> writes{};
	bool conflict = false;
};


inline ShapeMemory shapeMemory{};


// The sink of the bootloader's transfer: a MemorySink that counts its Finish and keeps the result and the size it was finished with.
class ShapeSink : public VUB::MemorySink {
public:
	ShapeSink(IRandomAccessMemory& memory, uint32 offset, uint32 capacity) : VUB::MemorySink(memory, offset, capacity) {
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		finishes++;
		finalResult = result;
		finalSize = size;
		VUB::MemorySink::Finish(result, size, crc);
	}


	std::size_t finishes = 0;
	ResultStatus finalResult = ResultStatus::notAvailable;
	uint32 finalSize = 0;
};


// What one upload did, for the oracle.
struct ShapeOutcome {
	bool requesterEnded = false;
	ResultStatus requesterResult = ResultStatus::notAvailable;
	bool reached = false;
	std::size_t sinkFinishes = 0;
	ResultStatus sinkResult = ResultStatus::notAvailable;
	bool sinkEqualsSource = false;
	bool wroteNothing = true;
	bool conflict = false;
};


// Runs one upload of the plan: the requester sends its request with the source, the bootloader receives into its RAM window, and the two
// stacks step in turn on a 1 ms clock, over the faulty line. The loop ends when the requester has its final and the sink has its finish (or
// the request never reached the bootloader), or at 120 s of the clock.
ShapeOutcome RunShape(const RunPlan& plan) {
	ShapeOutcome outcome{};
	uploadHeld = false;
	uploadFinals = 0;
	uploadFinalResult = ResultStatus::notAvailable;
	heldUpload = UploadTicket{};
	shapeMemory.Reset();
	VUB::Faults faults{};
	faults.seed = plan.session + 1;
	faults.dropPercent = plan.dropPercent;
	faults.duplicatePercent = plan.dupPercent;
	faults.maxDelayUs = plan.maxDelayMs * 1000u;
	faults.keepsOrder = true;
	::PacketLine line(faults);
	ShapeRequester requester(line.a);
	ShapeResponder responder(line.b);
	ShapeSink sink(shapeMemory, 0, shapeMemoryBytes);
	ModelSource source(plan.size, 0x5A);
	bool sent = false;
	bool received = false;
	uint32 now = 0;
	const uint32 limitUs = 120000u * 1000u;
	while (now < limitUs && (uploadFinals == 0 || (uploadHeld && sink.finishes == 0))) {
		now += 1000;
		testNowUs = now;
		line.SetNow(now);
		if (!sent) {
			auto handle = requester.Requests();
			sent = handle.template Send<UploadCommand::write, &OnUploadFinal>(UploadRequest{0}, source).IsOk();
		}

		requester.Process();
		line.DeliverToB(responder);
		responder.Process();
		if (uploadHeld && !received) {
			received = heldUpload.Receive(sink, UploadStatus::done) == ResultStatus::ok;
		}

		line.DeliverToA(requester);
		requester.Process();
	}

	outcome.requesterEnded = uploadFinals == 1;
	outcome.requesterResult = uploadFinalResult;
	outcome.reached = uploadHeld;
	outcome.sinkFinishes = sink.finishes;
	outcome.sinkResult = sink.finalResult;
	outcome.conflict = shapeMemory.conflict;
	for (uint32 index = 0; index < shapeMemoryBytes; index++) {
		if (shapeMemory.writes[index] != 0) {
			outcome.wroteNothing = false;
		}
	}

	if (sink.finishes == 1 && sink.finalResult == ResultStatus::ok) {
		outcome.sinkEqualsSource = sink.finalSize == plan.size;
		for (uint32 index = 0; index < plan.size; index++) {
			outcome.sinkEqualsSource = outcome.sinkEqualsSource && shapeMemory.bytes[index] == ModelByte(index);
		}
	}

	return outcome;
}


// The oracle of a seed. The requester ends. A request the bootloader took ends its sink with a finish; a request it did not take leaves the
// window untouched and the requester with an error. An ok transfer holds the source's data, and nothing is written twice with a new value.
void CheckShapeSeed(uint32 seed) {
	RunPlan plan = PlanOf(seed);
	ShapeOutcome outcome = RunShape(plan);
	SIM_EXPECT(outcome.requesterEnded);
	if (outcome.reached) {
		SIM_EXPECT(outcome.sinkFinishes == 1);
	} else {
		SIM_EXPECT(outcome.sinkFinishes == 0);
		SIM_EXPECT(outcome.wroteNothing);
		SIM_EXPECT(outcome.requesterResult != ResultStatus::ok);
	}

	SIM_EXPECT(!outcome.conflict);
	if (outcome.sinkResult == ResultStatus::ok) {
		SIM_EXPECT(outcome.sinkEqualsSource);
	}

	if (outcome.requesterResult == ResultStatus::ok) {
		SIM_EXPECT(outcome.sinkResult == ResultStatus::ok);
	}
}


// Two thousand seeds of the bootloader's shape, over the faulty line.
void TestBootloaderShapeUploads() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		CheckShapeSeed(seed);
	}
}


int main() {
	TestBootloaderShapeUploads();
	return SimFinish("TestVubUploadShape");
}
