#!/usr/bin/env python3
import argparse
import os
import sys
import uuid
from pathlib import Path

import local_build


def main(argv=None):
    parser = argparse.ArgumentParser(description="update main and build the RecompileX player on this Mac")
    parser.add_argument("--root", required=True, type=Path)
    arguments = parser.parse_args(argv)
    root, _, _, _ = local_build.default_roots(arguments.root, os.environ)
    try:
        descriptor, _ = local_build.acquire_build_lock(root, "player-" + uuid.uuid4().hex[:12])
        local_build.synchronize_main(root)
    except local_build.BuildFailure as error:
        print(f"The player build did not start: {error}", file=sys.stderr)
        return 1
    os.set_inheritable(descriptor, True)
    script = str(root / "tools/ios/build-player-local.sh")
    sys.stdout.flush()
    os.execv("/bin/bash", ["/bin/bash", script])


if __name__ == "__main__":
    sys.exit(main())
