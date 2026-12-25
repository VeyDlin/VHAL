#pragma once
#include <array>
#include <cstddef>
#include <span>
#include <Adapter/Utilities/UsbTypes.h>
#include <Protocols/Usb/Descriptor/Builder/UsbBuilderBuffer.h>
#include <Utilities/CompileTime/BuilderFunction.h>
#include <Utilities/Data/ByteConverter.h>


// Report descriptor of a HID interface, built at compile time with the same technique as the device descriptors. The chain is
// written in a captureless lambda and the items are encoded in the shortest form HID 1.11 section 6.2.2.2 allows, with one
// exception: every item with a value carries at least one data byte, so a value of 0 is one byte of 0. HID 1.11 allows the
// zero-size form (bSize 0), but Windows' HID parser rejects it: on the first hardware run both HID interfaces failed to start
// (keyboard 0xC000001D, mouse 0xC00000B9 STATUS_COULD_NOT_INTERPRET) on the items that had no data byte. Only End Collection has
// no data. The logical and physical
// ranges are signed.
//
//   using KeyboardReport = UsbHidReportDescriptor<+[] { return UsbHidReportBuilder::BootKeyboard(); }>;
//
// KeyboardReport::Info is what the HID class builder and the HID function take. Rules that are violated are compile errors with
// their message: unbalanced collections, report ID 0, reports with and without IDs in one descriptor, a report whose bits are not
// a whole number of bytes, and a report longer than 64 bytes (one full-speed packet).


// Type of a report: the wire value of the report type in GET_REPORT and SET_REPORT (the high byte of wValue).
enum class UsbHidReportType : uint8 {
	Input = 1,
	Output = 2,
	Feature = 3
};


// Kinds of collection (HID 1.11 section 6.2.2.6). Vendor kinds are 0x80 to 0xFF and are given as a cast.
enum class UsbHidCollection : uint8 {
	Physical = 0x00,
	Application = 0x01,
	Logical = 0x02,
	Report = 0x03,
	NamedArray = 0x04,
	UsageSwitch = 0x05,
	UsageModifier = 0x06
};


// Flag bits of Input, Output and Feature (HID 1.11 section 6.2.2.4). Each pair is one bit: the zero value is the first name.
struct UsbHidFlags {
	static constexpr uint16 Data = 0x0000;
	static constexpr uint16 Constant = 0x0001;
	static constexpr uint16 ArrayFlag = 0x0000;
	static constexpr uint16 Variable = 0x0002;
	static constexpr uint16 Absolute = 0x0000;
	static constexpr uint16 Relative = 0x0004;
	static constexpr uint16 NoWrap = 0x0000;
	static constexpr uint16 Wrap = 0x0008;
	static constexpr uint16 Linear = 0x0000;
	static constexpr uint16 NonLinear = 0x0010;
	static constexpr uint16 Preferred = 0x0000;
	static constexpr uint16 NoPreferred = 0x0020;
	static constexpr uint16 NoNullPosition = 0x0000;
	static constexpr uint16 NullState = 0x0040;
	static constexpr uint16 NonVolatile = 0x0000;
	static constexpr uint16 Volatile = 0x0080;
	static constexpr uint16 BitField = 0x0000;
	static constexpr uint16 BufferedBytes = 0x0100;
};


// One report of the descriptor: its type, its ID (0 when the descriptor has no IDs) and its length on the wire, including the
// report ID byte when the descriptor uses IDs.
struct UsbHidReportEntry {
	UsbHidReportType type = UsbHidReportType::Input;
	uint8 reportId = 0;
	std::size_t length = 0;
};


constexpr std::size_t usbHidMaxReportLength = 64;
constexpr std::size_t usbHidMaxReports = 16;


// The reports of a descriptor with their lengths, and the descriptor bytes. The builder computes it, so the function and the
// class builder that wrote the descriptor agree on every size. A report that is not in the table has length 0.
struct UsbHidReportInfo {
	std::span<const uint8> descriptor;
	std::array<UsbHidReportEntry, usbHidMaxReports> reports{};
	std::size_t reportCount = 0;


	constexpr std::size_t Length(UsbHidReportType type, uint8 reportId) const {
		for (std::size_t index = 0; index < reportCount; index++) {
			const UsbHidReportEntry& entry = reports[index];
			if (entry.type == type && entry.reportId == reportId) {
				return entry.length;
			}
		}

		return 0;
	}


	constexpr std::size_t InputLength(uint8 reportId) const {
		return Length(UsbHidReportType::Input, reportId);
	}


	constexpr std::size_t OutputLength(uint8 reportId) const {
		return Length(UsbHidReportType::Output, reportId);
	}


	constexpr std::size_t FeatureLength(uint8 reportId) const {
		return Length(UsbHidReportType::Feature, reportId);
	}


	// The largest report of one type, including its ID byte. 0 when the descriptor has none of that type.
	constexpr std::size_t MaxLength(UsbHidReportType type) const {
		std::size_t largest = 0;
		for (std::size_t index = 0; index < reportCount; index++) {
			if (reports[index].type == type && reports[index].length > largest) {
				largest = reports[index].length;
			}
		}

		return largest;
	}


	constexpr bool UsesReportIds() const {
		for (std::size_t index = 0; index < reportCount; index++) {
			if (reports[index].reportId != 0) {
				return true;
			}
		}

		return false;
	}
};


// What the builder produces: the descriptor bytes (UsbBuildBuffer, of which size bytes are used) and the report table.
struct UsbHidReportBuilt {
	UsbBuildBuffer bytes;
	std::array<UsbHidReportEntry, usbHidMaxReports> reports{};
	std::size_t reportCount = 0;
};


class UsbHidReportBuilder {
private:
	// Item types (HID 1.11 section 6.2.2.1) and the tags of each type.
	static constexpr uint8 MainType = 0;
	static constexpr uint8 GlobalType = 1;
	static constexpr uint8 LocalType = 2;
	static constexpr uint8 InputTag = 0x8;
	static constexpr uint8 OutputTag = 0x9;
	static constexpr uint8 FeatureTag = 0xB;
	static constexpr uint8 CollectionTag = 0xA;
	static constexpr uint8 EndCollectionTag = 0xC;
	static constexpr uint8 UsagePageTag = 0x0;
	static constexpr uint8 LogicalMinimumTag = 0x1;
	static constexpr uint8 LogicalMaximumTag = 0x2;
	static constexpr uint8 PhysicalMinimumTag = 0x3;
	static constexpr uint8 PhysicalMaximumTag = 0x4;
	static constexpr uint8 UnitExponentTag = 0x5;
	static constexpr uint8 UnitTag = 0x6;
	static constexpr uint8 ReportSizeTag = 0x7;
	static constexpr uint8 ReportIdTag = 0x8;
	static constexpr uint8 ReportCountTag = 0x9;
	static constexpr uint8 UsageTag = 0x0;
	static constexpr uint8 UsageMinimumTag = 0x1;
	static constexpr uint8 UsageMaximumTag = 0x2;
	UsbBuildBuffer body;
	uint32 reportSize = 0;
	uint32 reportCount = 0;
	uint8 reportId = 0;
	bool plainReport = false;
	bool identifiedReport = false;
	std::size_t collectionDepth = 0;
	// The bits of each report, summed over its items, in the order the reports first appear. bits[index] belongs to entries[index].
	std::array<UsbHidReportEntry, usbHidMaxReports> entries{};
	std::array<uint64, usbHidMaxReports> bits{};
	std::size_t entryCount = 0;


public:
	// HID 1.11 Appendix B.1 with the key array widened to every usage 0 to 255, as most keyboards and TinyUSB send it: 8 bytes in
	// (modifiers, reserved, six keys), 1 byte out (five LEDs and padding). No report ID. A boot protocol host reads the fixed 8-byte
	// report and ignores this descriptor, so the widening does not change what it receives. Logical Maximum 255 takes the two-byte
	// form, because a one-byte 0xFF would be -1.
	static constexpr UsbHidReportBuilder BootKeyboard() {
		UsbHidReportBuilder builder;
		builder.UsagePage(0x01).Usage(0x06).Collection(UsbHidCollection::Application)
			.UsagePage(0x07).UsageMinimum(0xE0).UsageMaximum(0xE7)
			.LogicalMinimum(0).LogicalMaximum(1).ReportSize(1).ReportCount(8).Input(UsbHidFlags::Data | UsbHidFlags::Variable)
			.ReportCount(1).ReportSize(8).Input(UsbHidFlags::Constant)
			.ReportCount(5).ReportSize(1).UsagePage(0x08).UsageMinimum(1).UsageMaximum(5).Output(UsbHidFlags::Data | UsbHidFlags::Variable)
			.ReportCount(1).ReportSize(3).Output(UsbHidFlags::Constant)
			.ReportCount(6).ReportSize(8).LogicalMinimum(0).LogicalMaximum(255).UsagePage(0x07).UsageMinimum(0).UsageMaximum(255)
			.Input(UsbHidFlags::ArrayFlag)
			.EndCollection();
		return builder;
	}


	// HID 1.11 Appendix B.2 with a wheel: 4 bytes in (buttons, X, Y, wheel). The first three bytes are the boot report, so a boot
	// protocol host reads buttons, X and Y, and a report protocol host also gets the wheel. No report ID.
	static constexpr UsbHidReportBuilder BootMouse() {
		UsbHidReportBuilder builder;
		builder.UsagePage(0x01).Usage(0x02).Collection(UsbHidCollection::Application)
			.Usage(0x01).Collection(UsbHidCollection::Physical)
			.UsagePage(0x09).UsageMinimum(1).UsageMaximum(3)
			.LogicalMinimum(0).LogicalMaximum(1).ReportCount(3).ReportSize(1).Input(UsbHidFlags::Data | UsbHidFlags::Variable)
			.ReportCount(1).ReportSize(5).Input(UsbHidFlags::Constant)
			.UsagePage(0x01).Usage(0x30).Usage(0x31).LogicalMinimum(-127).LogicalMaximum(127)
			.ReportSize(8).ReportCount(2).Input(UsbHidFlags::Variable | UsbHidFlags::Relative)
			.Usage(0x38).ReportCount(1).Input(UsbHidFlags::Variable | UsbHidFlags::Relative)
			.EndCollection()
			.EndCollection();
		return builder;
	}


	// One 16-bit consumer usage per report, as a keyboard's media keys send it. Usages 0x0000 to 0x03FF. No report ID.
	static constexpr UsbHidReportBuilder ConsumerControl() {
		UsbHidReportBuilder builder;
		builder.UsagePage(0x0C).Usage(0x01).Collection(UsbHidCollection::Application)
			.LogicalMinimum(0).LogicalMaximum(0x03FF).UsageMinimum(0).UsageMaximum(0x03FF)
			.ReportSize(16).ReportCount(1).Input(UsbHidFlags::ArrayFlag)
			.EndCollection();
		return builder;
	}


	// A vendor report of bytes in and bytes out, on usage page 0xFF00 (usage 0x01 in, 0x02 out). No report ID. Every OS opens a
	// vendor HID interface without a driver, so it is a raw data channel next to a bulk one.
	static constexpr UsbHidReportBuilder VendorRaw(uint8 bytes) {
		Require<"USB: a vendor report is 1 to 64 bytes">(bytes >= 1 && bytes <= usbHidMaxReportLength);
		UsbHidReportBuilder builder;
		builder.UsagePage(0xFF00).Usage(0x01).Collection(UsbHidCollection::Application)
			.Usage(0x01).LogicalMinimum(0).LogicalMaximum(255).ReportSize(8).ReportCount(bytes).Input(UsbHidFlags::Data | UsbHidFlags::Variable)
			.Usage(0x02).ReportCount(bytes).Output(UsbHidFlags::Data | UsbHidFlags::Variable)
			.EndCollection();
		return builder;
	}


	constexpr UsbHidReportBuilder& UsagePage(uint16 page) {
		PutUnsigned(GlobalType, UsagePageTag, page);
		return *this;
	}


	constexpr UsbHidReportBuilder& Usage(uint32 usage) {
		PutUnsigned(LocalType, UsageTag, usage);
		return *this;
	}


	constexpr UsbHidReportBuilder& UsageMinimum(uint32 usage) {
		PutUnsigned(LocalType, UsageMinimumTag, usage);
		return *this;
	}


	constexpr UsbHidReportBuilder& UsageMaximum(uint32 usage) {
		PutUnsigned(LocalType, UsageMaximumTag, usage);
		return *this;
	}


	constexpr UsbHidReportBuilder& Collection(UsbHidCollection kind) {
		uint8 value = static_cast<uint8>(kind);
		Require<"USB: a collection kind is 0 to 6 or vendor 0x80 to 0xFF">(value <= 6 || value >= 0x80);
		Require<"USB: collections nest at most 255 deep">(collectionDepth < 255);
		PutUnsigned(MainType, CollectionTag, value);
		collectionDepth++;
		return *this;
	}


	constexpr UsbHidReportBuilder& EndCollection() {
		Require<"USB: EndCollection without a Collection">(collectionDepth > 0);
		collectionDepth--;
		// End Collection is the one item with no data byte: it has no value, so the zero-size form is the only one it has.
		PutItem(MainType, EndCollectionTag, 0, 0);
		return *this;
	}


	constexpr UsbHidReportBuilder& LogicalMinimum(int32 value) {
		PutSigned(GlobalType, LogicalMinimumTag, value);
		return *this;
	}


	constexpr UsbHidReportBuilder& LogicalMaximum(int32 value) {
		PutSigned(GlobalType, LogicalMaximumTag, value);
		return *this;
	}


	constexpr UsbHidReportBuilder& PhysicalMinimum(int32 value) {
		PutSigned(GlobalType, PhysicalMinimumTag, value);
		return *this;
	}


	constexpr UsbHidReportBuilder& PhysicalMaximum(int32 value) {
		PutSigned(GlobalType, PhysicalMaximumTag, value);
		return *this;
	}


	// Power of ten of the unit, -8 to 7 (HID 1.11 section 6.2.2.7).
	constexpr UsbHidReportBuilder& UnitExponent(int32 exponent) {
		Require<"USB: unit exponent is -8 to 7">(exponent >= -8 && exponent <= 7);
		PutSigned(GlobalType, UnitExponentTag, exponent);
		return *this;
	}


	constexpr UsbHidReportBuilder& Unit(uint32 unit) {
		PutUnsigned(GlobalType, UnitTag, unit);
		return *this;
	}


	// Size of one field in bits, 1 to 32. Set before Input, Output or Feature.
	constexpr UsbHidReportBuilder& ReportSize(uint32 bits) {
		PutUnsigned(GlobalType, ReportSizeTag, bits);
		reportSize = bits;
		return *this;
	}


	// Number of fields of the next main item. Set before Input, Output or Feature.
	constexpr UsbHidReportBuilder& ReportCount(uint32 count) {
		PutUnsigned(GlobalType, ReportCountTag, count);
		reportCount = count;
		return *this;
	}


	// Report ID that the following reports carry. 0 is reserved, and a descriptor either uses IDs in every report or in none.
	constexpr UsbHidReportBuilder& ReportId(uint8 id) {
		Require<"USB: report ID 0 is reserved">(id != 0);
		PutUnsigned(GlobalType, ReportIdTag, id);
		reportId = id;
		return *this;
	}


	constexpr UsbHidReportBuilder& Input(uint16 flags) {
		AddReport(UsbHidReportType::Input, InputTag, flags);
		return *this;
	}


	constexpr UsbHidReportBuilder& Output(uint16 flags) {
		AddReport(UsbHidReportType::Output, OutputTag, flags);
		return *this;
	}


	constexpr UsbHidReportBuilder& Feature(uint16 flags) {
		AddReport(UsbHidReportType::Feature, FeatureTag, flags);
		return *this;
	}


	// Checks the whole descriptor and returns its bytes and its report table. Called by UsbHidReportDescriptor.
	constexpr UsbHidReportBuilt Build() const {
		Require<"USB: a collection is not closed">(collectionDepth == 0);
		Require<"USB: a report descriptor has at least one report">(entryCount > 0);
		UsbHidReportBuilt built;
		built.bytes = body;
		built.reportCount = entryCount;
		for (std::size_t index = 0; index < entryCount; index++) {
			Require<"USB: a report is not a whole number of bytes">(bits[index] % 8 == 0);
			std::size_t idBytes = entries[index].reportId != 0 ? 1 : 0;
			std::size_t length = idBytes + static_cast<std::size_t>(bits[index] / 8);
			Require<"USB: a report is at most 64 bytes, one full-speed packet">(length <= usbHidMaxReportLength);
			built.reports[index] = entries[index];
			built.reports[index].length = length;
		}

		return built;
	}


private:
	// Writes one item with the prefix of HID 1.11 section 6.2.2.2: tag in bits 7..4, type in bits 3..2, data size code in bits 1..0.
	constexpr void PutItem(uint8 type, uint8 tag, std::size_t bytes, uint32 value) {
		body.Put(static_cast<uint8>((tag << 4) | (type << 2) | SizeCode(bytes)));
		std::array<uint8, 4> data{};
		ByteConverter::Put<ByteOrder::little>(std::span<uint8>(data), 0, value, bytes);
		body.Append(std::span<const uint8>(data.data(), bytes));
	}


	// Writes an unsigned item in the shortest form of 1, 2 or 4 bytes. A value of 0 still takes one byte: Windows rejects a zero-size
	// item (see the file header).
	constexpr void PutUnsigned(uint8 type, uint8 tag, uint32 value) {
		std::size_t bytes = 4;
		if (value <= 0xFF) {
			bytes = 1;
		} else if (value <= 0xFFFF) {
			bytes = 2;
		}

		PutItem(type, tag, bytes, value);
	}


	// Writes a signed item in the shortest form of 1, 2 or 4 bytes that holds the value in two's complement. A value of 0 takes one
	// byte, as in PutUnsigned().
	constexpr void PutSigned(uint8 type, uint8 tag, int32 value) {
		std::size_t bytes = 4;
		if (value >= -128 && value <= 127) {
			bytes = 1;
		} else if (value >= -32768 && value <= 32767) {
			bytes = 2;
		}

		PutItem(type, tag, bytes, static_cast<uint32>(value));
	}


	static constexpr uint8 SizeCode(std::size_t bytes) {
		if (bytes == 0) {
			return 0;
		}

		if (bytes == 1) {
			return 1;
		}

		if (bytes == 2) {
			return 2;
		}

		return 3;
	}


	constexpr void AddReport(UsbHidReportType type, uint8 tag, uint16 flags) {
		Require<"USB: ReportSize and ReportCount are set before an Input, Output or Feature item">(reportSize > 0 && reportCount > 0);
		Require<"USB: ReportSize is at most 32 bits">(reportSize <= 32);
		if (reportId == 0) {
			plainReport = true;
		} else {
			identifiedReport = true;
		}

		Require<"USB: reports with and without IDs cannot be mixed in one descriptor">(!(plainReport && identifiedReport));
		PutUnsigned(MainType, tag, flags);
		AddBits(type, reportId, static_cast<uint64>(reportSize) * reportCount);
	}


	constexpr void AddBits(UsbHidReportType type, uint8 id, uint64 count) {
		for (std::size_t index = 0; index < entryCount; index++) {
			if (entries[index].type == type && entries[index].reportId == id) {
				bits[index] += count;
				return;
			}
		}

		Require<"USB: too many reports in one descriptor">(entryCount < usbHidMaxReports);
		entries[entryCount].type = type;
		entries[entryCount].reportId = id;
		bits[entryCount] = count;
		entryCount++;
	}
};


// The report table of a built descriptor, as a constant of the descriptor's own static storage.
constexpr UsbHidReportInfo UsbHidMakeReportInfo(std::span<const uint8> descriptor, const UsbHidReportBuilt& built) {
	UsbHidReportInfo info;
	info.descriptor = descriptor;
	info.reports = built.reports;
	info.reportCount = built.reportCount;
	return info;
}


// The parts of the chain Make builds, computed once per Make. A namespace-scope variable template, so the class below can use it in
// its static members (the same arrangement as usbBuiltParts in UsbDescriptors.h).
template<auto Make>
requires BuilderFunctionOf<Make, UsbHidReportBuilder>
inline constexpr UsbHidReportBuilt usbHidReportParts = Make().Build();


// The static storage of one report descriptor, built from a chain. Bytes is the descriptor, and Info is what the HID class
// builder and the HID function take. Usage:
//
//   using KeyboardReport = UsbHidReportDescriptor<+[] { return UsbHidReportBuilder::BootKeyboard(); }>;
template<auto Make>
requires BuilderFunctionOf<Make, UsbHidReportBuilder>
class UsbHidReportDescriptor {
public:
	static constexpr std::array<uint8, usbHidReportParts<Make>.bytes.size> Bytes =
		UsbBuildExact<usbHidReportParts<Make>.bytes.size>(usbHidReportParts<Make>.bytes);
	static constexpr UsbHidReportInfo Info = UsbHidMakeReportInfo(Bytes, usbHidReportParts<Make>);
};
