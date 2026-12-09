# VUB::PC::BulkLink

A vendor bulk interface of a USB device as a reliable byte stream. The device side is `VendorBulkFunction` in buffered mode: two rings, and
its OUT transfer is one packet by default, or `OutPacketsPerTransfer` packets. The transfer boundaries are not kept, so the link is a stream
with a framing above it. The link ends every write with a short packet (see Transfers), which completes a multi-packet OUT transfer.
Header: `Common/Protocols/VUB/PC/BulkLink.h`. Namespace `VUB::PC`. See the [PC page](README) for the chain and the reopening rules.

## Traits

`LinkTraits().Reliable().FullDuplex().ReportsState().MaxPacket(256)`. A stream link, reliable. The link is up while the device is open.

Members: `Open(Settings)`, `Close()`, `IsOpen()`, `Write(span)` (a `Result<std::size_t>`), `Poll(Receiver)`, `SetStateSink(StateSink)`,
and `WaitForActivity(milliseconds)` (see Transfers). It
satisfies `VUB::StreamLink`, `VUB::PollingLink` and `VUB::ReportingLink`.

## Settings

| Field | Windows | Linux |
|---|---|---|
| `interfaceGuid` | the device interface GUID of the vendor interface, `{8-4-4-4-12}` (required) | not used |
| `vendorId`, `productId` | not used | the USB IDs (required) |
| `interfaceNumber` | not used | the interface to claim |
| `serial` | optional: the serial number of the USB device above the interface; empty matches any | optional: the serial number string of the device; empty matches any |
| `inEndpoint`, `outEndpoint` | the bulk endpoint addresses, default `0x86` and `0x07` | the same |

## Windows: WinUSB

1. `SetupDiGetClassDevsW` with `DIGCF_PRESENT | DIGCF_DEVICEINTERFACE` lists the interfaces of the GUID, and
   `SetupDiGetDeviceInterfaceDetailW` gives each path. The size query must fail with `ERROR_INSUFFICIENT_BUFFER` and give a size that holds
   the fixed part of the detail structure (`DetailSizeUsable`); otherwise the interface is skipped.
2. The serial is read from the parent of the interface's device node: `CM_Get_Parent`, then `CM_Get_Device_IDW`, and the text after the last
   backslash. An empty serial in the settings matches any device.
3. `CreateFileW` opens the path with `FILE_FLAG_OVERLAPPED`, and `WinUsb_Initialize` gives the interface handle. Then
   `WinUsb_SetPipePolicy` sets `SHORT_PACKET_TERMINATE` to TRUE on the OUT pipe, so a write that is a whole number of packets is ended by a
   zero-length packet. A failure of that call fails the open: `Open` frees the device and returns `ioError`, as it does when the events fail.
   The two events are made with `CreateEventW`; when one fails, `Open` frees the device and the events and returns `ioError`.
4. Four overlapped `WinUsb_ReadPipe` of 16384 bytes are always pending, each into its own part of the link's read buffers. `Poll` takes the
   head read, the oldest, with `WinUsb_GetOverlappedResult`, and feeds its bytes to the receiver while the receiver has room. WinUSB
   completes the reads of a pipe in the order they were submitted, so the head is the only read that `Poll` checks. A read whose bytes are
   all fed is submitted again, and the next read becomes the head.
5. `Write` copies as much as fits into the filling buffer, and submits that buffer as an overlapped `WinUsb_WritePipe` of up to 16384 bytes
   when a transfer slot is free (see Transfers). A failed read or write reports down and cancels the transfers in flight with
   `WinUsb_AbortPipe` on both pipes; `Poll` releases the device once they have completed.

## Linux: libusb

1. `libusb_init` and `libusb_get_device_list`; the device is matched by `idVendor` and `idProduct`, and its serial string descriptor is read
   when a serial is given.
2. `libusb_open` and `libusb_claim_interface` for the interface number.
3. Asynchronous bulk transfers with the link's buffers, in the same ring as Windows: four IN transfers of 16384 bytes are always in flight,
   and up to two OUT transfers of 16384 bytes, from a filling buffer. Each OUT transfer carries `LIBUSB_TRANSFER_ADD_ZERO_PACKET`, so a write
   that is a whole number of packets is ended by a zero-length packet (libusb supports this flag on Linux only, and this branch is Linux
   only). Each transfer's callback leaves its result for `Poll` or `Write` to take, in ring order. `Poll` and `Write` run `libusb_handle_events_timeout_completed` with a zero timeout, so they never wait. A failed
   transfer reports down and cancels the transfers in flight; `Poll` frees the transfers, releases the interface and closes the handle once
   the cancelled transfers have completed.

## Transfers

- Reads: four of 16384 bytes, always in flight. A read ends at a short packet or a zero-length packet, which the device sends at the end
  of a run, so a read may be shorter than 16384 bytes. No timeout is set per read.
- Every write ends with a short packet: Windows sets `SHORT_PACKET_TERMINATE` on the OUT pipe, Linux sets `LIBUSB_TRANSFER_ADD_ZERO_PACKET`
  on each OUT transfer. A write whose length is not a whole number of packets already ends with its short packet. A write that is a whole
  number of packets gets a zero-length packet after it, which the device needs when its OUT transfer is several packets long
  (`VendorBulkFunction`'s fourth template parameter). The device's default one-packet OUT transfer does not need it.
- Writes: up to two of 16384 bytes in flight, from a ring of three buffers: two in flight and one filling buffer. `Write` copies as much
  as fits into the filling buffer, so several frames can share one transfer. The filling buffer is submitted at once when a transfer slot
  is free; otherwise `Poll` or the next `Write` submits it after a slot frees. `Write` returns zero only when nothing fits.
- The trait stays `MaxPacket(256)`. The link's buffers take 112 KiB: the four reads and the three write buffers.

## Waiting

`WaitForActivity(milliseconds)` waits until a transfer completes, or until the time is over. It returns at once when the head read has
completed and its bytes are not fed yet. When no transfer is in flight it sleeps for the time. On Windows it waits with
`WaitForMultipleObjects` over the events of the transfers in flight, with `bWaitAll` FALSE. On Linux it runs
`libusb_handle_events_timeout_completed` with the time. The caller polls the link after it returns. vubcheck's run loops use it in place of
a 1 ms sleep, when the link has it (see the board README, Timing).

## Closing

## Closing

- `Close` cancels the transfers in flight and waits up to 200 ms for them. A transfer still in flight after that is released by `Poll`,
  which frees the handles once it has completed. `Close` never waits longer than 200 ms.
- A failed read or write, reported from `Poll` or `Write`, does not wait at all: it cancels and reports down, and the release is finished
  by `Poll`.
- `Open` returns `busy` while a release from an earlier close or failure is still waiting for its transfers. The destructor waits until
  every transfer has completed, because the transfers write into the link's own buffers until then.

## Snippet

The snippet below is compiled by `TestVubPcWiki.cpp`. It does not run in a test.

```cpp
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/PC/BulkLink.h>
#include <Protocols/VUB/Stack.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <span>

void OnBulkPayload(const VUB::Meta&, std::span<const uint8>) {
}

inline uint32 BulkClockUs() {
	return 0;
}

using BulkStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Framing<VUB::Cobs>()
		.Link<VUB::PC::BulkLink>()
		.MaxPayload(64)
		.ReceiveRing(256)
		.OnReceive<&OnBulkPayload>()
		.Clock<&BulkClockUs>();
}>;

// Opens the vendor interface: on Windows by its interface GUID, on Linux by the vendor and product IDs and the interface number.
void RunBulk() {
	VUB::PC::BulkLink::Settings settings;
	settings.interfaceGuid = "{53B72DEF-1477-422A-B645-D5267E3E44A6}";
	settings.vendorId = 0x1209;
	settings.productId = 0x0007;
	settings.interfaceNumber = 4;
	VUB::PC::BulkLink link;
	BulkStack stack(link);
	if (link.Open(settings) == ResultStatus::ok) {
		stack.Process();
	}
}
```

## Test

`TestVubPcBulk.cpp` checks that the link satisfies the stream, polling and reporting concepts, that the serial match is a plain function,
that a GUID is read from its text on Windows, that a link which is not open takes no bytes, and that its `WaitForActivity` returns. No test
opens an interface: the device is
found and opened only on hardware. The host tests compile the Windows and the Linux code paths of the device search and the transfers.
