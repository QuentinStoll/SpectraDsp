import tempfile
import unittest
from argparse import Namespace
from pathlib import Path
from unittest.mock import patch

from build_installer import LICENSE_ARCHIVE, build_macos
from stage_release_licenses import stage_bundle


class StageBundleTests(unittest.TestCase):
    def test_includes_licenses_with_each_installable_component(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            archive = root / LICENSE_ARCHIVE
            archive.write_bytes(b"license bundle")
            for name, standalone in (
                ("windows-x64", "Standalone/Spectra.exe"),
                ("linux-x64", "Standalone/Spectra"),
            ):
                plugin_root = root / name
                app = plugin_root / standalone
                app.parent.mkdir(parents=True)
                app.touch()
                vst3 = plugin_root / "lib" / "VST3" / "Spectra.vst3"
                vst3.mkdir(parents=True)

                stage_bundle(archive, plugin_root, name)

                for destination in (app.parent, vst3 / "Contents" / "Resources"):
                    self.assertEqual((destination / archive.name).read_bytes(), archive.read_bytes())

    def test_macos_packages_notices_alongside_signed_bundles(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            archive = root / LICENSE_ARCHIVE
            archive.write_bytes(b"license bundle")
            plugin_root = root / "bin"
            app = plugin_root / "Standalone" / "Spectra.app"
            app.mkdir(parents=True)

            stage_bundle(archive, plugin_root, "macos-arm64")

            staged = plugin_root / LICENSE_ARCHIVE
            self.assertEqual(staged.read_bytes(), archive.read_bytes())
            self.assertEqual(list(app.iterdir()), [])
            args = Namespace(
                output_dir=root / "dist", os_arch="macos-arm64", plugin_root=plugin_root, version="0.0.1"
            )
            with patch("build_installer.run") as run:
                build_macos(args, app, None, None)
            self.assertEqual(run.call_args.args[0][-2:], ["--licenses", str(staged)])


if __name__ == "__main__":
    unittest.main()
