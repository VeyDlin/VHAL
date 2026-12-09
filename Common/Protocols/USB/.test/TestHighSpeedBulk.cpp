#include <VHAL.h>
#include <Protocols/USB/Class/CDC/CdcAcmFunction.h>
#include <Protocols/USB/Class/Vendor/VendorBulkFunction.h>
#include <Protocols/USB/Class/Vendor/VendorBulkStreamFunction.h>
#include <Protocols/USB/Device/USBFunction.h>
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>

// The bulk engine at high speed. The packets are 512 bytes when the device enumerated at high speed, and 64 bytes at full speed. A
// stage is PacketsPerTransfer units of 64 bytes, so at high speed a transfer is PacketsPerTransfer / 8 packets, and a session whose
// stages are not whole 512-byte packets is refused with notSupported.
//
// The fake context reports the speed it is given and records what the function asks of it: the endpoints it opens, the IN transfers it
// starts and the OUT buffer it arms. Nothing completes by itself. A test completes a transfer with the function's OnTransferComplete(),
// as the core does.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestHighSpeedBulk.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define HS_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


constexpr uint8 InAddress = 0x81;
constexpr uint8 OutAddress = 0x02;
constexpr uint8 NotifyAddress = 0x83;
constexpr size_t MaxRecords = 8;
constexpr uint16 FullSpeedPacket = 64;
constexpr uint16 HighSpeedPacket = 512;

constexpr std::array<uint8, 1> VendorInterfaces = { 0 };
constexpr std::array<uint8, 2> VendorEndpoints = { InAddress, OutAddress };
constexpr std::array<uint8, 2> CdcInterfaces = { 0, 1 };
constexpr std::array<uint8, 3> CdcEndpoints = { NotifyAddress, InAddress, OutAddress };


class FakeContext : public USBDeviceContext {
public:
	struct Open {
		uint8 address = 0;
		uint16 maxPacketSize = 0;
		bool doubleBuffer = false;
	};


	struct InTransfer {
		uint8 address = 0;
		size_t length = 0;
		bool zeroLength = false;
	};


	USBSpeed speed;
	std::array<Open, MaxRecords> opens{};
	size_t openCount = 0;
	std::array<uint8, MaxRecords> closes{};
	size_t closeCount = 0;
	std::array<InTransfer, MaxRecords> inTransfers{};
	size_t inCount = 0;
	// The OUT buffer of the last arm, and the number of arms. The test writes into the buffer to stand for the host's packet.
	std::span<uint8> outBuffer;
	size_t outArmCount = 0;


	explicit FakeContext(USBSpeed newSpeed)
		: speed(newSpeed) {
	}


	ResultStatus OpenEndpoint(const USBDeviceAdapter::EndpointConfig& config) override {
		if (openCount < MaxRecords) {
			opens[openCount] = Open{ config.address, config.maxPacketSize, config.doubleBuffer };
		}

		openCount++;
		return ResultStatus::ok;
	}


	ResultStatus CloseEndpoint(uint8 address) override {
		if (closeCount < MaxRecords) {
			closes[closeCount] = address;
		}

		closeCount++;
		return ResultStatus::ok;
	}


	ResultStatus StartInTransfer(uint8 address, std::span<const uint8> data, bool sendZeroLengthPacket) override {
		if (inCount < MaxRecords) {
			inTransfers[inCount] = InTransfer{ address, data.size(), sendZeroLengthPacket };
		}

		inCount++;
		return ResultStatus::ok;
	}


	ResultStatus StartOutTransfer(uint8, std::span<uint8> buffer) override {
		outBuffer = buffer;
		outArmCount++;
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


uint8 Pattern(size_t index) {
	return static_cast<uint8>((index * 7U + 3U) & 0xFFU);
}


// Fills the TX ring of a function with length bytes of the pattern.
template<typename Function>
void FillTx(Function& function, size_t length) {
	std::array<uint8, 1024> data{};
	for (size_t index = 0; index < length; index++) {
		data[index] = Pattern(index);
	}

	HS_EQ(function.Write(std::span<const uint8>(data.data(), length)), length);
}


// The vendor bulk function opens both endpoints at the packet size of the speed: single-buffered first, then upgraded.
void TestVendorOpensAtSpeedPacketSize() {
	FakeContext highContext(USBSpeed::High);
	VendorBulkFunction<4096, 4096, 16, 8> highFunction(VendorInterfaces, VendorEndpoints);
	HS_EQ(highFunction.OnConfigured(highContext), ResultStatus::ok);
	HS_EQ(highContext.openCount, 4);
	for (size_t index = 0; index < highContext.openCount && index < MaxRecords; index++) {
		HS_EQ(highContext.opens[index].maxPacketSize, HighSpeedPacket);
	}

	HS_EQ(highContext.opens[3].address, OutAddress);
	HS_EQ(highContext.opens[3].doubleBuffer, true);

	FakeContext fullContext(USBSpeed::Full);
	VendorBulkFunction<4096, 4096, 2, 1> fullFunction(VendorInterfaces, VendorEndpoints);
	HS_EQ(fullFunction.OnConfigured(fullContext), ResultStatus::ok);
	HS_EQ(fullContext.openCount, 4);
	for (size_t index = 0; index < fullContext.openCount && index < MaxRecords; index++) {
		HS_EQ(fullContext.opens[index].maxPacketSize, FullSpeedPacket);
	}
}


// A 1024-byte stage, PacketsPerTransfer 16, goes out as one IN transfer of 1024 bytes, which is two high-speed packets.
void TestThousandTwentyFourByteStageIsOneTransfer() {
	FakeContext context(USBSpeed::High);
	VendorBulkFunction<4096, 4096, 16, 8> function(VendorInterfaces, VendorEndpoints);
	HS_EQ(function.OnConfigured(context), ResultStatus::ok);

	FillTx(function, 1024);
	function.Process(context);

	HS_EQ(context.inCount, 1);
	HS_EQ(context.inTransfers[0].address, InAddress);
	HS_EQ(context.inTransfers[0].length, 1024);
}


// The zero-length-packet rule at 512: a whole number of high-speed packets with nothing behind it ends with a zero-length packet. A count
// that is not a whole number of packets, 64 bytes here, ends with its short packet and gets no zero-length packet.
void TestZeroLengthPacketAtHighSpeed() {
	FakeContext wholeContext(USBSpeed::High);
	VendorBulkFunction<4096, 4096, 8, 8> wholeFunction(VendorInterfaces, VendorEndpoints);
	HS_EQ(wholeFunction.OnConfigured(wholeContext), ResultStatus::ok);
	FillTx(wholeFunction, 512);
	wholeFunction.Process(wholeContext);
	HS_EQ(wholeContext.inCount, 1);
	HS_EQ(wholeContext.inTransfers[0].length, 512);
	HS_EQ(wholeContext.inTransfers[0].zeroLength, true);

	FakeContext shortContext(USBSpeed::High);
	VendorBulkFunction<4096, 4096, 8, 8> shortFunction(VendorInterfaces, VendorEndpoints);
	HS_EQ(shortFunction.OnConfigured(shortContext), ResultStatus::ok);
	FillTx(shortFunction, 64);
	shortFunction.Process(shortContext);
	HS_EQ(shortContext.inCount, 1);
	HS_EQ(shortContext.inTransfers[0].length, 64);
	HS_EQ(shortContext.inTransfers[0].zeroLength, false);
}


// The same rule at full speed is unchanged: a 64-byte stage with nothing behind it ends with a zero-length packet.
void TestZeroLengthPacketAtFullSpeed() {
	FakeContext context(USBSpeed::Full);
	VendorBulkFunction<4096, 4096, 2, 1> function(VendorInterfaces, VendorEndpoints);
	HS_EQ(function.OnConfigured(context), ResultStatus::ok);
	FillTx(function, 64);
	function.Process(context);
	HS_EQ(context.inCount, 1);
	HS_EQ(context.inTransfers[0].length, 64);
	HS_EQ(context.inTransfers[0].zeroLength, true);
}


// The OUT transfer is one 512-byte buffer. A host packet of 512 bytes fills it, the transfer completes, and Read() returns the bytes.
void TestOutReceivesHighSpeedPackets() {
	FakeContext context(USBSpeed::High);
	VendorBulkFunction<4096, 4096, 8, 8> function(VendorInterfaces, VendorEndpoints);
	HS_EQ(function.OnConfigured(context), ResultStatus::ok);
	HS_EQ(context.outBuffer.size(), HighSpeedPacket);

	for (size_t index = 0; index < HighSpeedPacket; index++) {
		context.outBuffer[index] = Pattern(index);
	}

	function.OnTransferComplete(OutAddress, HighSpeedPacket, context);

	std::array<uint8, HighSpeedPacket> received{};
	HS_EQ(function.Read(received), HighSpeedPacket);
	for (size_t index = 0; index < HighSpeedPacket; index++) {
		HS_EQ(received[index], Pattern(index));
	}

	// The buffer is armed again for the next packet.
	HS_EQ(context.outArmCount >= 2, true);
}


// A stage that does not hold whole 512-byte packets refuses the session with notSupported before any endpoint is opened. The three
// cases are an IN stage of 128 bytes, an OUT stage of 64 bytes and an IN stage of 768 bytes.
void TestStagesNotWholePacketsRefusedAtHighSpeed() {
	FakeContext shortInContext(USBSpeed::High);
	VendorBulkFunction<4096, 4096, 2, 8> shortIn(VendorInterfaces, VendorEndpoints);
	HS_EQ(shortIn.OnConfigured(shortInContext), ResultStatus::notSupported);
	HS_EQ(shortInContext.openCount, 0);
	HS_EQ(shortIn.IsConfigured(), false);

	FakeContext shortOutContext(USBSpeed::High);
	VendorBulkFunction<4096, 4096, 8, 1> shortOut(VendorInterfaces, VendorEndpoints);
	HS_EQ(shortOut.OnConfigured(shortOutContext), ResultStatus::notSupported);
	HS_EQ(shortOutContext.openCount, 0);
	HS_EQ(shortOut.IsConfigured(), false);

	FakeContext oddInContext(USBSpeed::High);
	VendorBulkFunction<4096, 4096, 12, 8> oddIn(VendorInterfaces, VendorEndpoints);
	HS_EQ(oddIn.OnConfigured(oddInContext), ResultStatus::notSupported);
	HS_EQ(oddInContext.openCount, 0);
}


// The stream function's OUT buffer is one 64-byte packet, so it is refused at high speed and keeps its RAM. At full speed it is accepted.
void TestStreamRefusedAtHighSpeed() {
	FakeContext highContext(USBSpeed::High);
	VendorBulkStreamFunction<8> highStream(VendorInterfaces, VendorEndpoints);
	HS_EQ(highStream.OnConfigured(highContext), ResultStatus::notSupported);
	HS_EQ(highContext.openCount, 0);

	FakeContext fullContext(USBSpeed::Full);
	VendorBulkStreamFunction<8> fullStream(VendorInterfaces, VendorEndpoints);
	HS_EQ(fullStream.OnConfigured(fullContext), ResultStatus::ok);
}


// The CDC-ACM data interface keeps a 64-byte OUT buffer, so it is refused at high speed. The notification endpoint it opened first is
// closed again, so the refusal leaves nothing open.
void TestCdcAcmRefusedAtHighSpeed() {
	FakeContext highContext(USBSpeed::High);
	CdcAcmFunction<4096, 4096, 8> highCdc(CdcInterfaces, CdcEndpoints);
	HS_EQ(highCdc.OnConfigured(highContext), ResultStatus::notSupported);
	HS_EQ(highContext.closeCount, 1);
	HS_EQ(highContext.closes[0], NotifyAddress);
	HS_EQ(highCdc.IsConfigured(), false);

	FakeContext fullContext(USBSpeed::Full);
	CdcAcmFunction<4096, 4096, 8> fullCdc(CdcInterfaces, CdcEndpoints);
	HS_EQ(fullCdc.OnConfigured(fullContext), ResultStatus::ok);
	for (size_t index = 0; index < fullContext.openCount && index < MaxRecords; index++) {
		if (fullContext.opens[index].address == NotifyAddress) {
			HS_EQ(fullContext.opens[index].maxPacketSize, 16);
		} else {
			HS_EQ(fullContext.opens[index].maxPacketSize, FullSpeedPacket);
		}
	}
}


}


int main() {
	TestVendorOpensAtSpeedPacketSize();
	TestThousandTwentyFourByteStageIsOneTransfer();
	TestZeroLengthPacketAtHighSpeed();
	TestZeroLengthPacketAtFullSpeed();
	TestOutReceivesHighSpeedPackets();
	TestStagesNotWholePacketsRefusedAtHighSpeed();
	TestStreamRefusedAtHighSpeed();
	TestCdcAcmRefusedAtHighSpeed();

	if (failureCount == 0) {
		std::printf("TestHighSpeedBulk: all checks passed\n");
		return 0;
	}

	std::printf("TestHighSpeedBulk: %d check(s) failed\n", failureCount);
	return 1;
}
