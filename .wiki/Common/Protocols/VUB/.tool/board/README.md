# VUB board check

The board check runs VUB on the real link of the demo board `.demo/STM32G4` (`VHAL_DEMO=Vub`, see its README): a PC program,
`vubcheck`, talks to the board's four stacks and checks every echo. The board is an STM32G431 on USB and USART1. It echoes each payload
its stack takes back to the sender, so a run checks the link in both directions, the framing, the delivery layer's acknowledgements and
resends, and the outcomes the delivery layer reports.

The program is in `Common/Protocols/VUB/.tool/board/`: `CMakeLists.txt` and `src/`. It uses the PC links of `VUB::PC` and the
same chains as the device, with `VUB::Reliable` and a payload of at most 32 bytes. The check itself is not run by any test: it opens a serial
port, a USB interface or a HID device, so a run is done by hand, against a board that is flashed. Two offline tests of the folder run with
`./test.cmd VUB -L tool`: the parser of the number options (`test/TestDecimalArgument.cpp`), and the host loopback in its echo and requests
modes at loss 0 with seeds 1 to 3 (`test/TestVubBoardLoopback.cpp`, see below).

## Build

The program needs CMake and a C++23 compiler: MinGW g++ on Windows, g++ on Linux. It links only system libraries: `winusb`, `setupapi`,
`cfgmgr32`, `hid` and `winmm` on Windows, `libusb-1.0` on Linux. Build in a folder of your own:

```sh
cmake -G Ninja -DCMAKE_CXX_COMPILER=g++ -B build/vubcheck Common/Protocols/VUB/.tool/board
cmake --build build/vubcheck
```

On Windows the result is `build/vubcheck/vubcheck.exe`. It is linked statically, so it imports only Windows system DLLs (HID, SETUPAPI,
WINUSB, WINMM, KERNEL32 and MSVCRT). The build has no warnings with `-Wall -Wextra`.

## Flash

The board is flashed over SWD with STM32CubeProgrammer, by the script of the demo folder:

```sh
cmake --preset RelSpeed -B build/RelSpeed-Vub -DVHAL_DEMO=Vub
cmake --build build/RelSpeed-Vub
sh .demo/STM32G4/flash.sh build/RelSpeed-Vub/VubG431.bin
```

The script verifies the image and resets the board. Set `STM32_PROGRAMMER_CLI` when the CLI is not on the PATH, and `STM32_SWD_SN` when
more than one ST-LINK is connected.

## The four checks

Each run opens one link of the board, starts its stack, sends payloads and waits for every echo. Each payload starts with its number, so an
echo is matched with its payload whatever order the echoes come back in.

```sh
vubcheck --link uart --port COM3
vubcheck --link cdc --port COMn
vubcheck --link bulk
vubcheck --link hid
```

| Link | Board side | PC side | What the run proves |
|---|---|---|---|
| `uart` | USART1 (PA9, PA10) at 115200 8N1, UART link, COBS, CRC-16/MODBUS, Reliable | `SerialLink` on the port, the same chain | the UART link in both directions; the CRC and COBS checks; the delivery layer's acknowledgement and resend over a stream |
| `cdc` | CDC-ACM serial port, CdcLink, COBS, Reliable | `SerialLink` on the COM port Windows gives the CDC interface | the USB serial link; the DTR state; the same framing as the UART without the CRC |
| `bulk` | Vendor bulk interface (WinUSB), BulkLink, `LengthPrefix<2>`, Reliable | `BulkLink`, found by the interface GUID in `DemoProducts.h` | the bulk transfers in both directions, and the length prefix over a stream of transfers |
| `hid` | Vendor HID interface (usage page `0xFF00`), HidLink, no framing, Reliable | `HidLink`, found by VID `1209`, PID `0007` and the usage page | a packet link: one report is one packet, and the resend of a report the host did not get |

`--port` is needed for `uart` and `cdc` only. For `uart` the port is COM3, the adapter of USART1. For `cdc` it is the COM port Windows
creates for the board's serial interface. Both ports are opened at 115200 8N1; the CDC link does not use the baud rate.

The `hid` run opens the board's HID device on the PC. Run it only after the owner of that PC has agreed to the device being opened.

## Options

| Option | Default | Meaning |
|---|---|---|
| `--link uart\|cdc\|bulk\|hid` | required | the link to check |
| `--port COMn` | required for `uart` and `cdc` | the serial port |
| `--count N` | 200 | payloads to send (requests with `--requests`), 1 to 65536 |
| `--seed N` | from the random device | seed of the payload sizes and contents, 0 to 4294967295; printed in the summary, so a run can be repeated |
| `--loss K` | 0 | on the PC side, drop every K-th outgoing frame (serial and bulk) or packet (HID), except a frame that would be the fourth loss of its packet or acknowledgement (see The loss pattern); a dropped frame is not sent, so the board's delivery layer must resend it. K is 0 or more. A K above 0 is refused (exit 2, before a port opens) with `--download` or `--upload` on `bulk`, whose chain has no delivery layer |
| `--inflight N` | 4 | payloads sent and not yet echoed at once, 1 to 4; with `--requests`, requests open at once, 1 to 8; a larger limit is refused, see Pacing |
| `--timeout S` | 120 | seconds to wait for every echo and every outcome (every final with `--requests`), 1 to 86400 (one day) |
| `--requests` | off | the requests check of the next section instead of the echo check; only `uart` and `cdc` have it |
| `--download N` | off | the transfer of the next section: the device serves N bytes of its pattern and the PC checks them; 1 to 16777216 (16 MiB); `uart`, `cdc` and `bulk` (with `--target f411` or `p4`) have it, and it cannot be combined with `--requests` |
| `--upload N` | off | the transfer of the next section in the other direction: the PC sends N bytes of the pattern, which the device checks (`g431`), writes into its PSRAM (`f411`) or writes into its microSD card (`p4`); 1 to 16777216; the same links and the same refusal as `--download` |
| `--list PATH` | off | lists the directory PATH of the P4 demo's volume: one line per entry, then the summary; `--link bulk --target p4` only, see The file commands |
| `--get PATH --out FILE` | off | gets the file PATH of the P4 demo's volume into FILE, resumed when FILE already holds its start; `--link bulk --target p4` only |
| `--upload-file FILE` | off | uploads the bytes of the local file FILE to the device, as `--upload` sends the pattern; `--link bulk` with `--target f411` or `p4` |
| `--target g431\|f411\|p4` | `g431` | the demo the `bulk` link talks to: `g431` is DemoVub in `.demo/STM32G4`, `f411` is DemoVubPsram in `.demo/STM32F4`, `p4` is DemoVubSd in `.demo/ESP32P4`. Only with `--link bulk`; the transfers on `bulk` need `f411` or `p4` |

Every number is decimal digits only. A sign, a space, other text or a value outside the range is a usage error: the program prints the
usage and exits with 2, before it opens any port or device.

A payload is 3 to 32 bytes: two bytes of number, then random bytes. The sizes and the contents come from the seed.

`--loss` needs a value of 2 or more to leave some frames through. With a stream link the program keeps the bytes of a frame until the frame
is whole, then drops or sends it, so the framing on the wire stays intact. The frame ends are the COBS zero byte for `uart` and `cdc`, and
the header of `LengthPrefix<2>` for `bulk`. A dropped frame is counted in `dropped`.

## Pacing

A run keeps at most `--inflight` payloads in flight. A payload is in flight from its send until its echo is checked. The default, 4, is
the delivery layer's window of the PC chain (`Window(4)`), and it is the number of echoes the board can keep.

The limit protects the board's echo queue. The board keeps each payload it receives in its echo queue, which has four slots
(`EchoSlots` in `.demo/STM32G4/Application/DemoVub/DemoVub.cpp`), until the echo goes to its delivery layer. The delivery layer limits the
packets it has not yet acknowledged, not the payloads that have not yet been echoed. Without the limit, the PC sends as fast as the window
takes payloads, so the board receives payloads faster than it echoes them. With `--loss`, some of the board's echoes are not acknowledged
and the board resends them, so its echo sends wait, its queue fills, and it drops payloads (`echoDropped`). The run then fails on the
echo queue, and the delivery layer's resends are not what it checks. With the limit at 4, at most four payloads wait in the board's queue,
so a run with `--loss` checks the delivery layer's resends. The program refuses a larger value, so it never overfills the queue.

## Timing

Between rounds the run loop waits up to 1 ms, and each round sends at most one payload. The echo run and the transfer run (`--download`,
`--upload`) wait in one of two ways. A link with `WaitForActivity` (the PC bulk link, `PC::BulkLink`) waits until a transfer completes, or
until the millisecond is over, so its rounds follow the transfers and are not held to a sleep. Any other link (serial, HID, TCP) sleeps
1 ms. The requests check still sleeps 1 ms between its rounds for every link.

A sleep on Windows lasts the system timer period, 15.6 ms unless a process asks for a finer one, which would hold a sleeping loop to about
64 rounds a second. The run asks for a 1 ms period with `timeBeginPeriod(1)` when it starts and gives it back with `timeEndPeriod(1)` when
it ends (the program links `winmm`). The wait of the bulk link uses the same period.

The `rate` of the summary is the echoes per second over the whole run, from the start of the loop to its end. It is measured on the PC, so it
includes the loop's pace: on a link that sleeps, the loop sends at most about 1000 payloads a second, and the rate is at most that. The rate
shows the speed of this run through this loop and this link. It does not show the capacity of the link.

## The summary

Each run ends with one line on standard output and an exit code:

The line has this shape, with the values of the run in place of the angle brackets:

```
vubcheck link=<link> sent=<n> echoed=<n> ok=<n> failed=<n> retried=<n> dropped=<n> mismatched=<n> duplicate=<n> unknown=<n> restarts=<n> rate=<n>/s seconds=<s> inflight=<n> seed=<seed> result=<PASS|FAIL>
```

| Field | Meaning |
|---|---|
| `sent` | payloads handed to the stack |
| `echoed` | payloads that came back with the same number and bytes |
| `ok` | delivery outcomes reported as ok (the acknowledgement arrived) |
| `failed` | delivery outcomes that are not ok: `retryExhausted` (no acknowledgement after the last resend) or `reset` |
| `retried` | outcomes that needed more than one attempt, which is the resends the delivery layer made |
| `dropped` | frames or packets the `--loss` option dropped on the PC side |
| `mismatched`, `duplicate`, `unknown` | echoes whose bytes are wrong, echoes that came back twice, and echoes whose number is not a payload of the run; all zero on a pass |
| `restarts` | times the peer lost the session, so the delivery layer started a new one |
| `rate` | echoes per second over the run, measured on the PC; see Timing |
| `seconds` | the length of the run |
| `inflight` | the in-flight limit of the run; see Pacing |
| `seed` | the seed of the run |
| `result` | `PASS` or `FAIL` |

Exit codes: 0 for `PASS`, 1 for `FAIL` (an echo missing, wrong or repeated, an outcome not ok, or a refused payload), 2 for a usage error or a
port that does not open. A `FAIL` run prints its counts on the same line, so the line says which check failed.

When echoes are missing (`echoed` is below `sent`) the failed run prints a second line, `board:`, with the board-side meaning. A missing echo
is either an echo the board dropped, because its echo queue was full (`echoDropped`), or an echo it gave up on, because no acknowledgement
came after the last resend on its side (`outcomesFailed`, with `retryExhausted`). A payload this side gave up on (`failed`) may never have
reached the board, and then leaves no board counter. The counters are read as described in What the board shows.

A run ends when every payload has its outcome and every echo is in. When a payload was given up on, its echo may never come, so the run
ends 3 seconds after the last outcome: the board's echoes still on their way arrive in that time. A payload given up on is no longer
counted as in flight, so the run goes on sending.

The expected result of a run without `--loss` is `sent=N echoed=N ok=N` with `retried=0`, every other count at zero, and `result=PASS`.
A run with `--loss 5` is expected to pass with `dropped` above zero. `retried` counts the payloads this side sent again, so it is above
zero when a dropped payload frame had to be resent. A dropped acknowledgement is a frame of this side too: the board then resends its echo,
the PC acknowledges that copy and does not deliver it twice. Neither side counts that resend: the PC did not send it, and the board's
status block has no resend counter.

## What the board shows

The board's status block is a volatile structure named `vubStatus` (`.demo/STM32G4/Application/DemoVub/Status/VubStatus.h`), read over SWD.
Its `stage` is 5 when the stacks are serving. `usbResult` and `serialResult` are the results of the USB start and the USART1 setup. The
`sessionSource` is 1 when the session values came from the RNG, and 2 when the fallback did. Each stack has its counters: `received`,
`echoed`, `echoRefused`, `echoDropped`, `outcomesOk`, `outcomesFailed`, `restarts`, the last statuses and the drop counters. A critical
error, when one is raised with `System::CriticalError`, is kept in `criticalMessage`, `criticalFile` and `criticalLine`.

### Reading the counters over SWD

The block is in RAM, so it is read while the board runs, and a reset clears it: read it before the board is reset. The address comes from
the ELF of the flashed build:

```sh
arm-none-eabi-nm build/RelSpeed-Vub/VubG431.elf | grep vubStatus
STM32_Programmer_CLI -c port=SWD -r32 0x<address> 86
```

The block is 344 bytes, which is 86 words, so `86` reads all of it. Use the address `nm` printed, and the path of the CLI from
`STM32_PROGRAMMER_CLI` when it is not on the PATH. Add `sn=<serial>` (`STM32_SWD_SN`) when more than one ST-LINK is connected. The words
are in the order of the struct, so the byte offset of a field is 4 times its word index:

| Offset | Field |
|---|---|
| 0 | `magic` |
| 4 | `stage` |
| 8, 12, 16, 20 | `consoleResult`, `serialResult`, `sessionSource`, `usbResult` |
| 24 | `uartErrors`: parity, noise, frame and overrun, 4 bytes each |
| 40 | the `uart` stack, 72 bytes |
| 112 | the `cdc` stack, 72 bytes |
| 184 | the `bulk` stack, 72 bytes |
| 256 | the `hid` stack, 72 bytes |
| 328 | `criticalSet`, then `criticalMessage`, `criticalFile` and `criticalLine` |

Each stack starts with its counters, in this order, at 4 bytes each: `session` (0), `received` (4), `echoed` (8), `echoRefused` (12),
`echoDropped` (16), `outcomesOk` (20), `outcomesFailed` (24), `restarts` (28), `lastSendStatus` (32) and `lastOutcomeStatus` (36). The eight
drop counters follow from 40: `ringFull`, `queueFull`, `tooLong`, `framingError`, `transformError`, `layerError`, `sendError` and `linkDown`.

| Counter | Meaning |
|---|---|
| `received` | payloads the stack's delivery layer passed up, that is, payloads the PC sent and the layer acknowledged |
| `echoed` | echoes the stack's delivery layer accepted for sending; this is not an acknowledgement |
| `echoRefused` | echoes the layer refused with a status other than busy; the echo is dropped |
| `echoDropped` | payloads the echo queue could not keep, because its four slots were full; the layer had acknowledged them, so the PC does not resend them |
| `outcomesOk` | echoes the PC acknowledged |
| `outcomesFailed` | echoes the board gave up on: `retryExhausted` (no acknowledgement after the last resend) or `reset` |
| `restarts` | sessions the board started again, because the PC lost the session |
| `lastSendStatus`, `lastOutcomeStatus` | the `ResultStatus` values of the last send and the last outcome |
| drop counters | frames or packets the stack dropped, by reason |

After a run that has nothing left in the echo queue, `received` equals `echoed` plus `echoRefused` plus `echoDropped`.

To read a failed run from the board: a non-zero `echoDropped` with the default `--inflight` points at the board's queue, and a non-zero
`outcomesFailed` means the board gave up on echoes it sent. Each run's counters are the counters since the board's last reset, so a second
run needs the counters of the first subtracted, or a reset before it.

## The requests check

`vubcheck --link uart --port COMn --requests` and `vubcheck --link cdc --port COMn --requests` run the requests demo. The board must be
built with `VHAL_VUB_MODE=Requests` (the demo's README); on the echo image the requests get no reply, and the run fails. The demo is a
simulated actuator, and its command set is in `Common/Protocols/VUB/.tool/common/ActuatorCommands.h`, which the device and the
PC both compile:

| Command | Kind | What the device does | What the check compares |
|---|---|---|---|
| `ActuatorCommand::set` (0x12) | request, final | counts a set and answers at once with the token and the level | the final's token and level; a set's final is ok or busy |
| `ActuatorCommand::sweep` (0x13) | request, interims, final, cancel | gives eight steps at most, one per step time, then the final; a cancel stops it and the final has the cancelled status; a finished sweep sends the Delivered event `sweepDone` | the interims in order (step1 to stepN); one end per sweep, done or cancelled or operationCancelled; a Delivered event for each done sweep; the cancel handler runs at most once per cancel sent; one sweep is open at a time |
| `ActuatorEvent::note` (0x42) | plain event, PC to device | counted in the counters reply | the device's note count against the notes sent |
| `ActuatorEvent::tick` (0x41) | plain event, device to PC | a running number every 500 ms while the requester is connected | the numbers rise by one; a gap only under `--loss` |
| built-in ping (0xF0) | ping of the layer | answers each ping; the reply echoes the padding | each ping ok; the round trips are summarised as the lowest, average and highest |
| `ActuatorCommand::kick` (0x14) | no reply | counts a kick | the kick's delivery outcome (ok) and the device's kick counter |
| `ActuatorCommand::nudge` (0x15) | fire | counts a nudge; no packet is resent | the device's nudge counter against the nudges sent |
| `ActuatorCommand::hang` (0x16) | request, final | counts the request and never finishes it; the ticket times out after 300 ms | the final is a timeout or busy; the device's hang counter |
| `ActuatorCommand::absent` (0x7F) | request, final | not served by the device | the final is notSupported |
| `ActuatorCommand::counters` (0x17) | request, final | answers the device's counters | read before and after the run; the difference is compared |

Each run draws its requests from `--seed`: sets 30 %, sweeps 15 %, kicks 15 %, nudges 15 %, hangs 10 % and absent requests 15 %. A sweep
is sent only when no other sweep is open, so its interims are its own. A third of the sweeps are cancelled, one twelfth each at three
points: right after the send (before the REQUEST is acknowledged), after the first interim, and after the final, where the cancel must
find no request (`notFound`). A ping is sent with every fifth request, one at a time, with no padding and then 16 bytes of padding
alternately; a note is sent with every fourth request. The pings have a deadline of 3000 ms: under `--loss` a packet may need three resends
of 200 ms in each direction, which the layer's 1000 ms default does not cover. The device counters count from the board's last reset, so the run
reads them before and after, and compares the difference.

The summary has one line:

```
vubcheck link=<link> requests sent=<n> finals=<n> ok=<n> timeout=<n> busy=<n> notSupported=<n> cancelled=<n> invalid=<n> other=<n> duplicate=<n> unknown=<n> mismatched=<n> interims=<n> interimErrors=<n> sweeps=<done>/<device> delivered=<n> cancelSent=<n> cancelRuns=<device> cancelledEnds=<n> cancelMissed=<n> sets=<ok>/<device> kicks=<ok>/<device> nudges=<sent>/<device> hangs=<admitted>/<device> notes=<sent>/<device> ticks=<n> tickGaps=<n> pings=<ok>/<sent> pingFailed=<n> rttMinUs=<n> rttAvgUs=<n> rttMaxUs=<n> refused=<n> lateReplies=<n> eventsLost=<n> dropped=<n> inflight=<n> loss=<K> seed=<seed> seconds=<s> result=<PASS|FAIL>
```

`ok`, `timeout`, `busy`, `notSupported`, `cancelled` (the layer's operationCancelled) and `invalid` count the finals by category; `other`
is any other result, such as a delivery that gave up (`retryExhausted`). `sweeps` shows the done sweeps the PC got and the device's count;
`delivered` is the Delivered events the PC got; `cancelSent` is the cancels the layer accepted, `cancelRuns` the cancel handler runs the
device counted, and `cancelledEnds` the sweeps that ended cancelled. `sets`, `kicks` show the finals that were ok and the device's count;
`nudges` and `hangs` show what was sent or admitted and what the device ran; `notes` the notes sent and counted. `ticks` and `tickGaps`
count the device's ticks and the gaps in their numbers. `refused`, `lateReplies` and `eventsLost` are the PC layer's counters (Counted).
The `rtt` values are microseconds over the pings that came back.

A pass needs every final in its expected category, no duplicate, unknown or mismatched reply, every interim in order, one end per sweep,
and the device's counters as above. Without `--loss` the done sweeps, the Delivered events and the device's sweep count are equal; each
cancel handler runs at most once per accepted cancel; the notes are counted exactly; the ticks rise by one, and there are at least two ticks a
second of the run, less two; and every ping comes back ok with no late reply. With `--loss` the counts are bounded, not equal, and gaps in the ticks
are allowed. A cancel that the device ended first is not an error: its end is then done. Exit codes: 0 for `PASS`, 1 for `FAIL`, 2 for a usage error or a port that does not open. `--loss K` drops every K-th
outgoing frame on the PC side, with the guard of The loss pattern, as the echo check does. The requests check does not have the echo check's pacing limit of 4 payloads; it
has `--inflight` up to 8, the requests the device's layer serves at once.

The device's requests counters are in the status block after the echo words, and only in the requests image (`VHAL_VUB_MODE=Requests`). The
echo image's block is unchanged, 344 bytes; the requests image's block is 396 bytes, 99 words:

| Offset | Field |
|---|---|
| 344, 348, 352, 356, 360 | `requests.sets`, `sweeps`, `kicks`, `nudges`, `hangs`: the device's counters |
| 364 | `requests.interims`: interims given |
| 368 | `requests.interimBusy`: steps that waited for a busy interim slot |
| 372 | `requests.sweepsExpired`: sweeps the ticket ended before their final |
| 376 | `requests.sweepsActive`: sweeps in progress |
| 380 | `requests.unclaimed`: payloads the requests layer did not take |
| 384, 388, 392 | `requests.cancels`, `notes`, `eventBusy`: cancel handler runs, notes counted, events the device could not send yet |

## The transfers

`vubcheck --link uart --port COMn --download N` and `vubcheck --link cdc --port COMn --download N` run a download: the device serves N
bytes of its pattern through the requests layer's transfer (`ActuatorCommand::download`, 0x18), and the PC writes them with `PatternSink`
and checks each byte against the pattern. `--upload N` runs the other direction: the PC sends its pattern through
`ActuatorCommand::upload` (0x19), and the device checks the bytes against the size the transfer declares. The board must be built with
`VHAL_VUB_MODE=Requests` (the same image as the requests check), and both stacks of the demo carry one transfer at a time, with a part
size of 24 bytes and three ranges in each ask.

The P4 demo (`--link bulk --target p4`, VubSdP4, `.demo/ESP32P4`) has the same transfers over its vendor bulk interface, with a microSD card
behind them. Its `--upload N` writes the N bytes into the card from byte 0 and does not check them, and its `--download N` reads the same
range back for the PC to check. The card's first N bytes are overwritten, so use a test card. Its chain is the F411's: the requests layer
over `LengthPrefix<2>`, with no delivery layer below it, a table CRC, 2048-byte parts and 2056-byte payloads, and 4 KB device rings (see the
F411 paragraph).

The F411 demo (`--link bulk --target f411`, VubPsramF411) has the same transfers over its vendor bulk interface, with a PSRAM behind them.
Its `--upload N` writes the N bytes into the PSRAM from offset 0 and does not check them, and its `--download N` reads the PSRAM back and
the PC checks it against the pattern. So the round trip is an upload of N bytes followed by a download of N bytes: the download is the
check of both. Its chain is `Requests` directly over `LengthPrefix<2>`, with no `Reliable` layer: USB bulk is reliable, and the requests
layer's transfers have their own credit, gap asks and CRC. The session of the requests layer is set on each end (the F411 from its unique ID
and cycle counter, the P4 from its random generator, the PC from the clock), so a run never takes a request of an earlier run. The sizes are `BulkTransferPartBytes`
2048, a multiple of 512 so an SD card reads whole sectors, and `BulkPayloadBytes` 2056, the 2048-byte part with the 4-byte PART header and
the 4-byte index width, which the requests layer's largest packet is (`.tool/common/ActuatorCommands.h`, with `static_assert`s that tie the
two). The device rings are 4096 bytes each, with IN transfers of 16 packets (1024 bytes at the 64-byte packets of the engine). The PC link's
`MaxPacket` is 2056 and the device link's bound is 2056. The transfer window is `BulkTransferWindow`, 32 parts (64 KB): the receiver asks
again when half the window is held, so a sink that writes 128 KB/s still asks every 256 ms. With the default window of 256 parts the next
ask waits for 256 KB, two seconds on the P4's card, and every upload there ended on the sender's deadline. Because nothing below the requests layer resends a packet,
`--loss` is refused with `--download` or `--upload` on `bulk`, before a port opens.

Each run is one transfer. The device answers a request for a slot that still runs a transfer of the same command with `busy` and the
PC retries it; a size its source or sink refuses is answered `refused`. The summary has one line:

```
vubcheck link=<link> transfer=<download|upload> bytes=<n> seconds=<s> rate=<B/s> finals=<n> final=<result> status=<status> mismatched=<n> dropped=<n> result=<PASS|FAIL>
```

`final` is the layer's result of the transfer's final and `status` the status the device's final carried; `mismatched` counts the bytes that
did not match the pattern; `dropped` counts the frames the PC side dropped for `--loss`. A pass needs exactly one final, its result ok with status `done` (1), a sink that accepted the transfer, and no mismatched byte. Exit codes are the
same as the requests check. The sizes are a usage error outside 1 to 16777216, and `--download` or `--upload` with `--requests`, or on
`hid`, or `bulk` without `--target f411` or `p4`, is refused before a port opens.

## The file commands

`--list PATH`, `--get PATH --out FILE` and `--upload-file FILE` run over the bulk link's requests layer, with no delivery layer below it,
as the transfers do. The P4 demo serves a read-only FAT volume on its microSD card through `FileService` (see the P4 README). The F411
demo serves no file commands, so `--list` and `--get` are refused for `--target f411` before a port opens. `--upload-file` sends the local
file's bytes through the upload request: the P4 demo releases the volume first, and the F411 demo keeps the bytes in its PSRAM. A file
of up to 16777216 bytes is sent; an upload of a large file can take longer than the default `--timeout` of 120 seconds, so give it one.

`--list PATH` prints one line per entry: `d` or `-` for the kind, the size in ten columns, the time as `YYYY-MM-DD hh:mm:ss` (a dash when
the entry has none), and the name, with a `~` after a name the device cut. Then the summary line.

`--get PATH --out FILE` writes the file into FILE. When FILE already holds the start of the file (fewer bytes than the file), the get resumes
from its size: the size and tag come from a listing of the parent directory, because the get's reply carries neither. A file the listing
does not show, or one that FILE is not smaller than, is got from the start. The summary's `bytes` is the file's size and `resumed` the bytes
FILE already had. A resumed get of a file does not pass yet (#149): the bytes land, and the final then times out.

Each file command is one run with one summary line. A refused request prints its status and `result=FAIL`. The file commands are refused
with `--loss`, `--requests`, `--download` or `--upload`, before a port opens. In Git Bash, set `MSYS_NO_PATHCONV=1`, or a path such as `/`
reaches vubcheck as a Windows path.

## Results

The two images of the demo, from `arm-none-eabi-size` of the RelSpeed preset build. Flash is text plus data, RAM is data plus bss:

| Image | Flash | Share of 128 KB | RAM |
|---|---:|---:|---:|
| echo | 113656 bytes | 86.7 % | 14124 bytes |
| requests | 115044 bytes | 87.8 % | 12020 bytes |

The echo image does not contain the requests code, so its size is the one of the link check alone. The requests image
holds the device's cancel handlers, its Delivered and plain events and the answer to the pings, in each of its two stacks. The responder
is instantiated once per stack, because each stack has its own handler list (the sweep handlers carry the stack's index). Its growth over
the image without these features is 18304 bytes of flash and 232 bytes of RAM. The requests image has no hardware run in this section yet.

Measured on 2026-11-24 on an STM32G431 with the RelSpeed image of this demo (113584 bytes of text, 14124 bytes of data and bss), and
vubcheck built with MinGW g++ 15.2 on Windows 11, with the default `--inflight 4`. USART1 goes through a CH343 adapter (COM3); the CDC port
was COM13. Each line is one vubcheck run; each run is a new PC stack against the board's running stack, so every run after the first on a
link also checks a restart of the PC side. After the runs without `--loss 3` the board's status block showed every echo acknowledged
(`outcomesOk` equal to `received` on each stack) and every drop counter and UART error at zero.

| Run | Sent | Echoed | ok | Failed | Retried | Dropped | Rate | Result |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| `uart --count 2000` | 2000 | 2000 | 2000 | 0 | 0 | 0 | 260 per second | PASS |
| `cdc --count 2000` | 2000 | 2000 | 2000 | 0 | 0 | 0 | 262 per second | PASS |
| `bulk --count 2000` | 2000 | 2000 | 2000 | 0 | 0 | 0 | 266 per second | PASS |
| `hid --count 2000` | 2000 | 2000 | 2000 | 0 | 0 | 0 | 345 per second | PASS |
| `uart`, `cdc`, `bulk`, `hid` again | 200 | 200 | 200 | 0 | 0 | 0 | 253 to 347 per second | PASS |
| `uart --loss 5` | 200 | 200 | 200 | 0 | 51 | 100 | 19 per second | PASS |
| `cdc --loss 5` | 200 | 200 | 200 | 0 | 51 | 100 | 19 per second | PASS |
| `bulk --loss 5` | 200 | 200 | 200 | 0 | 40 | 100 | 16 per second | PASS |
| `hid --loss 5` | 200 | 200 | 200 | 0 | 60 | 145 | 16 per second | PASS |
| `bulk --loss 3 --count 500` | 500 | 483 | 483 | 17 | 179 | 483 | 11 per second | FAIL |
| `hid --loss 3 --count 500` | 500 | 493 | 493 | 7 | 107 | 599 | 10 per second | FAIL |

With `--loss 5` one frame in five of the PC side is dropped, acknowledgements included, and every payload still arrives once. The rate is
limited by the PC loop and the window of 4 payloads in flight.

### Transfers over the bulk chain without Reliable (#148)

Measured on 2026-12-09 with the chain described above (no `Reliable`, 2048-byte parts, a 32-part window, the table CRC, 4 KB device rings)
and the PC bulk link with 16 KB transfers that waits on the link's events. The boards are those of the two sections below. Each line is
one run; every run had 0 dropped frames, final 0 and status 1 (`done`).

| Board | Run | Bytes | Seconds | Rate | Mismatched | Result |
|---|---|---:|---:|---:|---:|---|
| F411, PSRAM | `--upload 1048576` | 1048576 | 2.41 | 435630 B/s | - | PASS |
| F411, PSRAM | `--download 1048576` | 1048576 | 2.70 | 387943 B/s | 0 | PASS |
| F411, PSRAM | `--upload 4194304` | 4194304 | 10.08 | 416113 B/s | - | PASS |
| F411, PSRAM | `--download 4194304` | 4194304 | 10.78 | 389182 B/s | 0 | PASS |
| P4, microSD | `--upload 1048576`, three times | 1048576 | 7.89 to 8.20 | 127833 to 132844 B/s | - | PASS |
| P4, microSD | `--download 1048576`, three times | 1048576 | 0.99 to 1.00 | 1050545 to 1055512 B/s | 0 | PASS |

The F411 runs at 4 MB were made with the default 256-part window, the others with the 32-part window.

**What limits each rate.**
- **P4 download.** About 1.05 MB/s from the card, against about 1.15 MB/s for full-speed bulk IN (`Common/Protocols/USB` wiki, Measured Results).
- **F411 download.** It reads the PSRAM. A build of the same image whose source was 4 KB of RAM, its addresses wrapping, downloaded 1 MB at about 870000 B/s.
- **F411 upload.** About 415000 to 435000 B/s with either sink, RAM or PSRAM, so the device's receive path sets it.
- **P4 upload.** It follows the card's writes.

### After the stages, the receive ring and multi-packet OUT

Measured on 2026-12-09 on the same boards, with these changes:
- **The P4 demo stages transfers.** It reads ahead and writes behind through 64 KB stages, and runs the card at 40 MHz.
- **Both demos take more per OUT transfer and per Process.** Their bulk chains take a receive ring of two frames (`Actuator::BulkReceiveRingBytes`), and their vendor functions take 16-packet OUT transfers.
- **The PC link ends every write with a short packet.**
- **The F411 copies bytes faster.** It copies by words and ring runs, and the PSRAM window path has no per-byte work.
- **The FAT module reads whole sectors as runs.** Whole sectors go straight to the caller in one device read per contiguous run.

Rates in Mbit/s are the B/s rate times 8 / 1e6. Each line is one run, with 0 dropped frames and final 0.

| Board | Run | Bytes | Seconds | Rate | Mbit/s | Result |
|---|---|---:|---:|---:|---:|---|
| P4, microSD | `--upload-file` of the volume's first 1 MB, twice | 1048576 | 1.12 to 1.13 | 929876 to 934060 B/s | 7.4 to 7.5 | PASS |
| P4, microSD | `--download 1048576` | 1048576 | 1.03 | 1018208 B/s | 8.1 | the card holds the volume, not the pattern |
| P4, microSD | `--get /BIG.BIN`, twice | 8388608 | 9.16 to 9.17 | 914668 to 916238 B/s | 7.3 | PASS, identical |
| F411, PSRAM | `--upload 1048576`, twice | 1048576 | 1.35 to 1.36 | 769380 to 774895 B/s | 6.2 | PASS |
| F411, PSRAM | `--download 1048576`, twice | 1048576 | 2.04 to 2.05 | 510259 to 512789 B/s | 4.1 | PASS, 0 mismatched |

Before these changes the same runs gave:
- P4 upload 2.0 Mbit/s;
- P4 get 4.3 to 5.7 Mbit/s;
- F411 upload 3.5 Mbit/s;
- F411 download 3.1 Mbit/s.

**What limited them.**
- **P4 upload: the receive ring.** The demo's loop runs `Process` once per millisecond, and a `Process` takes at most the receive ring's free bytes from the link. The default ring of 256 bytes held the upload to 256 bytes per millisecond, a part every 8 ms.
- **P4 upload: one packet per OUT transfer.** A one-packet OUT transfer is armed again only after its completion, and the host retries after the NAK in between. That held the rate to about 8 packets per millisecond. With the ring alone a part arrived every 4 ms; with both changes, every 2 ms.
- **P4 get: 512-byte reads.** The FAT module read the file one 512-byte sector at a time, and a card read of 512 bytes runs at about 11 Mbit/s.
- **F411 download, still: the PSRAM.** The F411 download still follows the PSRAM, which the CPU reads at about 6.5 Mbit/s: a 12-byte chip-select window takes about 16 us.

### The F411 PSRAM through DMA windows (#150)

Measured on 2026-12-10 on the F411 above. Its PSRAM is marked ESP-PSRAM64H, whose CE# low maximum is 8 us (Espressif ESP-PSRAM64/64H
datasheet, 10.5 Table 10-5). The PSRAM windows now run on DMA2 with the SPI driving the chip select, and the driver sizes each window to
that 8 us bound at 48 MHz, less 1100 ns of measured per-window overhead (`ceMaxUs = 8`, `windowOverheadNs = 1100`). The image was
`VubPsramF411` at RelSpeed: 113028 bytes of text, 52 of data and 30880 of bss. Each line is one run, with 0 dropped frames and final 0.

| Board | Run | Bytes | Seconds | Rate | Mbit/s | Result |
|---|---|---:|---:|---:|---:|---|
| F411, PSRAM | `--upload 1048576` | 1048576 | 1.36 | 769464 B/s | 6.2 | PASS |
| F411, PSRAM | `--download 1048576` | 1048576 | 1.22 | 862323 B/s | 6.9 | PASS, 0 mismatched |
| F411, PSRAM | `--upload 4194304` | 4194304 | 5.42 | 774152 B/s | 6.2 | PASS |
| F411, PSRAM | `--download 4194304` | 4194304 | 4.83 | 869057 B/s | 7.0 | PASS, 0 mismatched |

The download rose from 4.1 to 7.0 Mbit/s, the rate the same image reached from RAM, so the PSRAM no longer limits it. The upload stays at
6.2 Mbit/s: the device's receive path sets it, as before.

### The file commands on the P4

Measured on 2026-12-09 on the P4 of the section below, with the volume a 16 MB FAT16 image made with `mkfs.fat` and a loop mount, and
written with `--upload-file` (16777216 bytes in 128.04 s, 131029 B/s, PASS). The volume holds an 8 MB file of random bytes, a 31-byte text
file, and a directory with files of 1, 511, 513, 4097 and 1048576 bytes and one with a long name. Each got file was compared with its
source with `cmp`.

| Run | Bytes | Seconds | Rate | Final | Status | Result |
|---|---:|---:|---:|---:|---:|---|
| `--list /` | 54 | 0.01 | - | 0 | 0 | PASS, 3 entries |
| `--list /Data` | 158 | 0.04 | - | 0 | 0 | PASS, 6 entries, the long name whole |
| `--get /BIG.BIN`, three times | 8388608 | 11.79 to 11.86 | 707365 to 711690 B/s | 0 | 0 | PASS, identical |
| `--get` of each file in `/Data` and of `/README.TXT` | 1 to 1048576 | 0.02 to 1.78 | - | 0 | 0 | PASS, identical |
| `--get /NOPE.BIN` | - | - | - | 0 | 1 (`notFound`) | FAIL, as it must |
| `--get /Data` | - | - | - | 0 | 3 (`isDirectory`) | FAIL, as it must |
| `--list /README.TXT` | - | - | - | 0 | 2 (`notDirectory`) | FAIL, as it must |
| `--get /BIG.BIN` resumed from 300000 or 3000000 bytes | 8388608 | 8.36 to 11.53 | - | 12 | 0 | FAIL (#149), the file identical |

**The rate of a get** follows the card. After the image was written, a raw `--download 1048576` of the same card ran at 727000 to 736000
B/s, with both this image and the one before the file commands. Before the image, the same download ran at about 1050000 B/s. So the get of
the 8 MB file runs at about 97 % of the card's raw rate for those blocks, and the FAT module costs little.

**Before the image**, `--list /` answered status 6 (`noVolume`): the card held the raw pattern.

### Transfers on the F411 with its PSRAM

These runs, and those of the P4 below, used the earlier chain: `ReliableOf<240, 4>`, 224-byte parts, 512-byte device rings, and a PC link
of 64-byte transfers whose loop slept 1 ms a round.

Measured on 2026-12-09 on an STM32F411CEU6 with an 8 MB APS6404L PSRAM on SPI1 at 48 MHz. The image was
`VubPsramF411` at RelSpeed: 108536 bytes of text, 52 of data and 9256 of bss. vubcheck was built with MinGW g++ on Windows 11 and talked to
the vendor bulk interface through WinUSB, at full speed. Each line is one run. The upload writes the pattern into the PSRAM from offset 0,
and the download of the same size reads it back and compares every byte, so a download that passes checks the upload before it, as long
as the range did not hold the pattern already: every upload writes the same pattern (#147).

| Run | Bytes | Seconds | Rate | Dropped | Mismatched | Result |
|---|---:|---:|---:|---:|---:|---|
| `--upload 65536` | 65536 | 2.62 | 25041 B/s | 0 | - | PASS |
| `--download 65536` | 65536 | 3.49 | 18783 B/s | 0 | 0 | PASS |
| `--upload 1048576` | 1048576 | 53.95 | 19437 B/s | 0 | - | PASS |
| `--download 1048576` | 1048576 | 61.22 | 17128 B/s | 0 | 0 | PASS |
| `--upload 65536 --loss 3` | 65536 | 6.92 | 9477 B/s | 182 | - | PASS |
| `--download 65536 --loss 3` | 65536 | 3.36 | 19480 B/s | 3 | 0 | PASS |
| `--upload 65536 --loss 5` | 65536 | 3.54 | 18528 B/s | 82 | - | PASS |
| `--download 65536 --loss 5` | 65536 | 3.71 | 17653 B/s | 1 | 0 | PASS |

The upload has no mismatched count on the PC; the download after it is its check. In a download the PC sends only the asks and the
acknowledgements, so `--loss` drops few frames there.

With 24-byte parts and 32-byte payloads (the chain of the UART check) the same 64 KB ran at 8229 B/s up and 12969 B/s down. Parts nine
times larger raised the rate about twice, so the part size is not the limit. The rate is that of this run through vubcheck's loop
(see Timing), not the capacity of the link: full-speed bulk carries far more.

### Transfers on the ESP32-P4 with a microSD card

Measured on 2026-12-09 on an ESP32-P4 (chip revision v1.3) with a 16 GB microSD card on SDMMC slot 0, 4-bit at 20 MHz. The card has
31116288 blocks. The image was `.demo/ESP32P4` built with ESP-IDF 5.5.2, 281584 bytes. The vendor bulk interface ran on the OTG HS core at
full speed, and vubcheck was the build of the F411 runs. The upload writes the pattern into the card from byte 0. The runs are in order.

| Run | Bytes | Seconds | Rate | Dropped | Final | Mismatched | Result |
|---|---:|---:|---:|---:|---:|---:|---|
| `--upload 65536`, the first after the card's power-up | 65536 | 3.65 | 17955 B/s | 0 | 12 | - | FAIL |
| `--download 65536` | 65536 | 5.04 | 12998 B/s | 0 | 0 | 1351 | FAIL |
| `--upload 1048576` | 1048576 | 51.66 | 20299 B/s | 0 | 12 | - | FAIL |
| `--download 1048576` | 1048576 | 65.29 | 16060 B/s | 0 | 0 | 1412 | FAIL |
| `--upload 65536` and `--download 65536`, three times | 65536 | 2.46 to 3.71 | 17661 to 26607 B/s | 0 | 0 | 0 | PASS |
| `--upload 65536` | 65536 | 2.52 | 26004 B/s | 0 | 0 | - | PASS |
| `--download 65536` | 65536 | 3.53 | 18547 B/s | 0 | 0 | 0 | PASS |
| `--upload 4194304` | 4194304 | 219.63 | 19097 B/s | 0 | 0 | - | PASS |
| `--download 4194304` | 4194304 | 255.22 | 16434 B/s | 0 | 0 | 0 | PASS |
| `--upload 65536 --loss 3` | 65536 | 7.22 | 9073 B/s | 181 | 0 | - | PASS |
| `--download 65536 --loss 3` | 65536 | 3.51 | 18658 B/s | 3 | 0 | 0 | PASS |
| `--upload 65536 --loss 5` | 65536 | 4.98 | 13170 B/s | 83 | 0 | - | PASS |
| `--download 65536 --loss 5` | 65536 | 3.30 | 19877 B/s | 1 | 0 | 0 | PASS |
| `--upload 1048576`, after a reboot | 1048576 | 54.73 | 19160 B/s | 0 | 12 | - | FAIL |
| `--download 1048576` | 1048576 | 63.56 | 16499 B/s | 0 | 0 | 0 | PASS, but the range held the pattern already |

**Final 12 is `ResultStatus::timeout`.** Three uploads of ten ended with it. Each ran its full length at the usual rate, and the timeout
came after the last part.

**Where the loop stalled.** The longest pass of the device loop was 95 ms in the 4 MB upload and 8.5 ms in a 64 KB one. In those
passes the card was busy with a write. The F411 with its PSRAM never ended an upload this way, so the slow sink is the difference. #147
holds the investigation.

**The card's supply.** Before any of these runs, the card did not answer at all: it timed out on its first ACMD41 after every reset of
the chip. An earlier program had left it in SPI mode, and on this board the card's VDD is the P4's LDO channel 4 with no other switch.
The demo now switches that supply off for a second before it probes the card (`.demo/ESP32P4/README.md`, The microSD card).

### The loss pattern

`--loss K` drops every K-th frame of the PC side, and the drop is periodic. A resend comes at a spacing of whole frames, and that
spacing can be a multiple of K: then the four attempts of one packet all fall on dropped frames, and `Retries(3)` gives up on a packet
the board would have taken. Under `--loss 3`, the host loopback (`test/TestVubBoardLoopback.cpp`) showed this for packets 71 (seed 1 of
the echo mode), 135 and 188 (seed 2) and 78 (seed 3): each of their four attempts was a dropped frame, and each attempt fell on a frame
whose number is a multiple of 3.

The results in the table above were measured with the periodic drop alone, before the guard, and they are not measured again.

So the drop keeps a frame when its packet, or the packet it acknowledges, has already lost `Retries(3)` frames (three). A packet then
always has one attempt through, and a give-up under `--loss` is a fault of the stack, not of the pattern. The rule reads the two-byte
sequence layout of the board chains. The frame counts stay as they are: a kept frame is sent, and the summary's `dropped` counts only the
frames that were dropped.

Under `--loss 3` the echo check passes on each of six seeds of the loopback, and so does the requests check. The requests have a reply
deadline of 3000 ms, because a request can take its four attempts (600 ms) to arrive, and its final can then wait for a free place in the
device's window, which the lost acknowledgements of the PC hold. With a deadline of 1000 ms three of 24 runs of seed 5 ended one `set` with
`timeout` although the device had run it; with 5000 ms none of 24 did.

### Host loopback

`test/TestVubBoardLoopback.cpp` runs the PC side of this check (the chains and the runs of `src/`) against the demo's device stacks over
an in-memory UART line, with the device on a thread of its own. It needs no board. The vubcheck build above builds it as
`vubcheckLoopbackTest`, with the include folders it needs (the shim folder gives its `VHALConfig.h`), and `ctest` in the build folder runs
it in each mode with loss 0 and seeds 1 to 3. A run by hand:

```sh
cmake --build build/vubcheck
ctest --test-dir build/vubcheck
build/vubcheck/vubcheckLoopbackTest echo|requests|download|upload LOSS SEED... [-trace]
```

Each run prints the summary line of `vubcheck`. `-trace` adds one line per frame the PC side wrote, the frames that were dropped, the
packets without a device acknowledgement, and the per-kind tallies of the requests check. Results of this build, seeds 1 to 6, 200 payloads
or requests each:

| Mode | Loss | Result |
|---|---|---|
| echo | 0 | 6 of 6 PASS, `retried=0` |
| echo | 3 | 6 of 6 PASS, `retried` 57 to 79 |
| requests | 0 | 12 of 12 PASS (seeds 1 to 12) |
| requests | 3 | 12 of 12 PASS (seeds 1 to 12), `pingFailed=0` and no mismatch |
| download | 0 | 3 of 3 PASS (seeds 1 to 3), 5000 bytes each, `mismatched=0` |
| download | 3, 4 | 3 of 3 PASS each (seeds 1 to 3) |
| upload | 0 | 3 of 3 PASS (seeds 1 to 3), 5000 bytes each, `mismatched=0` |
| upload | 3, 4 | 3 of 3 PASS each (seeds 1 to 3) |

`--loss` drops only the PC's outgoing frames, so the device's ticks are not dropped and `tickGaps` stays at zero in these runs. The round trips
under loss reach about one second, which the 3000 ms ping deadline covers.

## Notes

- The session values differ on every boot when `sessionSource` is 1: the RNG gives four words, and each stack takes the low 16 bits
  of one of them. The fallback (2) can repeat across boots, so a check that reboots the board needs the RNG source.
- The status block is refreshed every 100 ms, so its counters can lag the last echo by that much.
- A board that is not flashed with this demo has no `1209:0007` device and no COM port for the bulk and HID checks.
