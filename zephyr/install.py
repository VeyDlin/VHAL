"""Installs the pinned Zephyr workspace that VHAL builds against. The workspace lives outside the VHAL tree.

Usage:
  python zephyr/install.py --workspace DIR [--sdk zephyr|nordic] [--with ADD_ON]... [--accept-licenses] [--check] [--audit]

The add-ons are listed under "addons" in versions.json, each with the SDK it belongs to. A profile with closed components
(licensed binaries) asks for consent before its first west command: the user types yes.
--accept-licenses skips the question. A second run on the same workspace and profile does not run west init again.
--check reports the recorded state and the pinned versions. --audit lists each project with its licence file.
"""

import argparse
import json
import os
import shutil
import stat
import subprocess
import sys
from pathlib import Path
from typing import Any, Callable

VERSIONS_FILE: Path = Path(__file__).resolve().parent / "versions.json"
VHAL_ROOT: Path = Path(__file__).resolve().parents[1]
STATE_FILE_NAME: str = ".vhal-workspace.json"
MINIMUM_PYTHON: tuple[int, int] = (3, 10)
REQUIRED_TOOLS: tuple[str, ...] = ("git", "cmake", "ninja")
SDK_FAMILIES: tuple[str, ...] = ("zephyr", "nordic")
NORDIC_PROFILES: tuple[str, ...] = ("nordic", "nordic-zigbee")
SIMULATOR_ADD_ON: str = "radio-simulator"
SIMULATOR_FOLDER: Path = Path("tools") / "bsim"
DEMO_BOARD: str = "nrf52840_uf2"
DEMO_FOLDER: Path = VHAL_ROOT / ".demo" / "NRF52840Zephyr"


def load_versions(path: Path) -> dict[str, Any]:
    with path.open(encoding="utf-8") as file:
        versions: dict[str, Any] = json.load(file)
    return versions


def select_profile(versions: dict[str, Any], sdk: str, extras: list[str]) -> dict[str, Any]:
    add_ons: dict[str, Any] = versions["addons"]
    name: str = sdk
    selected: list[str] = []
    for extra in extras:
        if extra not in add_ons:
            raise ValueError(f"unknown add-on: {extra}")

        add_on: dict[str, Any] = add_ons[extra]
        if add_on["sdk"] != sdk:
            raise ValueError(f"--with {extra} needs --sdk {add_on['sdk']}")

        if extra not in selected:
            selected.append(extra)
        if "profile" in add_on:
            name = add_on["profile"]

    if sdk not in SDK_FAMILIES:
        raise ValueError(f"unknown SDK: {sdk}")

    profile: dict[str, Any] = dict(versions[name])
    projects: list[str] = list(profile["projects"])
    for extra in selected:
        for project in add_ons[extra]["projects"]:
            if project not in projects:
                projects.append(project)

    profile["name"] = name
    profile["family"] = sdk
    profile["addons"] = selected
    profile["projects"] = projects
    return profile


def carry_recorded_add_ons(profile: dict[str, Any], versions: dict[str, Any], state: dict[str, Any] | None) -> dict[str, Any]:
    # An add-on the workspace already has keeps its projects active, so a run that does not name it does not drop them.
    # Only the projects are carried: the profile is still the one that was asked for.
    if state is None:
        return profile

    add_ons: dict[str, Any] = versions["addons"]
    selected: list[str] = list(profile["addons"])
    projects: list[str] = list(profile["projects"])
    for name in state.get("addons", []):
        if name in selected or name not in add_ons or add_ons[name]["sdk"] != profile["family"]:
            continue

        selected.append(name)
        for project in add_ons[name]["projects"]:
            if project not in projects:
                projects.append(project)

    return profile | {"addons": selected, "projects": projects}


def check_platform(versions: dict[str, Any], add_ons: list[str], platform: str) -> None:
    for name in add_ons:
        platforms: list[str] = versions["addons"][name].get("platforms", [])
        if platforms and platform not in platforms:
            raise ValueError(f"the add-on {name} runs on {', '.join(platforms)} only, not on {platform}")


def ask_consent(closed: list[dict[str, str]], accept: bool, read_line: Callable[[str], str]) -> bool:
    if not closed or accept:
        return True

    answer: str = read_line('Type "yes" to accept these licences and continue: ')
    return answer == "yes"


def read_state(workspace: Path) -> dict[str, Any] | None:
    path: Path = workspace / STATE_FILE_NAME
    if not path.exists():
        return None

    with path.open(encoding="utf-8") as file:
        state: dict[str, Any] = json.load(file)
    return state


def write_state(workspace: Path, state: dict[str, Any]) -> None:
    path: Path = workspace / STATE_FILE_NAME
    path.write_text(json.dumps(state, indent=2) + "\n", encoding="utf-8")


def venv_python(workspace: Path) -> Path:
    if os.name == "nt":
        return workspace / ".venv" / "Scripts" / "python.exe"
    return workspace / ".venv" / "bin" / "python"


def sdk_folder(workspace: Path, sdk: dict[str, Any]) -> Path:
    return workspace / f"zephyr-sdk-{sdk['version']}"


def repo_name(manifest: str) -> str:
    return manifest.rstrip("/").rsplit("/", 1)[-1]


def repo_folder(workspace: Path, profile: dict[str, Any]) -> Path:
    return workspace / repo_name(profile["manifest"])


def checkout_at_pin(repo: Path, revision: str, query: Callable[[list[str]], str | None]) -> bool:
    if not repo.is_dir():
        return False

    head: str | None = query(["git", "-C", str(repo), "rev-parse", "HEAD"])
    pinned: str | None = query(["git", "-C", str(repo), "rev-parse", f"{revision}^{{commit}}"])
    return head is not None and pinned is not None and head == pinned


def git_query(command: list[str]) -> str | None:
    result: subprocess.CompletedProcess[str] = subprocess.run(command, capture_output=True, text=True, check=False)
    if result.returncode != 0:
        return None
    return result.stdout.strip()


def clear_and_retry(function: Callable[[str], object], path: str) -> None:
    os.chmod(path, stat.S_IWRITE)
    function(path)


def clear_and_retry_onexc(function: Callable[[str], object], path: str, error: BaseException) -> None:
    clear_and_retry(function, path)


def clear_and_retry_onerror(function: Callable[[str], object], path: str, exc_info: object) -> None:
    clear_and_retry(function, path)


def remove_tree(path: Path, workspace: Path) -> None:
    target: Path = path.resolve()
    root: Path = workspace.resolve()
    if target == root or root not in target.parents:
        raise ValueError(f"refusing to delete {target}: it is not inside the workspace {root}")

    # Git makes its pack files read-only, which Windows will not delete; the handler clears the bit and retries.
    if sys.version_info >= (3, 12):
        shutil.rmtree(target, onexc=clear_and_retry_onexc)
    else:
        shutil.rmtree(target, onerror=clear_and_retry_onerror)


def sdk_in_place(sdk_dir: Path, sdk: dict[str, Any]) -> bool:
    # The toolchains sit under gnu/ in the SDK folder of v1.0.1 (checked on the installed tree).
    if not sdk_dir.is_dir():
        return False
    for toolchain in sdk["toolchains"]:
        if not (sdk_dir / "gnu" / toolchain).is_dir():
            return False

    version_file: Path = sdk_dir / "sdk_version"
    if version_file.is_file() and version_file.read_text(encoding="utf-8").strip() != sdk["version"]:
        return False
    return True


def plan_commands(
    profile: dict[str, Any],
    sdk: dict[str, Any],
    workspace: Path,
    state: dict[str, Any] | None,
    checkout_pinned: bool = False,
    west_configured: bool = False,
    sdk_pinned_in_place: bool = False,
) -> list[list[str]]:
    if state is not None and state["profile"] != profile["name"]:
        raise ValueError(
            f"the workspace {workspace} was made with the profile {state['profile']}, not {profile['name']}; "
            "use another --workspace"
        )

    python: str = str(venv_python(workspace))
    repo: Path = workspace / repo_name(profile["manifest"])
    commands: list[list[str]] = [
        [sys.executable, "-m", "venv", str(workspace / ".venv")],
        [python, "-m", "pip", "install", "west"],
    ]

    if not checkout_pinned:
        commands.append(["git", "clone", "--branch", profile["revision"], "--depth", "1", profile["manifest"], str(repo)])
    if not west_configured:
        commands.append([python, "-m", "west", "init", "-l", str(repo)])

    projects: list[str] = profile["projects"]
    if projects:
        # West's filter: the last element whose regular expression matches a name decides it, and an unmatched project stays
        # active. So the first element switches every project off, and each listed project is switched back on.
        project_filter: str = ",".join(["-.*"] + [f"+{project}" for project in projects])
        # The -- keeps west config from reading the value, which starts with a dash, as an option.
        commands.append([python, "-m", "west", "config", "--", "manifest.project-filter", project_filter])

    # A shallow fetch of the pinned commit only: the history of the crypto projects alone is about 200 MB. The Nordic manifests
    # import other manifests, and their update stays as west does it by default.
    shallow: list[str] = ["--narrow", "-o=--depth=1"] if profile["name"] not in NORDIC_PROFILES else []
    commands.append([python, "-m", "west", "update", *shallow])

    requirements: list[Path] = [workspace / "zephyr" / "scripts" / "requirements.txt"]
    if profile["name"] in NORDIC_PROFILES:
        requirements.append(workspace / "nrf" / "scripts" / "requirements.txt")
    for requirement in requirements:
        commands.append([python, "-m", "pip", "install", "-r", str(requirement)])

    # The flags of west sdk install at v4.5.0 (scripts/west_commands/sdk.py): --version, -t (one or more toolchains), -d.
    # The SDK is skipped when the pinned one is already in place: west asks GitHub for the release list first, and the
    # anonymous limit is easy to reach.
    if not sdk_pinned_in_place:
        sdk_command: list[str] = [python, "-m", "west", "sdk", "install", "--version", sdk["version"]]
        sdk_command += ["-t", *sdk["toolchains"]]
        sdk_command += ["-d", str(sdk_folder(workspace, sdk))]
        commands.append(sdk_command)

    return commands


def run_commands(commands: list[list[str]], runner: Callable[[list[str]], int]) -> int:
    for command in commands:
        code: int = runner(command)
        if code != 0:
            return code
    return 0


def pinned_summary(profile: dict[str, Any], sdk: dict[str, Any]) -> dict[str, Any]:
    return {
        "profile": profile["name"],
        "manifest": profile["manifest"],
        "revision": profile["revision"],
        "projects": profile["projects"],
        "sdk": {"version": sdk["version"], "toolchains": sdk["toolchains"]},
    }


def check_workspace(workspace: Path, profile: dict[str, Any], sdk: dict[str, Any]) -> int:
    pinned: dict[str, Any] = pinned_summary(profile, sdk)
    state: dict[str, Any] | None = read_state(workspace)

    print("pinned: " + json.dumps(pinned))
    if state is None:
        print(f"recorded: none in {workspace}; run the installer first")
        return 1

    print("recorded: " + json.dumps(state))

    problems: list[str] = []
    if state.get("complete") is not True:
        problems.append("the last install did not finish; run the installer again")
    for key in ["profile", "manifest", "revision"]:
        if state.get(key) != pinned[key]:
            problems.append(f"{key} is {state.get(key)}, pinned {pinned[key]}")
    if state.get("sdk", {}).get("version") != sdk["version"]:
        problems.append(f"sdk version is {state.get('sdk', {}).get('version')}, pinned {sdk['version']}")
    recorded_projects: list[str] = state.get("projects", [])
    for project in pinned["projects"]:
        if project not in recorded_projects:
            problems.append(f"the project {project} is not in the recorded list")
    if not (workspace / "zephyr").is_dir():
        problems.append("the zephyr folder is missing")
    if not sdk_folder(workspace, sdk).is_dir():
        problems.append(f"the SDK folder {sdk_folder(workspace, sdk)} is missing")

    for problem in problems:
        print(f"mismatch: {problem}")
    if problems:
        return 1

    print("ok: the workspace matches the pinned versions")
    return 0


def audit_workspace(workspace: Path) -> int:
    python: str = str(venv_python(workspace))
    listing: subprocess.CompletedProcess[str] = subprocess.run(
        [python, "-m", "west", "list", "-f", "{name} {path}"],
        cwd=workspace,
        capture_output=True,
        text=True,
        check=False,
    )
    if listing.returncode != 0:
        print(listing.stderr.strip())
        return listing.returncode

    for line in listing.stdout.splitlines():
        name, _, path = line.partition(" ")
        licences: list[Path] = sorted((workspace / path).glob("LICEN[CS]E*")) if (workspace / path).is_dir() else []
        licence: str = str(licences[0].relative_to(workspace)) if licences else "no LICENSE file"
        print(f"{name}\t{path}\t{licence}")
    return 0


def missing_tools() -> list[str]:
    return [tool for tool in REQUIRED_TOOLS if shutil.which(tool) is None]


def simulator_environment(workspace: Path) -> dict[str, str]:
    # The variables of the BabbleSim documentation (boards/native/nrf_bsim/doc/nrf52_bsim.rst): the output folder is the
    # tools/bsim folder, and the components sit below it.
    folder: str = (workspace / SIMULATOR_FOLDER).as_posix()
    return {"BSIM_OUT_PATH": folder, "BSIM_COMPONENTS_PATH": f"{folder}/components/"}


def env_sh_text(workspace: Path, sdk: dict[str, Any], simulator: bool) -> str:
    # A shell script for bash, also on Windows (Git Bash), so the paths use forward slashes; the venv's activate script is in
    # Scripts on Windows and in bin elsewhere.
    folder: str = "Scripts" if os.name == "nt" else "bin"
    base: str = workspace.as_posix()
    lines: list[str] = [
        "# Activates the VHAL Zephyr workspace. Source it: . vhal-env.sh",
        f'. "{base}/.venv/{folder}/activate"',
        f'export ZEPHYR_BASE="{base}/zephyr"',
        f'export ZEPHYR_SDK_INSTALL_DIR="{sdk_folder(workspace, sdk).as_posix()}"',
    ]
    if simulator:
        for name, value in simulator_environment(workspace).items():
            lines.append(f'export {name}="{value}"')
    lines.append("")
    return "\n".join(lines)


def simulator_build(workspace: Path, runner: Callable[[list[str], Path, dict[str, str]], int]) -> int:
    # make everything in tools/bsim builds the BabbleSim components and the simulator's Phy and libraries. Without
    # BSIM_BUILD_FAIL_ASAP it goes on after a component that does not build, and still ends with 0.
    environment: dict[str, str] = os.environ | simulator_environment(workspace) | {"BSIM_BUILD_FAIL_ASAP": "1"}
    return runner(["make", "everything", "-j", str(os.cpu_count() or 1)], workspace / SIMULATOR_FOLDER, environment)


def write_env_files(workspace: Path, sdk: dict[str, Any], simulator: bool) -> None:
    sdk_path: Path = sdk_folder(workspace, sdk)
    activate_cmd: Path = workspace / ".venv" / "Scripts" / "activate.bat"

    cmd_text: str = "\n".join(
        [
            "@echo off",
            f'call "{activate_cmd}"',
            f'set "ZEPHYR_BASE={workspace / "zephyr"}"',
            f'set "ZEPHYR_SDK_INSTALL_DIR={sdk_path}"',
            "",
        ]
    )
    (workspace / "vhal-env.cmd").write_text(cmd_text, encoding="utf-8")
    (workspace / "vhal-env.sh").write_text(env_sh_text(workspace, sdk, simulator), encoding="utf-8", newline="\n")


def install(arguments: argparse.Namespace, profile: dict[str, Any], sdk: dict[str, Any]) -> int:
    workspace: Path = arguments.workspace.resolve()
    state: dict[str, Any] | None = read_state(workspace)
    repo: Path = repo_folder(workspace, profile)
    pinned: bool = checkout_at_pin(repo, profile["revision"], git_query)
    configured: bool = (workspace / ".west" / "config").is_file()
    sdk_ready: bool = sdk_in_place(sdk_folder(workspace, sdk), sdk)

    try:
        commands: list[list[str]] = plan_commands(
            profile,
            sdk,
            workspace,
            state,
            checkout_pinned=pinned,
            west_configured=configured,
            sdk_pinned_in_place=sdk_ready,
        )
    except ValueError as error:
        print(f"refused: {error}")
        return 1

    closed: list[dict[str, str]] = profile["closed"]
    for component in closed:
        print(f"closed component: {component['project']} ({component['what']}), licence {component['licence']}")
    if not ask_consent(closed, arguments.accept_licenses, input):
        print("licences not accepted; nothing was run")
        return 1

    tools: list[str] = missing_tools()
    if tools:
        print("missing on PATH: " + ", ".join(tools))
        return 1

    workspace.mkdir(parents=True, exist_ok=True)
    if repo.exists() and not pinned:
        print(f"{repo} is not a checkout at {profile['revision']}; removing it and cloning again")
        remove_tree(repo, workspace)
    partial: dict[str, Any] = pinned_summary(profile, sdk) | {"complete": False, "addons": profile["addons"]}

    def run_one(command: list[str]) -> int:
        print("+ " + " ".join(command), flush=True)
        code: int = subprocess.run(command, cwd=workspace, check=False).returncode
        if code == 0 and "init" in command:
            write_state(workspace, partial)
        return code

    def run_build(command: list[str], cwd: Path, environment: dict[str, str]) -> int:
        print("+ " + " ".join(command), flush=True)
        return subprocess.run(command, cwd=cwd, env=environment, check=False).returncode

    code: int = run_commands(commands, run_one)
    if code != 0:
        print(f"a command failed with {code}; run the installer again to resume")
        return code

    simulator: bool = SIMULATOR_ADD_ON in profile["addons"]
    if simulator:
        code = simulator_build(workspace, run_build)
        if code != 0:
            print(f"the simulator build failed with {code}; run the installer again to resume")
            return code

    accepted: list[str] = [component["project"] for component in closed]
    final: dict[str, Any] = pinned_summary(profile, sdk) | {
        "complete": True,
        "accepted_closed": accepted,
        "addons": profile["addons"],
    }
    write_state(workspace, final)
    write_env_files(workspace, sdk, simulator)

    demo_build: Path = workspace / "build" / DEMO_BOARD
    print(f"Activate the workspace: {workspace / 'vhal-env.cmd'} (Windows) or . {workspace / 'vhal-env.sh'} (Linux)")
    print(f"Build the nRF52840 demo: west build -p -b {DEMO_BOARD} -d {demo_build} {DEMO_FOLDER}")
    return 0


def main(argv: list[str]) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description="Installs the pinned Zephyr workspace for VHAL.")
    parser.add_argument("--workspace", type=Path, required=True, help="the workspace folder, outside the VHAL tree")
    parser.add_argument("--sdk", choices=["zephyr", "nordic"], default="zephyr", help="the upstream or the Nordic tree")
    parser.add_argument("--with", dest="extras", action="append", help="an add-on from versions.json; several may be given")
    parser.add_argument("--accept-licenses", action="store_true", help="skip the licence question (for CI)")
    parser.add_argument("--check", action="store_true", help="report the recorded state and the pinned versions")
    parser.add_argument("--audit", action="store_true", help="list each project of the manifest with its licence file")
    arguments: argparse.Namespace = parser.parse_args(argv)

    if sys.version_info[:2] < MINIMUM_PYTHON:
        print(f"Python {MINIMUM_PYTHON[0]}.{MINIMUM_PYTHON[1]} or newer is needed")
        return 1

    versions: dict[str, Any] = load_versions(VERSIONS_FILE)
    sdk: dict[str, Any] = versions["sdk"]
    workspace: Path = arguments.workspace.resolve()

    try:
        profile: dict[str, Any] = select_profile(versions, arguments.sdk, arguments.extras or [])
        profile = carry_recorded_add_ons(profile, versions, read_state(workspace))
    except ValueError as error:
        print(f"refused: {error}")
        return 1

    if arguments.check:
        return check_workspace(workspace, profile, sdk)
    if arguments.audit:
        return audit_workspace(workspace)

    try:
        check_platform(versions, profile["addons"], sys.platform)
    except ValueError as error:
        print(f"refused: {error}")
        return 1
    return install(arguments, profile, sdk)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
