#pragma once
#include <Adapter/BLEAdapter.h>
#include <Protocols/BLE/HID/HidReportMap.h>
#include <Utilities/DataTypes.h>
#include <array>


// A mouse over HID over GATT: buttons, a relative move and the wheel, each sent as a notification of the input report. A report carries the
// buttons and at most 127 steps per axis, so a larger movement is several reports. A movement that a refused notification did not take stays
// pending: the next Move(), Scroll() or Flush() sends it.
//
// With no subscribed host the pending movement is dropped, so a host that subscribes later does not get the movement made while it was away
// as one jump. The buttons are kept: the application sets them. A refused Click() leaves the button as the last sent report shows it.
class BleMouse {
public:
	static constexpr uint8 buttonLeft = 0x01;
	static constexpr uint8 buttonRight = 0x02;
	static constexpr uint8 buttonMiddle = 0x04;

	// The largest pending movement of one axis, in steps: the int16 range.
	static constexpr int32 maxPendingSteps = 32767;


private:
	static constexpr int32 stepLimit = 127;
	static constexpr uint8 buttonMask = 0x07;

	BLEAdapter& ble;
	HidMouseInputReport& input;
	uint8 buttons = 0;
	int32 pendingX = 0;
	int32 pendingY = 0;
	int32 pendingWheel = 0;


public:
	BleMouse(BLEAdapter& adapter, HidMouseInputReport& inputReport)
		: ble(adapter), input(inputReport) { }


	// Moves by dx and dy counts (positive right and down). outOfRange, with nothing changed, when an axis would pass maxPendingSteps.
	ResultStatus Move(int32 dx, int32 dy) {
		if (!Fits(pendingX, dx) || !Fits(pendingY, dy)) {
			return ResultStatus::outOfRange;
		}

		pendingX += dx;
		pendingY += dy;
		return Emit(false);
	}


	// Wheel steps, positive away from the user. outOfRange, with nothing changed, when the wheel would pass maxPendingSteps.
	ResultStatus Scroll(int32 wheel) {
		if (!Fits(pendingWheel, wheel)) {
			return ResultStatus::outOfRange;
		}

		pendingWheel += wheel;
		return Emit(false);
	}


	// Sends the pending movement, in as many reports as it needs.
	ResultStatus Flush() {
		return Emit(false);
	}


	// Sets the buttons (buttonLeft, buttonRight, buttonMiddle as bits) and sends one report at least. The buttons are kept when the
	// report is refused, so the next report carries them.
	ResultStatus SetButtons(uint8 mask) {
		buttons = static_cast<uint8>(mask & buttonMask);
		return Emit(true);
	}


	// Presses and releases one button: two reports, after the pending movement. When the press is refused the button is as it was.
	// When the release is refused the button stays down, and SetButtons() with the other buttons releases it.
	ResultStatus Click(uint8 button) {
		ResultStatus status = Emit(false);
		if (status != ResultStatus::ok) {
			return status;
		}

		uint8 released = buttons;
		uint8 pressed = static_cast<uint8>((released | button) & buttonMask);
		buttons = pressed;
		status = SendFrame(0, 0, 0);
		if (status != ResultStatus::ok) {
			buttons = released;
			return status;
		}

		buttons = released;
		status = SendFrame(0, 0, 0);
		if (status != ResultStatus::ok) {
			buttons = pressed;
		}

		return status;
	}


	uint8 Buttons() const {
		return buttons;
	}


private:
	// Whether the pending total of one axis stays within maxPendingSteps after adding delta. The sum is taken in 64 bits.
	static bool Fits(int32 pending, int32 delta) {
		int64 total = static_cast<int64>(pending) + static_cast<int64>(delta);
		return total >= -maxPendingSteps && total <= maxPendingSteps;
	}


	static int8 TakeStep(int32 value) {
		if (value > stepLimit) {
			return static_cast<int8>(stepLimit);
		}

		if (value < -stepLimit) {
			return static_cast<int8>(-stepLimit);
		}

		return static_cast<int8>(value);
	}


	// Sends reports until the pending movement is gone. force sends one report even with no movement, for a change of buttons. A refused
	// report keeps the rest of the movement pending. With no subscribed host the movement is dropped.
	ResultStatus Emit(bool force) {
		if (!input.IsSubscribed()) {
			pendingX = 0;
			pendingY = 0;
			pendingWheel = 0;
			return ResultStatus::ok;
		}

		bool first = true;
		while ((force && first) || pendingX != 0 || pendingY != 0 || pendingWheel != 0) {
			int8 stepX = TakeStep(pendingX);
			int8 stepY = TakeStep(pendingY);
			int8 stepWheel = TakeStep(pendingWheel);
			ResultStatus status = SendFrame(stepX, stepY, stepWheel);
			if (status != ResultStatus::ok) {
				return status;
			}

			pendingX -= stepX;
			pendingY -= stepY;
			pendingWheel -= stepWheel;
			first = false;
		}

		return ResultStatus::ok;
	}


	ResultStatus SendFrame(int8 x, int8 y, int8 wheel) {
		std::array<uint8, HidReportLengths::mouseInput> report = {};
		report[0] = buttons;
		report[1] = static_cast<uint8>(x);
		report[2] = static_cast<uint8>(y);
		report[3] = static_cast<uint8>(wheel);
		return input.Send(ble, report);
	}
};
