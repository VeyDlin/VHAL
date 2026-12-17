"""Checks a built nRF52840 image against the rules of the owner's board.

Usage: python zephyr/check_image.py --hex FILE --config FILE --dts FILE

The image may hold no record in UICR (0x10001000 to 0x10001FFF) and no record below the application at 0x26000. The build's
.config may not set an option, and its zephyr.dts may not name a property, that makes Zephyr write UICR at boot.
Exit 0 when the image is safe. Exit 1 with one line per problem.
"""

import argparse
import re
import sys
from pathlib import Path

APPLICATION_START: int = 0x26000
UICR_FIRST: int = 0x10001000
UICR_LAST: int = 0x10001FFF
FORBIDDEN_CONFIG: tuple[str, ...] = (
    "CONFIG_NRF_APPROTECT_LOCK",
    "CONFIG_GPIO_AS_PINRESET",
    "CONFIG_NFCT_PINS_AS_GPIOS",
)
FORBIDDEN_PROPERTIES: tuple[str, ...] = ("gpio-as-nreset", "nfct-pins-as-gpios")


def check_hex(text: str) -> list[str]:
    problems: list[str] = []
    base: int = 0

    for number, raw_line in enumerate(text.splitlines(), start=1):
        line: str = raw_line.strip()
        if not line:
            continue
        if not line.startswith(":"):
            problems.append(f"hex line {number}: no start code")
            continue

        try:
            body: bytes = bytes.fromhex(line[1:])
        except ValueError:
            problems.append(f"hex line {number}: not hexadecimal")
            continue

        if len(body) < 5 or len(body) != body[0] + 5:
            problems.append(f"hex line {number}: bad length")
            continue
        if sum(body) & 0xFF != 0:
            problems.append(f"hex line {number}: bad checksum")
            continue

        count: int = body[0]
        offset: int = (body[1] << 8) | body[2]
        record_type: int = body[3]
        data: bytes = body[4 : 4 + count]

        if record_type == 0x02:
            base = ((data[0] << 8) | data[1]) << 4
        elif record_type == 0x04:
            base = ((data[0] << 8) | data[1]) << 16
        elif record_type == 0x00 and count > 0:
            start: int = base + offset
            if start < APPLICATION_START:
                problems.append(f"hex line {number}: record at 0x{start:08X} is below the application at 0x26000")
            if start <= UICR_LAST and start + count > UICR_FIRST:
                problems.append(f"hex line {number}: record at 0x{start:08X} is in UICR (0x10001000-0x10001FFF)")

    return problems


def check_config(text: str) -> list[str]:
    problems: list[str] = []
    for number, raw_line in enumerate(text.splitlines(), start=1):
        for option in FORBIDDEN_CONFIG:
            if raw_line.strip() == f"{option}=y":
                problems.append(f"config line {number}: {option} is set, and it makes Zephyr write UICR")
    return problems


def check_dts(text: str) -> list[str]:
    problems: list[str] = []
    for property_name in FORBIDDEN_PROPERTIES:
        for match in re.finditer(rf"{re.escape(property_name)}\s*;", text):
            number: int = text.count("\n", 0, match.start()) + 1
            problems.append(f"dts line {number}: {property_name} is set, and it makes Zephyr write UICR")
    return problems


def main(argv: list[str]) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description="Checks a built nRF52840 image.")
    parser.add_argument("--hex", type=Path, required=True, help="the image, Intel HEX")
    parser.add_argument("--config", type=Path, required=True, help="the build's .config")
    parser.add_argument("--dts", type=Path, required=True, help="the build's zephyr.dts")
    arguments: argparse.Namespace = parser.parse_args(argv)

    problems: list[str] = []
    problems += check_hex(arguments.hex.read_text(encoding="utf-8"))
    problems += check_config(arguments.config.read_text(encoding="utf-8"))
    problems += check_dts(arguments.dts.read_text(encoding="utf-8"))

    for problem in problems:
        print(problem)
    if problems:
        return 1

    print("ok: the image is clear of UICR and of the bootloader area")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
