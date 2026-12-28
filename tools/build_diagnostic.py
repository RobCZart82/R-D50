"""Build and smoke-test the optional ROM-free VST3. Never install it."""
import argparse
from pathlib import Path
import platform
import plistlib
import shutil
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
NAME = 'R-D50 Diagnostic'


def package_mac(bundle, host):
    """Only package known files from the signed bundle we just built."""
    expected = {'Contents/Info.plist', 'Contents/MacOS/' + NAME,
                'Contents/Resources/Steinberg-LICENSE.txt',
                'Contents/_CodeSignature/CodeResources'}
    files = set()
    for path in bundle.rglob('*'):
        if path.is_symlink():
            raise ValueError('Unexpected symlink in diagnostic bundle')
        if not path.is_dir():
            files.add(path.relative_to(bundle).as_posix())
    if files != expected:
        raise ValueError('Unexpected diagnostic bundle contents')

    archive = bundle.parent / 'R-D50-Diagnostic-arm64.zip'
    with tempfile.TemporaryDirectory(dir=bundle.parent) as tmp:
        stage = Path(tmp)
        candidate = stage / archive.name
        with zipfile.ZipFile(candidate, 'x', zipfile.ZIP_DEFLATED) as z:
            for name in sorted(files):
                z.write(bundle / name, bundle.name + '/' + name)
        dest = stage / 'unpacked'
        dest.mkdir()
        subprocess.run(['ditto', '-x', '-k', candidate, dest], check=True)
        restored = dest / bundle.name
        subprocess.run(['codesign', '--verify', '--strict', restored], check=True)
        subprocess.run([host, restored], check=True, timeout=30)
        candidate.rename(archive)
    return archive


def build(sdk, *, sanitize=False, package=False):
    sdk = sdk.resolve()
    interfaces = sdk / 'pluginterfaces'
    if not (interfaces / 'vst/ivstaudioprocessor.h').is_file() or not (interfaces / 'LICENSE.txt').is_file():
        raise ValueError('Expected the parent of the Steinberg pluginterfaces checkout')
    mac = platform.system() == 'Darwin'
    if not mac and (platform.system(), platform.machine()) != ('Linux', 'x86_64'):
        raise ValueError('Supported targets are Apple Silicon macOS and x86_64 Linux')
    if package and not mac:
        raise ValueError('Packaging requires the native macOS build')
    if mac and sanitize:
        raise ValueError('The sanitizer check is Linux only')

    out = ROOT / 'build'
    out.mkdir(exist_ok=True)
    # Keep previous builds intact, including a bundle that a DAW may still hold.
    stage = Path(tempfile.mkdtemp(prefix='diagnostic-', dir=out))
    bundle = stage / (NAME + '.vst3')
    contents = bundle / 'Contents'
    binary = contents / ('MacOS' if mac else 'x86_64-linux') / (NAME if mac else NAME + '.so')
    binary.parent.mkdir(parents=True)
    resources = contents / 'Resources'
    resources.mkdir()
    shutil.copyfile(interfaces / 'LICENSE.txt', resources / 'Steinberg-LICENSE.txt')
    if mac:
        metadata = dict(CFBundleExecutable=NAME, CFBundleName=NAME,
                        CFBundleIdentifier='org.rd50.diagnostic.vst3', CFBundlePackageType='BNDL',
                        CFBundleVersion='1', CFBundleShortVersionString='0.5.0',
                        CFBundleInfoDictionaryVersion='6.0', CFBundleDevelopmentRegion='en')
        (contents / 'Info.plist').write_bytes(plistlib.dumps(metadata))

    compiler = ['xcrun', 'clang++', '-arch', 'arm64'] if mac else ['g++']
    flags = ['-std=c++17', '-Wall', '-Wextra', '-isystem', sdk, '-I', ROOT / 'source/core']
    flags += (['-O1', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
               '-fno-omit-frame-pointer'] if sanitize else ['-O2'])
    module = ['-bundle'] if mac else ['-shared', '-Wl,-z,defs']
    host = stage / 'diagnostic-host'
    link = ['-framework', 'CoreFoundation'] if mac else ['-ldl']
    if sanitize:
        link.append('-no-pie')
    subprocess.run(compiler + flags + module + ['-fPIC', '-fvisibility=hidden',
                   ROOT / 'source/plugin/vst3.cpp', '-o', binary], check=True)
    if mac:
        subprocess.run(['xcrun', 'lipo', binary, '-verify_arch', 'arm64'], check=True)
        subprocess.run(['codesign', '--force', '--sign', '-', bundle], check=True)
        subprocess.run(['codesign', '--verify', '--strict', bundle], check=True)
    subprocess.run(compiler + flags + [ROOT / 'tests/vst3/host.cpp', '-o', host] + link, check=True)
    subprocess.run([host, bundle if mac else binary], check=True, timeout=30)
    return package_mac(bundle, host) if package else bundle


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sdk', type=Path, help='Directory containing pluginterfaces/')
    parser.add_argument('--sanitize', action='store_true', help='Linux development check only')
    parser.add_argument('--package', action='store_true', help='Verify a macOS ZIP after extraction')
    args = parser.parse_args()
    print(build(args.sdk, sanitize=args.sanitize, package=args.package))
