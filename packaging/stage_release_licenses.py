#!/usr/bin/env python3
"""Stage license notices and source links for the built Spectra release."""

import argparse
import re
import shutil
import subprocess
import tarfile
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

from build_installer import LICENSE_ARCHIVE, REPO_ROOT, find_standalone, find_vst3, standalone_dir


PROJECT_URL = "https://github.com/QuentinStoll/SpectraDsp"
GIT_DEPENDENCIES = {
    "juce": "juce-framework/JUCE",
    "rtneural": "jatinchowdhury18/RTNeural",
    "simdjson": "simdjson/simdjson",
    "spdlog": "gabime/spdlog",
    "tracy": "wolfpld/tracy",
}
DEPENDENCY_NOTICES = {
    "juce": (
        "LICENSE.md",
        "modules/juce_audio_devices/native/asio/LICENSE.txt",
        "modules/juce_audio_formats/codecs/flac/Flac Licence.txt",
        "modules/juce_audio_formats/codecs/oggvorbis/Ogg Vorbis Licence.txt",
        "modules/juce_audio_plugin_client/AU/AudioUnitSDK/LICENSE.txt",
        "modules/juce_audio_processors_headless/format_types/VST3_SDK/LICENSE.txt",
        "modules/juce_core/zip/zlib/README",
        "modules/juce_graphics/fonts/harfbuzz/COPYING",
        "modules/juce_graphics/image_formats/jpglib/README",
        "modules/juce_graphics/image_formats/pnglib/LICENSE",
        "modules/juce_graphics/unicode/sheenbidi/LICENSE",
    ),
    "rtneural": ("LICENSE", "modules/json/json.hpp"),
    "simdjson": ("LICENSE", "LICENSE-MIT"),
    "spdlog": ("LICENSE", "include/spdlog/fmt/bundled/fmt.license.rst"),
    "tracy": ("LICENSE",),
    "spectra_nam_src": ("LICENSE", "Dependencies/nlohmann/json.hpp"),
    "spectra_nam_eigen": ("LICENSE", "COPYING.APACHE", "COPYING.BSD", "COPYING.MINPACK", "COPYING.MPL2"),
}


def git_revision(path: Path) -> str:
    if not (path / ".git").exists():
        raise FileNotFoundError(f"Git checkout required to identify the exact source at {path}")
    return subprocess.check_output(["git", "-C", str(path), "rev-parse", "HEAD"], text=True).strip()


def source_manifest(deps: Path, os_arch: str) -> str:
    commit = git_revision(REPO_ROOT)
    configuration = REPO_ROOT / "cmake" / "dependencies.cmake"
    cmake = configuration.read_text(encoding="utf-8")
    nam_version = re.search(r'set\(SPECTRA_NAM_VERSION "([^"]+)"\)', cmake).group(1)
    eigen_commit = re.search(r'set\(SPECTRA_NAM_EIGEN_COMMIT "([0-9a-f]{40})"\)', cmake).group(1)
    nam_download = deps / "spectra_nam_src-subbuild" / "spectra_nam_src-populate-prefix" / "src"
    with tarfile.open(nam_download / f"v{nam_version}.tar.gz") as archive:
        nam_commit = archive.pax_headers.get("comment", "")
    if not re.fullmatch(r"[0-9a-f]{40}", nam_commit):
        raise ValueError("NAM Core download does not identify its source commit")
    lines = [
        f"# Spectra public source for {os_arch}",
        "",
        f"- [Spectra source and build scripts at {commit}]({PROJECT_URL}/archive/{commit}.tar.gz)",
        f"- [Build instructions]({PROJECT_URL}/blob/{commit}/README.md#installation)",
        "",
        "This build used these public dependency sources.",
        "",
    ]
    for name, repo in GIT_DEPENDENCIES.items():
        revision = git_revision(deps / f"{name}-src")
        lines.append(f"- [{repo} at {revision}](https://github.com/{repo}/archive/{revision}.tar.gz)")
    lines.extend(
        [
            f"- [Neural Amp Modeler Core v{nam_version} at {nam_commit}](https://github.com/sdatkinson/"
            f"NeuralAmpModelerCore/archive/{nam_commit}.tar.gz)",
            f"- [Eigen at {eigen_commit}](https://gitlab.com/libeigen/eigen/-/archive/"
            f"{eigen_commit}/eigen-{eigen_commit}.tar.gz)",
            "",
            "Spectra application source is licensed under GPLv3 or later with the section 7 "
            "linking permission. The build uses JUCE under AGPLv3.",
            "",
        ]
    )
    return "\n".join(lines)


def stage_bundle(archive: Path, plugin_root: Path, os_arch: str) -> None:
    if os_arch.startswith("macos-"):
        # The macOS package installs the notices separately to preserve bundle signatures.
        shutil.copy2(archive, plugin_root / archive.name)
        return
    standalone = find_standalone(plugin_root)
    vst3 = find_vst3(plugin_root)
    destinations = []
    if vst3:
        destinations.append(vst3 / "Contents" / "Resources")
    if standalone:
        destinations.append(standalone_dir(standalone))
    if not destinations:
        raise FileNotFoundError(f"No Spectra binaries to stage notices for under {plugin_root}")
    for destination in destinations:
        destination.mkdir(parents=True, exist_ok=True)
        shutil.copy2(archive, destination / archive.name)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-root", type=Path, required=True)
    parser.add_argument("--os-arch", required=True)
    args = parser.parse_args()
    if not re.fullmatch(r"[a-z0-9]+-[a-z0-9]+", args.os_arch):
        parser.error("--os-arch must be in platform-architecture form")
    deps = args.build_root / "_deps"
    plugin_root = args.build_root / "bin"
    sources = source_manifest(deps, args.os_arch)
    manifest = f"Spectra-sources-{args.os_arch}.md"
    archive_path = args.build_root / LICENSE_ARCHIVE
    with ZipFile(archive_path, "w", compression=ZIP_DEFLATED) as archive:
        archive.writestr(manifest, sources)
        for path, name in (
            ("LICENSE", "Spectra/LICENSE"),
            ("LICENCE.md", "Spectra/LICENCE.md"),
            ("packaging/AGPL-3.0.txt", "juce/AGPL-3.0.txt"),
            ("packaging/nlohmann-json-MIT.txt", "nlohmann-json-MIT.txt"),
            ("Source/Assets/Fonts/Orbitron-OFL.txt", "Orbitron-OFL.txt"),
        ):
            archive.write(REPO_ROOT / path, name)
        for dep, files in DEPENDENCY_NOTICES.items():
            for path in files:
                archive.write(deps / f"{dep}-src" / path, f"{dep}/{path}")
    stage_bundle(archive_path, plugin_root, args.os_arch)
    (plugin_root / manifest).write_text(sources, encoding="utf-8")


if __name__ == "__main__":
    main()
