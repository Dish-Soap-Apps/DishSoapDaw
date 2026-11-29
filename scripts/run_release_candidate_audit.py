"""Build and run the permanent engine/editor/recording release regressions."""
from pathlib import Path
import argparse
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--build-dir", type=Path, default=Path("build"))
parser.add_argument("--config", default="Debug")
args = parser.parse_args()
build = str(args.build_dir.resolve())
subprocess.run(["cmake", "--build", build, "--config", args.config,
                "--target", "EngineTests", "--parallel", "4"], check=True)
raise SystemExit(subprocess.run(["ctest", "--test-dir", build, "--build-config", args.config,
                                 "--output-on-failure", "-R", "^EngineTests$"]).returncode)
