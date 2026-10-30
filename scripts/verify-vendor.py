#!/usr/bin/env python3
"""Verify the frozen vendor payload without network, SDK sources or system dev packages."""
import argparse
import hashlib
import json
from pathlib import Path
import sys


def verify(root):
    manifest = json.loads((root / 'manifest.json').read_text())
    if manifest.get('format') != 1:
        raise ValueError('unsupported vendor manifest format')
    expected = {}
    for line in (root / 'SHA256SUMS').read_text().splitlines():
        digest, separator, name = line.partition('  ')
        path = Path(name)
        if not separator or path.is_absolute() or '..' in path.parts or len(digest) != 64 or any(c not in '0123456789abcdef' for c in digest):
            raise ValueError('invalid vendor checksum entry')
        if name in expected:
            raise ValueError('duplicate vendor checksum entry: ' + name)
        expected[name] = digest
    actual = set()
    for dependency in manifest['dependencies']:
        name = dependency['directory']
        if name in ('', '.', '..') or Path(name).name != name:
            raise ValueError('invalid dependency directory')
        package = root / name
        if not (package / 'LICENSE').is_file():
            raise ValueError('missing license: ' + name)
        if (package / 'VERSION').read_text().strip() != dependency['version']:
            raise ValueError('version mismatch: ' + name)
        for path in package.rglob('*'):
            if path.is_symlink():
                raise ValueError('vendor symlinks are not allowed: ' + str(path))
            if not path.is_file():
                continue
            relative = path.relative_to(root).as_posix()
            actual.add(relative)
            if hashlib.sha256(path.read_bytes()).hexdigest() != expected.get(relative):
                raise ValueError('checksum mismatch or unlisted file: ' + relative)
    supplement = root / manifest.get('license_supplement', 'licenses')
    if supplement.exists():
        for path in supplement.rglob('*'):
            if path.is_file():
                relative = path.relative_to(root).as_posix()
                actual.add(relative)
                if path.is_symlink() or hashlib.sha256(path.read_bytes()).hexdigest() != expected.get(relative):
                    raise ValueError('checksum mismatch or unlisted file: ' + relative)
    if actual != set(expected):
        raise ValueError('missing files in vendor inventory')
    print(f"Verified {len(manifest['dependencies'])} dependencies, {len(actual)} files; {manifest['platform']}")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=Path(__file__).resolve().parents[1] / 'vendor')
    args = parser.parse_args()
    try:
        verify(args.root)
    except (OSError, ValueError, KeyError) as error:
        print('Vendor verification failed: ' + str(error), file=sys.stderr)
        sys.exit(1)
