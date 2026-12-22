#pragma once
// An EthernetLink over an existing Linux TAP device, for the interop tests against the kernel. The device is created outside the program, by
// `ip tuntap add dev <name> mode tap user <user>` as root, with its address set and the link up. The program opens it by name through
// /dev/net/tun with IFF_TAP and IFF_NO_PI, so each read is one Ethernet frame with no packet information in front of it, and it runs as the
// user that the device was made for. Without the device the program cannot open it, and Open() says so.
//
// The descriptor is non-blocking. PeekFrame() reads one frame when none is outstanding and returns a view of the read buffer, and
// ReleaseFrame() gives the view back. A frame longer than MaxFrameSize (1514 bytes) is dropped and not handed over. The link does not pad what it
// receives: the kernel sends each frame with its own length. A frame sent below 60 bytes is padded with zeros to 60 bytes, the minimum of the
// wire, since a TAP device does not pad the frames it is given.
//
// Linux only: the whole class is compiled out elsewhere, and the interop test then skips.
#ifdef __linux__
#include <Protocols/Network/EthernetLink.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <fcntl.h>
#include <linux/if.h>
#include <linux/if_tun.h>
#include <linux/sockios.h>
#include <span>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>


class TapLink : public EthernetLink {
public:
	static constexpr std::size_t readBufferSize = 2048U;
	static constexpr std::size_t minimumWireSize = 60U;


private:
	int descriptor = -1;
	int controlSocket = -1;
	bool readOutstanding = false;
	std::size_t readLength = 0U;
	std::array<char, IFNAMSIZ> deviceName{};
	std::array<uint8, readBufferSize> readBuffer{};
	LinkStateDelegate stateHandler{};


public:
	TapLink() = default;


	TapLink(const TapLink&) = delete;
	TapLink& operator=(const TapLink&) = delete;


	~TapLink() {
		Close();
	}


	// Opens the existing TAP device named name. ok when it is open. busy when the link is open already. invalidParameter for a null name or
	// one that does not fit in IFNAMSIZ. notFound when /dev/net/tun is missing. For a device that the kernel refuses the status comes from
	// errno: notExist for ENOENT, permissionDenied for EPERM and EACCES, busy for EBUSY, and error for any other value.
	ResultStatus Open(const char* name) {
		if (descriptor >= 0) {
			return ResultStatus::busy;
		}

		if (name == nullptr || std::strlen(name) >= IFNAMSIZ) {
			return ResultStatus::invalidParameter;
		}

		int tunnel = open("/dev/net/tun", O_RDWR | O_NONBLOCK);
		if (tunnel < 0) {
			return ResultStatus::notFound;
		}

		ifreq request{};
		std::strncpy(request.ifr_name, name, IFNAMSIZ - 1U);
		request.ifr_flags = static_cast<short>(IFF_TAP | IFF_NO_PI);
		if (ioctl(tunnel, TUNSETIFF, &request) < 0) {
			ResultStatus status = StatusOfErrno();
			close(tunnel);
			return status;
		}

		controlSocket = socket(AF_INET, SOCK_DGRAM, 0);
		if (controlSocket < 0) {
			ResultStatus status = StatusOfErrno();
			close(tunnel);
			return status;
		}

		std::memcpy(deviceName.data(), request.ifr_name, IFNAMSIZ);
		descriptor = tunnel;
		return ResultStatus::ok;
	}


	void Close() {
		if (descriptor >= 0) {
			close(descriptor);
			descriptor = -1;
		}

		if (controlSocket >= 0) {
			close(controlSocket);
			controlSocket = -1;
		}

		readOutstanding = false;
		readLength = 0U;
	}


	// The hardware address of the device, read from the kernel. A zero address when the link is not open.
	MacAddress GetMacAddress() const override {
		MacAddress address{};
		ifreq request{};
		if (!NamedRequest(request)) {
			return address;
		}

		if (ioctl(controlSocket, SIOCGIFHWADDR, &request) < 0) {
			return address;
		}

		std::memcpy(address.bytes, request.ifr_hwaddr.sa_data, MacAddress::size);
		return address;
	}


	uint16 GetMtu() const override {
		ifreq request{};
		if (!NamedRequest(request)) {
			return 0U;
		}

		if (ioctl(controlSocket, SIOCGIFMTU, &request) < 0) {
			return 0U;
		}

		return static_cast<uint16>(request.ifr_mtu);
	}


	// True while the device is administratively up (IFF_UP) and the link is open.
	bool IsLinkUp() const override {
		ifreq request{};
		if (!NamedRequest(request)) {
			return false;
		}

		if (ioctl(controlSocket, SIOCGIFFLAGS, &request) < 0) {
			return false;
		}

		return (request.ifr_flags & IFF_UP) != 0;
	}


	// The kernel reports no link state changes to this class, so the handler is kept and never called.
	ResultStatus SetLinkStateHandler(LinkStateDelegate handler) override {
		stateHandler = handler;
		return ResultStatus::ok;
	}


	// Writes one frame. notReady when the link is not open; busy when the descriptor has no room for it now (EAGAIN).
	ResultStatus SendFrame(std::span<const uint8> frame) override {
		if (frame.size() < MinFrameSize || frame.size() > MaxFrameSize) {
			return ResultStatus::invalidParameter;
		}

		if (descriptor < 0) {
			return ResultStatus::notReady;
		}

		std::array<uint8, minimumWireSize> padded{};
		std::span<const uint8> outgoing = frame;
		if (frame.size() < minimumWireSize) {
			std::memcpy(padded.data(), frame.data(), frame.size());
			outgoing = std::span<const uint8>(padded.data(), minimumWireSize);
		}

		ssize_t written = write(descriptor, outgoing.data(), outgoing.size());
		if (written < 0) {
			return StatusOfErrno();
		}

		return ResultStatus::ok;
	}


	// The next frame of the device, read into the link's buffer, or an empty span when none waits.
	std::span<const uint8> PeekFrame() override {
		if (descriptor < 0) {
			return {};
		}

		if (!readOutstanding) {
			ssize_t count = read(descriptor, readBuffer.data(), readBuffer.size());
			if (count <= 0 || static_cast<std::size_t>(count) > MaxFrameSize) {
				return {};
			}

			readLength = static_cast<std::size_t>(count);
			readOutstanding = true;
		}

		return std::span<const uint8>(readBuffer.data(), readLength);
	}


	// ok when frame is the outstanding view; notFound when none is outstanding; invalidParameter for any other span.
	ResultStatus ReleaseFrame(std::span<const uint8> frame) override {
		if (!readOutstanding) {
			return ResultStatus::notFound;
		}

		if (frame.data() != readBuffer.data() || frame.size() != readLength) {
			return ResultStatus::invalidParameter;
		}

		readOutstanding = false;
		readLength = 0U;
		return ResultStatus::ok;
	}


private:
	// Fills the name of the open device into request. False when the link is not open.
	bool NamedRequest(ifreq& request) const {
		if (descriptor < 0 || controlSocket < 0) {
			return false;
		}

		std::memset(&request, 0, sizeof(request));
		std::memcpy(request.ifr_name, deviceName.data(), IFNAMSIZ);
		return true;
	}


	static ResultStatus StatusOfErrno() {
		switch (errno) {
			case ENOENT:
				return ResultStatus::notExist;
			case EPERM:
			case EACCES:
				return ResultStatus::permissionDenied;
			case EBUSY:
				return ResultStatus::busy;
			case EAGAIN:
				return ResultStatus::busy;
			default:
				return ResultStatus::error;
		}
	}
};
#endif
