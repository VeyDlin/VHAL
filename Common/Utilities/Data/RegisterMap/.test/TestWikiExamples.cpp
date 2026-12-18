#include <Utilities/Data/RegisterMap/BitField.h>
#include <Utilities/Data/RegisterMap/RegisterAccess.h>
#include <Utilities/Data/RegisterMap/RegisterBus.h>
#include <Utilities/Data/RegisterMap/RegisterFailure.h>
#include <Utilities/Data/RegisterMap/RegisterImage.h>
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>
#include <Utilities/Data/RegisterMap/RegisterSet.h>
#include <Utilities/Data/RegisterMap/RegisterView.h>
#include <Utilities/Result/Result.h>
#include "FakeBus.h"
#include "SimCheck.h"
#include <array>
#include <cstdio>
#include <span>


// The snippets of the RegisterMap wiki pages, each in its own namespace, so they compile as written. A check follows each
// snippet where its result is known.


namespace DescriptorPage {
	constexpr auto ChargeControl = RegisterDescriptor<uint8>(0x09, 0x01).ReadWrite();
	constexpr auto Measured = RegisterDescriptor<uint16>(0x68, 0x3B)
		.AddressWidth(2)
		.Order(ByteOrder::little)
		.Table(RegisterTable::Input)
		.ReadOnly();
	constexpr std::array<uint8, 2> packed = ByteConverter::ToBytes<uint16, ByteOrder::big>(0x1234);
	static_assert(packed[0] == 0x12);
	static_assert(Measured.Ref().addressWidth == 2);
	static_assert(ChargeControl.ByteCount() == 1);
	constexpr auto IntStatus = RegisterDescriptor<uint8>(0x68, 0x1D).ReadOnly().ReadClears();
	static_assert(IntStatus.readClears);
}


namespace AccessPage {
	constexpr auto ChargeControl = RegisterDescriptor<uint8>(0x09, 0x01).ReadWrite();
	constexpr auto ChargeDisable = BitField<1>(ChargeControl, 3);


	void Run(FakeRegisterBus& bus) {
		bus.memory[0x01] = 0xFF;
		Result<uint8> value = Read<ChargeControl>(bus);
		SimCheck(value.IsOk());
		SimCheck(value.Value() == 0xFF);

		Write<ChargeControl>(bus, 0x00);
		SimCheck(bus.memory[0x01] == 0x00);

		bus.memory[0x01] = 0xFF;
		Modify<ChargeDisable>(bus, true);
		SimCheck(bus.memory[0x01] == 0xFF);
	}
}


namespace BitFieldPage {
	constexpr auto ChargeControl = RegisterDescriptor<uint8>(0x09, 0x01).ReadWrite();
	constexpr auto ChargeDisable = BitField<1>(ChargeControl, 3);
	constexpr auto Mode = BitField<2>(ChargeControl, 5);


	void Run(FakeRegisterBus& bus) {
		bus.memory[0x01] = 0x00;
		Modify<ChargeDisable>(bus, true);
		SimCheck(bus.memory[0x01] == 0x08);

		Modify<Mode>(bus, 2);
		SimCheck(bus.memory[0x01] == 0x48);
	}
}


namespace SetPage {
	constexpr auto ChargeControl = RegisterDescriptor<uint8>(0x09, 0x01).ReadWrite();
	constexpr auto ChargeStatus = RegisterDescriptor<uint8>(0x09, 0x02).ReadOnly();


	constexpr RegisterSet<ChargeControl, ChargeStatus> board{};
	static_assert(board.count == 2);
}


namespace ViewPage {
	uint16 setpoint = 0;
	bool relayState = false;


	bool CheckSetpoint(uint16 value) {
		return value <= 100;
	}


	uint16 ReadChipTemperature() {
		return 215;
	}


	using Table = RegisterView<+[] {
		return RegisterViewBuilder()
			.HoldingRegisters(0x0000, Variable(&setpoint, &CheckSetpoint))
			.InputRegisters(0x0010, Computed(&ReadChipTemperature))
			.Coils(0x0000, Variable(&relayState));
	}>;


	static_assert(Table::checked);


	void Run() {
		std::array<uint16, 1> words{};
		ResultStatus status = Table::ReadWords(RegisterTable::Holding, 0x0000, words);
		SimCheck(status == ResultStatus::ok);

		std::array<uint16, 1> newValue{ 42 };
		status = Table::WriteWords(RegisterTable::Holding, 0x0000, newValue);
		SimCheck(status == ResultStatus::ok);
		SimCheck(setpoint == 42);

		std::array<bool, 1> coils{ true };
		status = Table::WriteBits(RegisterTable::Coil, 0x0000, coils);
		SimCheck(status == ResultStatus::ok);
		SimCheck(relayState);

		std::array<bool, 1> readBack{ false };
		status = Table::ReadBits(RegisterTable::Coil, 0x0000, readBack);
		SimCheck(status == ResultStatus::ok);
		SimCheck(readBack[0]);
	}
}


namespace BusPage {
	static_assert(RegisterBus<FakeRegisterBus>);
}


namespace ImagePage {
	constexpr auto Config = RegisterDescriptor<uint8>(0x68, 0x1A).ReadWrite();
	constexpr auto GyroDlpf = BitField<3>(Config, 0);
	using Image = RegisterImage<Config>;


	void Run(FakeRegisterBus& bus) {
		Image image{};
		ResultStatus ok = image.Set<GyroDlpf>(3);
		SimCheck(ok == ResultStatus::ok);
		SimCheck(image.Get<Config>() == 0x03);
		ResultStatus bad = image.Set<GyroDlpf>(8);
		SimCheck(bad == ResultStatus::outOfRange);
		SimCheck(image.Get<Config>() == 0x03);
		ResultStatus whole = image.Set<Config>(0x05);
		SimCheck(whole == ResultStatus::ok);

		bus.memory[0x1A] = 0x00;
		RegisterFailure loaded = image.Load(bus);
		SimCheck(loaded.status == ResultStatus::ok);
		SimCheck(image.Get<Config>() == 0x00);

		SimCheck(image.Set<Config>(0x07) == ResultStatus::ok);
		RegisterFailure stored = image.Store(bus);
		SimCheck(stored.status == ResultStatus::ok);
		SimCheck(bus.memory[0x1A] == 0x07);
		RegisterFailure verified = image.Verify(bus);
		SimCheck(verified.status == ResultStatus::ok);

		std::array<uint8, 8> scratch{};
		RegisterImageView view = image.View(scratch);
		uint8 slot[2] = {};
		uint8 width = view.readSlot(view.context, 0, std::span<uint8>(slot, 1));
		SimCheck(width == 1 && slot[0] == 0x07);
		uint8 run[1] = { 0x01 };
		SimCheck(view.writeRun(view.context, 0, std::span<const uint8>(run, 1)) == ResultStatus::ok);
		SimCheck(image.Get<Config>() == 0x01);
	}
}


namespace ScriptPage {
	constexpr RegisterScript<41> Camera = RawScript<0x3C, 16, 8>()
		.Pairs({
			{ 0x0103, 0x01 },
			{ 0x0100, 0x00 },
			{ 0x3008, 0x82 },
			{ 0x3103, 0x11 },
			{ 0x3017, 0xFF }
		})
		.Delay(10)
		.Pairs({
			{ 0x3018, 0xFF },
			{ 0x3034, 0x1A },
			{ 0x3035, 0x21 },
			{ 0x3036, 0x69 },
			{ 0x3037, 0x13 }
		})
		.Build();

	constexpr uint16 VendorOps = (1u << 9) | (1u << 4);
	static_assert(OpsOf(Camera) == VendorOps);

	constexpr auto Config = RegisterDescriptor<uint8>(0x68, 0x1A).ReadWrite();
	constexpr RegisterScript<7> Init = ScriptBuilder<0x68, RegisterTable::Holding>()
		.Write<Config>(0x03)
		.Build();
	static_assert(Init.size == 7);
}


namespace I2cPlacementPage {
	enum class Value : uint16 {
		setpoint = 0x0010,
		temperature = 0x0011,
		state = 0x0012
	};


	using Sensor = RegisterMapDescription<+[] {
		return RegisterMapBuilder()
			.Entry<Value::setpoint, uint16>().I2c(0x0010)
			.Entry<Value::temperature, int16>().ReadOnly().Modbus(RegisterTable::Input, 0x0011).I2c(0x0012)
			.Entry<Value::state, uint8>().ReadOnly();
	}>;


	static_assert(Sensor::Find<Value::setpoint>().i2c.hasI2c);
	static_assert(Sensor::Find<Value::setpoint>().i2c.address == 0x0010);
	static_assert(!Sensor::Find<Value::state>().i2c.hasI2c);
}


namespace FailurePage {
	constexpr RegisterFailure pass{ 3, 0, ResultStatus::ok };
	static_assert(pass.index == 3);
	static_assert(pass.pair == 0);
	static_assert(pass.status == ResultStatus::ok);
}


int main() {
	FakeRegisterBus bus;
	AccessPage::Run(bus);
	BitFieldPage::Run(bus);
	ViewPage::Run();
	ImagePage::Run(bus);

	if (simFailures != 0) {
		std::printf("TestWikiExamples: %d check(s) failed\n", simFailures);
		return 1;
	}

	std::printf("TestWikiExamples: every snippet compiled and checked\n");
	return 0;
}
