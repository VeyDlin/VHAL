#include <Utilities/Data/RegisterMap/BitField.h>
#include <Utilities/Data/RegisterMap/RegisterDescriptor.h>
#include <Utilities/Data/RegisterMap/RegisterImage.h>
#include "FakeBus.h"
#include "SimCheck.h"
#include <array>
#include <cstdio>
#include <span>


// The image of section 5: a zero-initialised RAM copy of a register set, typed get and set, loaded and dirty bits, bursts in
// address order, a skip of read-to-clear registers, and a type-erased view for the script.
//
// The expected values and the expected transactions are hand-computed from the register list below.


constexpr auto Config = RegisterDescriptor<uint8>(0x68, 0x1A).ReadWrite();
constexpr auto IntStatus = RegisterDescriptor<uint8>(0x68, 0x1D).ReadWrite().ReadClears();
constexpr auto Accel = RegisterDescriptor<uint8>(0x68, 0x3B).ReadWrite();
constexpr auto AccelX = RegisterDescriptor<uint16>(0x68, 0x3C).ReadWrite();
constexpr auto PwrMgmt1 = RegisterDescriptor<uint8>(0x68, 0x6B).ReadWrite();
constexpr auto WhoAmI = RegisterDescriptor<uint8>(0x68, 0x75).ReadOnly();

constexpr auto GyroDlpf = BitField<3>(Config, 0);


using Image = RegisterImage<Config, IntStatus, Accel, AccelX, PwrMgmt1, WhoAmI>;


// The value bytes are 1 + 1 + 1 + 2 + 1 + 1 = 7. The two bitmaps are one byte each, and the alignment of the 16-bit value can add
// one byte. The layout is therefore at most 10 bytes of RAM.
static_assert(Image::count == 6);
static_assert(Image::byteCount == 7);
static_assert(sizeof(Image) <= 10);


// A register that does not fit its field is outOfRange and the image does not change. The other bits of a zero-initialised image
// stay zero after a field set.
void TestSetField() {
	Image image{};

	SimCheck(image.Set<GyroDlpf>(5) == ResultStatus::ok);
	SimCheck(image.Get<Config>() == 0x05);
	SimCheck(image.Get<GyroDlpf>() == 5);

	SimCheck(image.Set<GyroDlpf>(8) == ResultStatus::outOfRange);
	SimCheck(image.Get<Config>() == 0x05);

	SimCheck(image.Set<Config>(0xA8) == ResultStatus::ok);
	SimCheck(image.Set<GyroDlpf>(5) == ResultStatus::ok);
	SimCheck(image.Get<Config>() == 0xAD);
}


// A whole register set is stored in the register's value type; a 16-bit value is read back as it was written.
void TestSetRegister() {
	Image image{};

	SimCheck(image.Set<AccelX>(0x1234) == ResultStatus::ok);
	SimCheck(image.Get<AccelX>() == 0x1234);
	SimCheck(image.Get<Accel>() == 0);
}


// Load reads the readable, non-read-to-clear registers as four runs in address order: Config at 0x1A, Accel and AccelX at
// 0x3B-0x3D, PwrMgmt1 at 0x6B, WhoAmI at 0x75. IntStatus at 0x1D is skipped.
void TestLoad() {
	FakeRegisterBus bus;
	bus.memory[0x1A] = 0x11;
	bus.memory[0x1D] = 0x22;
	bus.memory[0x3B] = 0x33;
	bus.memory[0x3C] = 0x44;
	bus.memory[0x3D] = 0x55;
	bus.memory[0x6B] = 0x66;
	bus.memory[0x75] = 0x68;
	Image image{};

	RegisterFailure failure = image.Load(bus);
	SimCheck(failure.status == ResultStatus::ok);
	SimCheck(failure.index == Image::count);

	SimCheck(bus.log.size() == 4);
	SimCheck(bus.log[0].where.address == 0x1A && bus.log[0].bytes.size() == 1);
	SimCheck(bus.log[1].where.address == 0x3B && bus.log[1].bytes.size() == 3);
	SimCheck(bus.log[2].where.address == 0x6B && bus.log[2].bytes.size() == 1);
	SimCheck(bus.log[3].where.address == 0x75 && bus.log[3].bytes.size() == 1);

	SimCheck(image.Get<Config>() == 0x11);
	SimCheck(image.Get<IntStatus>() == 0);
	SimCheck(image.Get<Accel>() == 0x33);
	SimCheck(image.Get<AccelX>() == 0x4455);
	SimCheck(image.Get<PwrMgmt1>() == 0x66);
	SimCheck(image.Get<WhoAmI>() == 0x68);
}


// Store writes the dirty registers in address order. Accel and AccelX are adjacent and dirty, so they are one 3-byte burst. A
// second store after a success writes nothing.
void TestStore() {
	FakeRegisterBus bus;
	bus.memory[0x1D] = 0x22;
	bus.memory[0x75] = 0x68;
	Image image{};

	SimCheck(image.Set<Config>(0x03) == ResultStatus::ok);
	SimCheck(image.Set<Accel>(0x77) == ResultStatus::ok);
	SimCheck(image.Set<AccelX>(0x2233) == ResultStatus::ok);
	SimCheck(image.Set<PwrMgmt1>(0x01) == ResultStatus::ok);

	RegisterFailure failure = image.Store(bus);
	SimCheck(failure.status == ResultStatus::ok);
	SimCheck(failure.index == Image::count);

	SimCheck(bus.log.size() == 3);
	SimCheck(bus.log[0].where.address == 0x1A && bus.log[0].bytes.size() == 1);
	SimCheck(bus.log[1].where.address == 0x3B && bus.log[1].bytes.size() == 3);
	SimCheck(bus.log[2].where.address == 0x6B && bus.log[2].bytes.size() == 1);

	SimCheck(bus.memory[0x1A] == 0x03);
	SimCheck(bus.memory[0x3B] == 0x77);
	SimCheck(bus.memory[0x3C] == 0x22);
	SimCheck(bus.memory[0x3D] == 0x33);
	SimCheck(bus.memory[0x6B] == 0x01);
	SimCheck(bus.memory[0x1D] == 0x22);
	SimCheck(bus.memory[0x75] == 0x68);

	std::size_t calls = bus.log.size();
	SimCheck(image.Store(bus).status == ResultStatus::ok);
	SimCheck(bus.log.size() == calls);
}


// A clean register between two dirty ones breaks the run; the two dirty registers are two writes, not one.
void TestStoreBreaksAtClean() {
	constexpr auto First = RegisterDescriptor<uint8>(0x68, 0x20).ReadWrite();
	constexpr auto Second = RegisterDescriptor<uint8>(0x68, 0x21).ReadWrite();
	constexpr auto Third = RegisterDescriptor<uint8>(0x68, 0x22).ReadWrite();
	RegisterImage<First, Second, Third> image{};
	FakeRegisterBus bus;

	SimCheck(image.Set<First>(0x01) == ResultStatus::ok);
	SimCheck(image.Set<Third>(0x03) == ResultStatus::ok);
	SimCheck(image.Store(bus).status == ResultStatus::ok);

	SimCheck(bus.log.size() == 2);
	SimCheck(bus.log[0].where.address == 0x20 && bus.log[0].bytes.size() == 1);
	SimCheck(bus.log[1].where.address == 0x22 && bus.log[1].bytes.size() == 1);
	SimCheck(bus.memory[0x21] == 0);
}


// Verify reads the loaded runs and compares each loaded register. A changed byte is writeError with the register's declaration
// index. A register that was never loaded is skipped, and a register that was never stored or loaded makes no bus call.
void TestVerify() {
	FakeRegisterBus bus;
	bus.memory[0x1A] = 0x11;
	bus.memory[0x3B] = 0x33;
	bus.memory[0x3C] = 0x44;
	bus.memory[0x3D] = 0x55;
	bus.memory[0x6B] = 0x66;
	bus.memory[0x75] = 0x68;
	Image image{};

	RegisterFailure loaded = image.Load(bus);
	SimCheck(loaded.status == ResultStatus::ok);
	SimCheck(image.Verify(bus).status == ResultStatus::ok);

	bus.memory[0x3C] = 0x99;
	RegisterFailure mismatch = image.Verify(bus);
	SimCheck(mismatch.status == ResultStatus::writeError);
	SimCheck(mismatch.index == 3);

	Image fresh{};
	std::size_t calls = bus.log.size();
	SimCheck(fresh.Verify(bus).status == ResultStatus::ok);
	SimCheck(bus.log.size() == calls);
}


// Load and Verify report the status of the failing run, with the declaration index of its first register.
void TestBusFailure() {
	FakeRegisterBus bus;
	bus.failWith = ResultStatus::busy;
	Image image{};

	RegisterFailure failure = image.Load(bus);
	SimCheck(failure.status == ResultStatus::busy);
	SimCheck(failure.index == 0);
}


// The view gives the interpreter a value by slot and an image run by index. A slot is read in the descriptor's wire order; a run
// writes the bytes back in that order. Bad slots and runs are refused.
void TestView() {
	FakeRegisterBus bus;
	bus.memory[0x3B] = 0x33;
	bus.memory[0x3C] = 0x44;
	bus.memory[0x3D] = 0x55;
	Image image{};
	SimCheck(image.Load(bus).status == ResultStatus::ok);

	std::array<uint8, 2> slot{};
	std::array<uint8, 4> scratch{};
	RegisterImageView view = image.View(scratch);
	SimCheck(view.buffer.data() == scratch.data());
	SimCheck(view.readSlot(view.context, 3, slot) == 2);
	SimCheck(slot[0] == 0x44 && slot[1] == 0x55);

	std::array<uint8, 3> run{ 0x01, 0x02, 0x03 };
	SimCheck(view.writeRun(view.context, 1, run) == ResultStatus::ok);
	SimCheck(image.Get<Accel>() == 0x01);
	SimCheck(image.Get<AccelX>() == 0x0203);

	SimCheck(view.readSlot(view.context, 99, slot) == 0);
	SimCheck(view.writeRun(view.context, 99, run) == ResultStatus::invalidParameter);
	std::array<uint8, 2> shortRun{ 0x01, 0x02 };
	SimCheck(view.writeRun(view.context, 1, shortRun) == ResultStatus::invalidParameter);
}


// A little-endian register is written to the wire low byte first.
void TestLittleEndian() {
	constexpr auto Little = RegisterDescriptor<uint16>(0x68, 0x10).Order(ByteOrder::little).ReadWrite();
	RegisterImage<Little> image{};
	FakeRegisterBus bus;

	SimCheck(image.Set<Little>(0x1234) == ResultStatus::ok);
	SimCheck(image.Store(bus).status == ResultStatus::ok);
	SimCheck(bus.log.size() == 1);
	SimCheck(bus.memory[0x10] == 0x34 && bus.memory[0x11] == 0x12);

	std::array<uint8, 2> slot{};
	RegisterImageView view = image.View();
	SimCheck(view.readSlot(view.context, 0, slot) == 2);
	SimCheck(slot[0] == 0x34 && slot[1] == 0x12);
}


int main() {
	TestSetField();
	TestSetRegister();
	TestLoad();
	TestStore();
	TestStoreBreaksAtClean();
	TestVerify();
	TestBusFailure();
	TestView();
	TestLittleEndian();

	if (simFailures != 0) {
		std::printf("TestRegisterImage: %d check(s) failed\n", simFailures);
		return 1;
	}

	std::printf("TestRegisterImage: every check holds\n");
	return 0;
}
