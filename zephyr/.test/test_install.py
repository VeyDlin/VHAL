"""Unit tests of zephyr/install.py. They use no network: the commands are planned and run through a stub runner."""

import contextlib
import io
import os
import stat
import sys
import tempfile
import unittest
from pathlib import Path
from typing import Any, Callable

ZEPHYR_FOLDER: Path = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ZEPHYR_FOLDER))

import install  # noqa: E402


def answer_with(answer: str) -> Callable[[str], str]:
    def read_line(prompt: str) -> str:
        return answer

    return read_line


class SelectProfileTest(unittest.TestCase):
    versions: dict[str, Any]

    def setUp(self) -> None:
        self.versions = install.load_versions(ZEPHYR_FOLDER / "versions.json")

    def test_select_profile_zephyr(self) -> None:
        profile: dict[str, Any] = install.select_profile(self.versions, "zephyr", [])

        self.assertTrue(profile["manifest"].endswith("zephyrproject-rtos/zephyr"))
        self.assertEqual(profile["revision"], "v4.5.0")
        self.assertEqual(profile["closed"], [])

    def test_select_profile_zigbee_needs_nordic(self) -> None:
        with self.assertRaises(ValueError):
            install.select_profile(self.versions, "zephyr", ["zigbee"])


class ConsentTest(unittest.TestCase):
    closed: list[dict[str, str]] = [
        {
            "project": "nrfxlib",
            "what": "SoftDevice Controller, MPSL and the other Nordic libraries",
            "licence": "https://github.com/nrfconnect/sdk-nrfxlib/blob/v3.4.2/LICENSE",
        },
    ]

    def test_consent_not_asked_without_closed(self) -> None:
        asked: list[str] = []

        def read_line(prompt: str) -> str:
            asked.append(prompt)
            return "no"

        self.assertTrue(install.ask_consent([], False, read_line))
        self.assertEqual(asked, [])

    def test_consent_requires_exact_yes(self) -> None:
        self.assertFalse(install.ask_consent(self.closed, False, answer_with("y")))
        self.assertFalse(install.ask_consent(self.closed, False, answer_with("YES ")))
        self.assertTrue(install.ask_consent(self.closed, False, answer_with("yes")))


class PlanCommandsTest(unittest.TestCase):
    versions: dict[str, Any]
    workspace: Path

    def setUp(self) -> None:
        self.versions = install.load_versions(ZEPHYR_FOLDER / "versions.json")
        self.workspace = Path("workspace")

    def test_plan_fresh_workspace(self) -> None:
        profile: dict[str, Any] = install.select_profile(self.versions, "zephyr", [])
        commands: list[list[str]] = install.plan_commands(profile, self.versions["sdk"], self.workspace, None)

        self.assertEqual(commands[0][1:3], ["-m", "venv"])
        self.assertIn("west", commands[1])
        self.assertIn("install", commands[1])

        repo: str = str(self.workspace / "zephyr")
        clones: list[list[str]] = [command for command in commands if "clone" in command]
        self.assertEqual(len(clones), 1)
        self.assertEqual(
            clones[0][1:],
            ["clone", "--branch", profile["revision"], "--depth", "1", profile["manifest"], repo],
        )

        inits: list[list[str]] = [command for command in commands if "init" in command]
        self.assertEqual(len(inits), 1)
        init: list[str] = inits[0]
        self.assertEqual(init[init.index("init") + 1 :], ["-l", repo])

        filters: list[list[str]] = [command for command in commands if "manifest.project-filter" in command]
        self.assertEqual(len(filters), 1)
        self.assertEqual(filters[0][4:6], ["--", "manifest.project-filter"])
        self.assertTrue(filters[0][-1].startswith("-.*,"))
        for project in profile["projects"]:
            self.assertIn(f"+{project}", filters[0][-1].split(","))

        clone: int = commands.index(clones[0])
        self.assertLess(clone, commands.index(init))
        self.assertLess(commands.index(init), commands.index(filters[0]))

        updates: list[int] = [index for index, command in enumerate(commands) if "update" in command]
        requirements: list[int] = [
            index
            for index, command in enumerate(commands)
            if command[-1] == str(self.workspace / "zephyr" / "scripts" / "requirements.txt")
        ]
        sdks: list[int] = [index for index, command in enumerate(commands) if "sdk" in command]
        self.assertEqual(len(updates), 1)
        self.assertEqual(len(requirements), 1)
        self.assertEqual(len(sdks), 1)
        self.assertLess(commands.index(filters[0]), updates[0])
        self.assertLess(updates[0], requirements[0])
        self.assertLess(requirements[0], sdks[0])
        sdk_command: list[str] = commands[sdks[0]]
        self.assertEqual(sdk_command[sdk_command.index("--version") + 1], "1.0.1")
        self.assertEqual(sdk_command[sdk_command.index("-t") + 1], "arm-zephyr-eabi")
        self.assertIn("-d", sdk_command)

    def test_update_is_shallow_for_zephyr_only(self) -> None:
        for sdk, expected in (("zephyr", ["--narrow", "-o=--depth=1"]), ("nordic", [])):
            profile: dict[str, Any] = install.select_profile(self.versions, sdk, [])
            commands: list[list[str]] = install.plan_commands(profile, self.versions["sdk"], self.workspace, None)
            updates: list[list[str]] = [command for command in commands if "update" in command]
            self.assertEqual(updates[0][updates[0].index("update") + 1 :], expected)

    def test_rerun_same_profile_skips_init(self) -> None:
        profile: dict[str, Any] = install.select_profile(self.versions, "zephyr", [])
        state: dict[str, Any] = {"profile": "zephyr", "complete": True}
        commands: list[list[str]] = install.plan_commands(
            profile,
            self.versions["sdk"],
            self.workspace,
            state,
            checkout_pinned=True,
            west_configured=True,
        )

        for command in commands:
            self.assertNotIn("init", command)
            self.assertNotIn("clone", command)
        self.assertTrue(any("update" in command for command in commands))

    def test_rerun_skips_sdk_when_in_place(self) -> None:
        profile: dict[str, Any] = install.select_profile(self.versions, "zephyr", [])
        commands: list[list[str]] = install.plan_commands(
            profile,
            self.versions["sdk"],
            self.workspace,
            {"profile": "zephyr", "complete": True},
            checkout_pinned=True,
            west_configured=True,
            sdk_pinned_in_place=True,
        )

        self.assertFalse(any("sdk" in command for command in commands))

    def test_sdk_installed_when_folder_missing(self) -> None:
        profile: dict[str, Any] = install.select_profile(self.versions, "zephyr", [])
        commands: list[list[str]] = install.plan_commands(
            profile,
            self.versions["sdk"],
            self.workspace,
            {"profile": "zephyr", "complete": True},
            checkout_pinned=True,
            west_configured=True,
            sdk_pinned_in_place=False,
        )

        self.assertEqual(len([command for command in commands if "sdk" in command]), 1)

    def test_rerun_checkout_at_pin_skips_clone(self) -> None:
        profile: dict[str, Any] = install.select_profile(self.versions, "zephyr", [])
        missing_config: list[list[str]] = install.plan_commands(
            profile,
            self.versions["sdk"],
            self.workspace,
            None,
            checkout_pinned=True,
            west_configured=False,
        )
        configured: list[list[str]] = install.plan_commands(
            profile,
            self.versions["sdk"],
            self.workspace,
            None,
            checkout_pinned=True,
            west_configured=True,
        )

        for command in missing_config + configured:
            self.assertNotIn("clone", command)
        self.assertEqual(len([command for command in missing_config if "init" in command]), 1)
        self.assertEqual(len([command for command in configured if "init" in command]), 0)

    def test_rerun_other_profile_refused(self) -> None:
        profile: dict[str, Any] = install.select_profile(self.versions, "zephyr", [])
        state: dict[str, Any] = {"profile": "nordic", "complete": True}

        with self.assertRaises(ValueError) as context:
            install.plan_commands(profile, self.versions["sdk"], self.workspace, state)

        self.assertIn("nordic", str(context.exception))
        self.assertIn("zephyr", str(context.exception))


class StateTest(unittest.TestCase):
    def test_state_round_trip(self) -> None:
        state: dict[str, Any] = {"profile": "zephyr", "revision": "v4.5.0", "complete": True}

        with tempfile.TemporaryDirectory() as folder:
            workspace: Path = Path(folder)
            self.assertIsNone(install.read_state(workspace))
            install.write_state(workspace, state)
            self.assertEqual(install.read_state(workspace), state)


class SdkInPlaceTest(unittest.TestCase):
    sdk: dict[str, Any] = {"version": "1.0.1", "toolchains": ["arm-zephyr-eabi"]}

    def test_sdk_in_place_needs_the_toolchain_and_the_version(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            sdk_dir: Path = Path(folder) / "zephyr-sdk-1.0.1"

            self.assertFalse(install.sdk_in_place(sdk_dir, self.sdk))

            (sdk_dir / "gnu" / "arm-zephyr-eabi").mkdir(parents=True)
            self.assertTrue(install.sdk_in_place(sdk_dir, self.sdk))

            (sdk_dir / "sdk_version").write_text("1.0.0\n", encoding="utf-8")
            self.assertFalse(install.sdk_in_place(sdk_dir, self.sdk))

            (sdk_dir / "sdk_version").write_text("1.0.1\n", encoding="utf-8")
            self.assertTrue(install.sdk_in_place(sdk_dir, self.sdk))


class EnvScriptTest(unittest.TestCase):
    def test_env_sh_uses_posix_paths_and_the_venv_of_the_platform(self) -> None:
        sdk: dict[str, Any] = {"version": "1.0.1", "toolchains": ["arm-zephyr-eabi"]}
        workspace: Path = Path("D:/Personal/zephyr-workspace")

        text: str = install.env_sh_text(workspace, sdk, False)

        self.assertNotIn("\\", text)
        self.assertIn("export ZEPHYR_BASE=\"D:/Personal/zephyr-workspace/zephyr\"", text)
        self.assertIn("export ZEPHYR_SDK_INSTALL_DIR=\"D:/Personal/zephyr-workspace/zephyr-sdk-1.0.1\"", text)
        folder: str = "Scripts" if os.name == "nt" else "bin"
        self.assertIn(f"D:/Personal/zephyr-workspace/.venv/{folder}/activate", text)
        self.assertNotIn("BSIM", text)

    def test_env_sh_exports_the_simulator_when_it_is_in_the_workspace(self) -> None:
        sdk: dict[str, Any] = {"version": "1.0.1", "toolchains": ["arm-zephyr-eabi"]}
        workspace: Path = Path("D:/Personal/zephyr-workspace")

        text: str = install.env_sh_text(workspace, sdk, True)

        self.assertIn("export BSIM_OUT_PATH=\"D:/Personal/zephyr-workspace/tools/bsim\"", text)
        self.assertIn("export BSIM_COMPONENTS_PATH=\"D:/Personal/zephyr-workspace/tools/bsim/components/\"", text)


class CheckoutTest(unittest.TestCase):
    def test_checkout_at_pin_compares_head_with_the_tag(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            repo: Path = Path(folder) / "zephyr"
            repo.mkdir()

            def answers(head: str, pinned: str) -> Callable[[list[str]], str | None]:
                def query(command: list[str]) -> str | None:
                    if command[-1] == "HEAD":
                        return head
                    return pinned

                return query

            self.assertTrue(install.checkout_at_pin(repo, "v4.5.0", answers("abc", "abc")))
            self.assertFalse(install.checkout_at_pin(repo, "v4.5.0", answers("abc", "def")))
            self.assertFalse(install.checkout_at_pin(repo, "v4.5.0", lambda command: None))
            self.assertFalse(install.checkout_at_pin(Path(folder) / "absent", "v4.5.0", answers("abc", "abc")))

    def test_repo_name_is_the_last_part_of_the_manifest(self) -> None:
        self.assertEqual(install.repo_name("https://github.com/zephyrproject-rtos/zephyr"), "zephyr")
        self.assertEqual(install.repo_name("https://github.com/nrfconnect/sdk-nrf/"), "sdk-nrf")


class RemoveTreeTest(unittest.TestCase):
    def test_remove_tree_clears_read_only_files(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            workspace: Path = Path(folder)
            pack: Path = workspace / "zephyr" / "objects" / "pack.idx"
            pack.parent.mkdir(parents=True)
            pack.write_bytes(b"x")
            pack.chmod(stat.S_IREAD)

            install.remove_tree(workspace / "zephyr", workspace)

            self.assertFalse((workspace / "zephyr").exists())

    def test_remove_tree_refuses_paths_outside_the_workspace(self) -> None:
        with tempfile.TemporaryDirectory() as outer:
            workspace: Path = Path(outer) / "workspace"
            outside: Path = Path(outer) / "elsewhere"
            workspace.mkdir()
            outside.mkdir()

            with self.assertRaises(ValueError):
                install.remove_tree(outside, workspace)
            with self.assertRaises(ValueError):
                install.remove_tree(workspace, workspace)
            self.assertTrue(outside.exists())


class RunCommandsTest(unittest.TestCase):
    def test_run_commands_stops_on_failure(self) -> None:
        codes: list[int] = [0, 2, 0]
        calls: list[list[str]] = []

        def runner(command: list[str]) -> int:
            calls.append(command)
            return codes[len(calls) - 1]

        result: int = install.run_commands([["first"], ["second"], ["third"]], runner)

        self.assertEqual(result, 2)
        self.assertEqual(len(calls), 2)


class AddOnTest(unittest.TestCase):
    versions: dict[str, Any]

    def setUp(self) -> None:
        self.versions = install.load_versions(ZEPHYR_FOLDER / "versions.json")

    def test_bluetooth_security_adds_its_projects(self) -> None:
        profile: dict[str, Any] = install.select_profile(self.versions, "zephyr", ["bluetooth-security"])

        self.assertEqual(profile["name"], "zephyr")
        self.assertEqual(profile["addons"], ["bluetooth-security"])
        self.assertIn("mbedtls", profile["projects"])
        self.assertIn("tf-psa-crypto", profile["projects"])
        for project in self.versions["zephyr"]["projects"]:
            self.assertIn(project, profile["projects"])

    def test_add_on_needs_its_sdk(self) -> None:
        for name in ["bluetooth-security", "radio-simulator"]:
            with self.subTest(add_on=name):
                with self.assertRaises(ValueError) as context:
                    install.select_profile(self.versions, "nordic", [name])

                self.assertIn(f"--with {name} needs --sdk zephyr", str(context.exception))

    def test_zigbee_keeps_its_profile(self) -> None:
        profile: dict[str, Any] = install.select_profile(self.versions, "nordic", ["zigbee"])

        self.assertEqual(profile["name"], "nordic-zigbee")
        self.assertEqual(len(profile["closed"]), 2)
        self.assertEqual(profile["projects"], [])

    def test_zigbee_still_needs_nordic(self) -> None:
        with self.assertRaises(ValueError) as context:
            install.select_profile(self.versions, "zephyr", ["zigbee"])

        self.assertIn("--with zigbee needs --sdk nordic", str(context.exception))

    def test_unknown_add_on_refused(self) -> None:
        with self.assertRaises(ValueError) as context:
            install.select_profile(self.versions, "zephyr", ["nothing"])

        self.assertIn("unknown add-on: nothing", str(context.exception))

    def test_several_add_ons_give_each_project_once(self) -> None:
        profile: dict[str, Any] = install.select_profile(
            self.versions,
            "zephyr",
            ["bluetooth-security", "radio-simulator", "bluetooth-security"],
        )

        self.assertEqual(profile["addons"], ["bluetooth-security", "radio-simulator"])
        self.assertEqual(len(profile["projects"]), len(set(profile["projects"])))
        self.assertIn("mbedtls", profile["projects"])
        self.assertIn("babblesim_base", profile["projects"])
        self.assertIn("nrf_hw_models", profile["projects"])

    def test_add_on_lists_live_in_versions_json(self) -> None:
        source: str = (ZEPHYR_FOLDER / "install.py").read_text(encoding="utf-8")

        for name in ["mbedtls", "tf-psa-crypto", "babblesim_base", "nrf_hw_models"]:
            self.assertNotIn(name, source)
        for name, add_on in self.versions["addons"].items():
            with self.subTest(add_on=name):
                self.assertIn(add_on["sdk"], ["zephyr", "nordic"])


class RecordedAddOnTest(unittest.TestCase):
    versions: dict[str, Any]
    sdk: dict[str, Any]

    def setUp(self) -> None:
        self.versions = install.load_versions(ZEPHYR_FOLDER / "versions.json")
        self.sdk = self.versions["sdk"]

    def make_workspace(self, folder: str) -> Path:
        workspace: Path = Path(folder)
        (workspace / "zephyr").mkdir()
        (workspace / "zephyr-sdk-1.0.1").mkdir()
        return workspace

    def test_check_reports_a_project_not_recorded(self) -> None:
        base: dict[str, Any] = install.select_profile(self.versions, "zephyr", [])
        with tempfile.TemporaryDirectory() as folder:
            workspace: Path = self.make_workspace(folder)
            install.write_state(workspace, install.pinned_summary(base, self.sdk) | {"complete": True})
            requested: dict[str, Any] = install.select_profile(self.versions, "zephyr", ["bluetooth-security"])

            output: io.StringIO = io.StringIO()
            with contextlib.redirect_stdout(output):
                code: int = install.check_workspace(workspace, requested, self.sdk)

        self.assertEqual(code, 1)
        self.assertIn("mismatch: the project mbedtls is not in the recorded list", output.getvalue())

    def test_check_passes_with_the_recorded_projects(self) -> None:
        profile: dict[str, Any] = install.select_profile(self.versions, "zephyr", ["bluetooth-security"])
        with tempfile.TemporaryDirectory() as folder:
            workspace: Path = self.make_workspace(folder)
            install.write_state(workspace, install.pinned_summary(profile, self.sdk) | {"complete": True})

            with contextlib.redirect_stdout(io.StringIO()):
                code: int = install.check_workspace(workspace, profile, self.sdk)

        self.assertEqual(code, 0)

    def test_check_reads_an_older_state_as_before(self) -> None:
        base: dict[str, Any] = install.select_profile(self.versions, "zephyr", [])
        with tempfile.TemporaryDirectory() as folder:
            workspace: Path = self.make_workspace(folder)
            install.write_state(workspace, install.pinned_summary(base, self.sdk) | {"complete": True})

            with contextlib.redirect_stdout(io.StringIO()):
                code: int = install.check_workspace(workspace, base, self.sdk)

        self.assertEqual(code, 0)

    def test_recorded_add_ons_stay_active(self) -> None:
        recorded: dict[str, Any] = install.select_profile(self.versions, "zephyr", ["bluetooth-security"])
        state: dict[str, Any] = install.pinned_summary(recorded, self.sdk) | {"complete": True}
        state["addons"] = ["bluetooth-security"]

        profile: dict[str, Any] = install.carry_recorded_add_ons(
            install.select_profile(self.versions, "zephyr", []),
            self.versions,
            state,
        )

        self.assertIn("mbedtls", profile["projects"])
        self.assertEqual(profile["addons"], ["bluetooth-security"])
        self.assertEqual(profile["name"], "zephyr")

    def test_older_state_carries_no_add_on(self) -> None:
        base: dict[str, Any] = install.select_profile(self.versions, "zephyr", [])
        state: dict[str, Any] = install.pinned_summary(base, self.sdk) | {"complete": True}

        profile: dict[str, Any] = install.carry_recorded_add_ons(base, self.versions, state)

        self.assertEqual(profile["projects"], base["projects"])
        self.assertEqual(profile["addons"], [])

    def test_add_one_more_add_on_downloads_nothing_twice(self) -> None:
        recorded: dict[str, Any] = install.select_profile(self.versions, "zephyr", ["bluetooth-security"])
        state: dict[str, Any] = install.pinned_summary(recorded, self.sdk) | {"complete": True}
        state["addons"] = ["bluetooth-security"]
        profile: dict[str, Any] = install.carry_recorded_add_ons(
            install.select_profile(self.versions, "zephyr", ["radio-simulator"]),
            self.versions,
            state,
        )

        commands: list[list[str]] = install.plan_commands(
            profile,
            self.sdk,
            Path("workspace"),
            state,
            checkout_pinned=True,
            west_configured=True,
            sdk_pinned_in_place=True,
        )

        self.assertFalse(any("clone" in command for command in commands))
        self.assertFalse(any("init" in command for command in commands))
        self.assertFalse(any("sdk" in command for command in commands))
        filters: list[list[str]] = [command for command in commands if "manifest.project-filter" in command]
        self.assertEqual(len(filters), 1)
        self.assertIn("+mbedtls", filters[0][-1].split(","))
        self.assertIn("+babblesim_base", filters[0][-1].split(","))


class PlatformTest(unittest.TestCase):
    versions: dict[str, Any]

    def setUp(self) -> None:
        self.versions = install.load_versions(ZEPHYR_FOLDER / "versions.json")

    def test_radio_simulator_refused_on_windows(self) -> None:
        with self.assertRaises(ValueError) as context:
            install.check_platform(self.versions, ["radio-simulator"], "win32")

        self.assertIn("radio-simulator", str(context.exception))
        self.assertIn("linux", str(context.exception))

    def test_radio_simulator_allowed_on_linux(self) -> None:
        install.check_platform(self.versions, ["radio-simulator"], "linux")

    def test_add_on_without_platform_allowed_on_windows(self) -> None:
        install.check_platform(self.versions, ["bluetooth-security"], "win32")


class SimulatorBuildTest(unittest.TestCase):
    def test_simulator_build_runs_make_everything_in_tools_bsim(self) -> None:
        workspace: Path = Path("workspace")
        calls: list[tuple[list[str], Path, dict[str, str]]] = []

        def runner(command: list[str], cwd: Path, env: dict[str, str]) -> int:
            calls.append((command, cwd, env))
            return 0

        code: int = install.simulator_build(workspace, runner)

        self.assertEqual(code, 0)
        self.assertEqual(len(calls), 1)
        command, cwd, env = calls[0]
        self.assertEqual(command[:2], ["make", "everything"])
        self.assertEqual(cwd, workspace / "tools" / "bsim")
        self.assertEqual(env["BSIM_OUT_PATH"], (workspace / "tools" / "bsim").as_posix())
        self.assertEqual(env["BSIM_COMPONENTS_PATH"], (workspace / "tools" / "bsim").as_posix() + "/components/")
        # Without it make ends with 0 when a component did not build.
        self.assertEqual(env["BSIM_BUILD_FAIL_ASAP"], "1")

    def test_simulator_build_returns_the_failing_code(self) -> None:
        def runner(command: list[str], cwd: Path, env: dict[str, str]) -> int:
            return 2

        self.assertEqual(install.simulator_build(Path("workspace"), runner), 2)


if __name__ == "__main__":
    unittest.main()
