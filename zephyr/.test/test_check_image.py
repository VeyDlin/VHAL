"""Unit tests of zephyr/check_image.py. Each test writes a small hex, config and devicetree text and runs the script as a process."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPT: Path = Path(__file__).resolve().parents[1] / "check_image.py"
CLEAN_CONFIG: str = "CONFIG_CLOCK_CONTROL_NRF_K32SRC_RC=y\n"
CLEAN_DTS: str = "/ {\n\tchosen {\n\t\tzephyr,code-partition = &code_partition;\n\t};\n};\n"


def hex_record(address: int, data: bytes, record_type: int = 0) -> str:
    body: list[int] = [len(data), (address >> 8) & 0xFF, address & 0xFF, record_type, *data]
    checksum: int = (-sum(body)) & 0xFF
    return ":" + "".join(f"{value:02X}" for value in [*body, checksum])


def linear_address(upper: int) -> str:
    return hex_record(0, upper.to_bytes(2, "big"), 4)


def end_of_file() -> str:
    return hex_record(0, b"", 1)


def run_check(hex_text: str, config_text: str, dts_text: str) -> subprocess.CompletedProcess[str]:
    with tempfile.TemporaryDirectory() as folder:
        hex_path: Path = Path(folder) / "zephyr.hex"
        config_path: Path = Path(folder) / ".config"
        dts_path: Path = Path(folder) / "zephyr.dts"
        hex_path.write_text(hex_text + "\n", encoding="utf-8")
        config_path.write_text(config_text, encoding="utf-8")
        dts_path.write_text(dts_text, encoding="utf-8")

        return subprocess.run(
            [
                sys.executable,
                "-I",
                str(SCRIPT),
                "--hex",
                str(hex_path),
                "--config",
                str(config_path),
                "--dts",
                str(dts_path),
            ],
            capture_output=True,
            text=True,
            check=False,
        )


class CheckImageTest(unittest.TestCase):
    def test_clean_image_passes(self) -> None:
        hex_text: str = "\n".join(
            [
                linear_address(0x0002),
                hex_record(0x6000, bytes([0x01, 0x02, 0x03, 0x04])),
                end_of_file(),
            ]
        )

        result: subprocess.CompletedProcess[str] = run_check(hex_text, CLEAN_CONFIG, CLEAN_DTS)

        self.assertEqual(result.returncode, 0, result.stdout)

    def test_uicr_record_fails(self) -> None:
        hex_text: str = "\n".join(
            [
                linear_address(0x1000),
                hex_record(0x1200, bytes([0xFF, 0xFF])),
                end_of_file(),
            ]
        )

        result: subprocess.CompletedProcess[str] = run_check(hex_text, CLEAN_CONFIG, CLEAN_DTS)

        self.assertEqual(result.returncode, 1)
        self.assertIn("UICR", result.stdout)

    def test_low_address_fails(self) -> None:
        hex_text: str = "\n".join(
            [
                linear_address(0x0002),
                hex_record(0x5FF0, bytes([0x00, 0x00, 0x00, 0x00])),
                end_of_file(),
            ]
        )

        result: subprocess.CompletedProcess[str] = run_check(hex_text, CLEAN_CONFIG, CLEAN_DTS)

        self.assertEqual(result.returncode, 1)

    def test_extended_linear_address_handled(self) -> None:
        hex_text: str = "\n".join(
            [
                linear_address(0x1000),
                hex_record(0x1000, bytes([0x00])),
                end_of_file(),
            ]
        )

        result: subprocess.CompletedProcess[str] = run_check(hex_text, CLEAN_CONFIG, CLEAN_DTS)

        self.assertEqual(result.returncode, 1)
        self.assertIn("0x10001000", result.stdout)

    def test_config_lock_fails(self) -> None:
        clean_hex: str = "\n".join([linear_address(0x0002), hex_record(0x6000, bytes([0x01])), end_of_file()])

        for option in ["CONFIG_NRF_APPROTECT_LOCK", "CONFIG_GPIO_AS_PINRESET", "CONFIG_NFCT_PINS_AS_GPIOS"]:
            with self.subTest(option=option):
                result: subprocess.CompletedProcess[str] = run_check(clean_hex, f"{option}=y\n", CLEAN_DTS)

                self.assertEqual(result.returncode, 1)
                self.assertIn(option, result.stdout)

    def test_dts_property_fails(self) -> None:
        clean_hex: str = "\n".join([linear_address(0x0002), hex_record(0x6000, bytes([0x01])), end_of_file()])

        for property_text in ["gpio-as-nreset;", "nfct-pins-as-gpios;"]:
            with self.subTest(property=property_text):
                dts_text: str = f"/ {{\n\tuicr {{\n\t\t{property_text}\n\t}};\n}};\n"

                result: subprocess.CompletedProcess[str] = run_check(clean_hex, CLEAN_CONFIG, dts_text)

                self.assertEqual(result.returncode, 1)


if __name__ == "__main__":
    unittest.main()
