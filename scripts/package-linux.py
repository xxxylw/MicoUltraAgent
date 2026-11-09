#!/usr/bin/env python3
"""Build a relocatable Debian payload without copying private development files."""
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, required=True)
    parser.add_argument('--output', type=Path, default=ROOT / 'build/release')
    args = parser.parse_args()
    version = (ROOT / 'VERSION').read_text().strip()
    if not re.fullmatch(r'\d+\.\d+\.\d+(?:-[a-zA-Z0-9.]+)?', version):
        raise ValueError('Invalid VERSION')
    args.output.mkdir(parents=True, exist_ok=True)
    deb_version = version.replace('-', '~', 1)
    cache = (args.build / 'CMakeCache.txt').read_text()
    architecture = re.search(r'^MICO_DEB_ARCH:INTERNAL=(amd64|arm64)$', cache, re.M)
    if not architecture:
        raise ValueError('Build has no supported Debian target architecture')
    architecture = architecture.group(1)
    package = args.output.resolve() / f'micoultra-agent_{version}_{architecture}.deb'
    with tempfile.TemporaryDirectory(prefix='mico-deb-') as directory:
        stage = Path(directory)
        payload = stage / 'usr/lib/micoultra'
        subprocess.run(['cmake', '--install', str(args.build.resolve()), '--prefix', str(payload)], check=True)
        (payload / 'web').mkdir()
        for name in ['server.py', 'rolling_log.py', 'app.js', 'style.css', 'index.html']:
            shutil.copy2(ROOT / 'web' / name, payload / 'web' / name)
        units = stage / 'lib/systemd/system'
        units.mkdir(parents=True)
        for unit in (ROOT / 'packaging/systemd').glob('*.service'):
            shutil.copy2(unit, units / unit.name)
        docs = stage / 'usr/share/doc/micoultra-agent'
        docs.mkdir(parents=True)
        shutil.copy2(ROOT / 'docs/install.md', docs / 'INSTALL.md')
        revision = subprocess.check_output(['git', '-C', str(ROOT), 'rev-parse', 'HEAD'], text=True).strip()
        (payload / 'build-info.json').write_text(json.dumps({
            'version': version, 'source_commit': revision, 'platform': f'ubuntu-22.04-{architecture}',
            'presentation_protocol': 1}, indent=2) + '\n')
        config = json.loads((payload / 'config/example.json').read_text())
        assert not config['llm']['enabled'] and config['robot']['mode'] == 'disabled'
        assert not config['llm']['api_key'] and not config['display']['token']
        assert not list(payload.rglob('local.json'))
        debian = stage / 'DEBIAN'
        debian.mkdir()
        (debian / 'control').write_text(
            f'Package: micoultra-agent\nVersion: {deb_version}\nArchitecture: {architecture}\n'
            'Maintainer: MicoUltraAgent maintainers <noreply@github.com>\n'
            'Section: utils\nPriority: optional\n'
            'Depends: libc6 (>= 2.35), libstdc++6 (>= 12), libgcc-s1, ca-certificates, '
            'python3 (>= 3.10), tzdata, adduser, systemd\n'
            'Description: Mico Ultra voice agent and maintenance panel\n'
            ' C++ voice agent, bundled robot runtime libraries, knowledge and systemd services.\n')
        for name in ['postinst', 'prerm', 'postrm']:
            shutil.copy2(ROOT / 'packaging/debian' / name, debian / name)
            (debian / name).chmod(0o755)
        subprocess.run(['dpkg-deb', '--root-owner-group', '--build', str(stage), str(package)], check=True)
    print(package)


if __name__ == '__main__':
    main()
