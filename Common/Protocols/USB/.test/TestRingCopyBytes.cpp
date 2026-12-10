#include <VHAL.h>
#include <Protocols/USB/Class/Vendor/VendorBulkFunction.h>
#include <Protocols/USB/Device/USBFunction.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>
#include <vector>

// The copy size of the rings is a template parameter, RingCopyBytes: each ring call copies that many bytes in one critical section. A
// function with 512 bytes per copy and 4 KB stages must move the same bytes as the default. The host here writes and reads payloads that
// are larger than the rings and are not whole packets, at high speed and at full speed. The bytes must arrive whole and in order.
//
// The fake context plays the core's part for the test: it records the IN transfers the function starts, and it arms the OUT buffer. The
// test plays the host: it completes each IN transfer and fills each OUT buffer it is given, as TestHighSpeedBulk does.


static_assert(sizeof(VendorBulkFunction<4096, 4096, 64, 8, 512>) == sizeof(VendorBulkFunction<4096, 4096, 64, 8>), "RingCopyBytes changes no RAM");
static_assert(sizeof(VendorBulkFunction<4096, 4096, 64, 1, 512>) == sizeof(VendorBulkFunction<4096, 4096, 64, 1>), "RingCopyBytes changes no RAM");


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestRingCopyBytes.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define RC_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


constexpr uint8 InAddress = 0x81;
constexpr uint8 OutAddress = 0x02;
constexpr std::array<uint8, 1> VendorInterfaces = { 0 };
constexpr std::array<uint8, 2> VendorEndpoints = { InAddress, OutAddress };

// The payloads. Neither is a whole number of 64-byte or 512-byte packets, and each is larger than the 4 KB rings.
constexpr size_t DeviceToHostBytes = 10000;
constexpr size_t HostToDeviceBytes = 9001;
// The device's Write() and Read() calls are not packet-sized, so the rings are entered at odd offsets.
constexpr size_t WriteChunkBytes = 700;
constexpr size_t ReadChunkBytes = 300;
constexpr size_t MaxRounds = 200000;
constexpr size_t MaxInCompletionsPerRound = 64;


class FakeContext : public USBDeviceContext {
public:
	USBSpeed speed;
	// The IN transfer in flight. The test completes it with OnTransferComplete(), as the core does. Its bytes are recorded when it starts,
	// which is the order the host receives them in.
	bool inFlight = false;
	size_t inLength = 0;
	std::vector<uint8> hostReceived;
	// A second IN transfer started while one is in flight would break the one-transfer rule of the engine. It is counted.
	size_t overlapCount = 0;
	// The OUT buffer the function armed. The test writes the host's packet into it and completes it.
	std::span<uint8> outBuffer;
	bool outArmed = false;


	explicit FakeContext(USBSpeed newSpeed)
		: speed(newSpeed) {
	}


	ResultStatus OpenEndpoint(const USBDeviceAdapter::EndpointConfig&) override {
		return ResultStatus::ok;
	}


	ResultStatus CloseEndpoint(uint8) override {
		return ResultStatus::ok;
	}


	ResultStatus StartInTransfer(uint8, std::span<const uint8> data, bool) override {
		if (inFlight) {
			overlapCount++;
		}

		inFlight = true;
		inLength = data.size();
		hostReceived.insert(hostReceived.end(), data.begin(), data.end());
		return ResultStatus::ok;
	}


	ResultStatus StartOutTransfer(uint8, std::span<uint8> buffer) override {
		outBuffer = buffer;
		outArmed = true;
		return ResultStatus::ok;
	}


	ResultStatus Stall(uint8) override {
		return ResultStatus::notSupported;
	}


	ResultStatus ClearStall(uint8) override {
		return ResultStatus::notSupported;
	}


	ResultStatus RemoteWakeup() override {
		return ResultStatus::notSupported;
	}


	ResultStatus ControlSendData(std::span<const uint8>) override {
		return ResultStatus::notSupported;
	}


	ResultStatus ControlReceiveData(std::span<uint8>) override {
		return ResultStatus::notSupported;
	}


	USBSpeed Speed() const override {
		return speed;
	}
};


// The bytes the device sends and the bytes the host sends, so each side can check what it receives.
uint8 DevicePattern(size_t index) {
	return static_cast<uint8>((index * 7U + 3U) & 0xFFU);
}


uint8 HostPattern(size_t index) {
	return static_cast<uint8>((index * 13U + 101U) & 0xFFU);
}


// The host completes the IN transfer in flight, and the function may start the next one at once. Each completion is followed by Process(),
// which fills and starts the stages that are ready.
template<typename Function>
void DeliverIn(Function& function, FakeContext& context) {
	for (size_t completion = 0; completion < MaxInCompletionsPerRound && context.inFlight; completion++) {
		context.inFlight = false;
		function.OnTransferComplete(InAddress, static_cast<uint32>(context.inLength), context);
		function.Process(context);
	}
}


// Runs both directions until the device has written and received every byte. Each round the device writes what the TX ring takes, reads
// what the RX ring holds, and the host completes the IN transfer and sends one OUT packet when the endpoint is armed.
template<typename Function>
void RunSession(Function& function, FakeContext& context, std::vector<uint8>& deviceReceived) {
	size_t deviceWritten = 0;
	size_t hostSent = 0;

	for (size_t round = 0; round < MaxRounds; round++) {
		if (deviceWritten == DeviceToHostBytes && hostSent == HostToDeviceBytes && deviceReceived.size() == HostToDeviceBytes) {
			break;
		}

		if (deviceWritten < DeviceToHostBytes) {
			std::array<uint8, WriteChunkBytes> data{};
			size_t count = std::min<size_t>(WriteChunkBytes, DeviceToHostBytes - deviceWritten);
			for (size_t index = 0; index < count; index++) {
				data[index] = DevicePattern(deviceWritten + index);
			}

			deviceWritten += static_cast<size_t>(function.Write(std::span<const uint8>(data.data(), count)));
		}

		function.Process(context);
		DeliverIn(function, context);

		if (hostSent < HostToDeviceBytes && context.outArmed) {
			size_t count = std::min<size_t>(context.outBuffer.size(), HostToDeviceBytes - hostSent);
			for (size_t index = 0; index < count; index++) {
				context.outBuffer[index] = HostPattern(hostSent + index);
			}

			context.outArmed = false;
			function.OnTransferComplete(OutAddress, static_cast<uint32>(count), context);
			hostSent += count;
		}

		std::array<uint8, ReadChunkBytes> buffer{};
		size_t got = static_cast<size_t>(function.Read(std::span<uint8>(buffer.data(), buffer.size())));
		deviceReceived.insert(deviceReceived.end(), buffer.begin(), buffer.begin() + got);
		function.Process(context);
	}

	RC_EQ(deviceWritten, DeviceToHostBytes);
	RC_EQ(hostSent, HostToDeviceBytes);
}


// The host must have every byte of each direction, in order, with no extra bytes and no transfer that overlapped another.
void CheckSession(const FakeContext& context, const std::vector<uint8>& deviceReceived) {
	RC_EQ(context.hostReceived.size(), DeviceToHostBytes);
	RC_EQ(deviceReceived.size(), HostToDeviceBytes);
	RC_EQ(context.overlapCount, 0);

	size_t hostMismatches = 0;
	for (size_t index = 0; index < context.hostReceived.size() && index < DeviceToHostBytes; index++) {
		if (context.hostReceived[index] != DevicePattern(index)) {
			hostMismatches++;
		}
	}

	size_t deviceMismatches = 0;
	for (size_t index = 0; index < deviceReceived.size() && index < HostToDeviceBytes; index++) {
		if (deviceReceived[index] != HostPattern(index)) {
			deviceMismatches++;
		}
	}

	RC_EQ(hostMismatches, 0);
	RC_EQ(deviceMismatches, 0);
}


// 4 KB IN stages of eight 512-byte packets, one-packet OUT buffers of 512 bytes, and RingCopyBytes 512.
void TestHighSpeedRingCopy512() {
	FakeContext context(USBSpeed::High);
	VendorBulkFunction<4096, 4096, 64, 8, 512> function(VendorInterfaces, VendorEndpoints);
	RC_EQ(function.OnConfigured(context), ResultStatus::ok);
	RC_EQ(context.outBuffer.size(), 512);

	std::vector<uint8> deviceReceived;
	RunSession(function, context, deviceReceived);
	CheckSession(context, deviceReceived);
}


// The same function at full speed: 4 KB IN stages of sixty-four 64-byte packets, one-packet OUT buffers of 64 bytes, and RingCopyBytes 512.
void TestFullSpeedRingCopy512() {
	FakeContext context(USBSpeed::Full);
	VendorBulkFunction<4096, 4096, 64, 1, 512> function(VendorInterfaces, VendorEndpoints);
	RC_EQ(function.OnConfigured(context), ResultStatus::ok);
	RC_EQ(context.outBuffer.size(), 64);

	std::vector<uint8> deviceReceived;
	RunSession(function, context, deviceReceived);
	CheckSession(context, deviceReceived);
}


}


int main() {
	TestHighSpeedRingCopy512();
	TestFullSpeedRingCopy512();

	if (failureCount == 0) {
		std::printf("TestRingCopyBytes: all checks passed\n");
		return 0;
	}

	std::printf("TestRingCopyBytes: %d check(s) failed\n", failureCount);
	return 1;
}
