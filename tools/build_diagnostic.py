"""Build and smoke-test the optional ROM-free VST3. Never install it."""
import argparse
import os
from pathlib import Path
import platform
import plistlib
import shutil
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
NAME = 'R-D50 Diagnostic'


CHECKPOINT = 'R-D50 Checkpoint'


def smoke(host, target, checkpoint):
    if not checkpoint:
        subprocess.run([host, target], check=True, timeout=30)
        return
    if __package__:
        from .prepare_checkpoint import header, input_path
    else:
        from prepare_checkpoint import header, input_path

    # Never use the developer's local image for a build or test.
    with tempfile.TemporaryDirectory() as tmp:
        env = dict(os.environ, HOME=tmp)
        path = input_path(Path(tmp))
        path.parent.mkdir(parents=True)
        reject = [host, target, '--reject']
        subprocess.run(reject, env=env, check=True, timeout=30)
        image = bytearray(8192 + 65536 + 524288)
        image[1] = 1
        read = [9, 0xf0, 0xbf, 0xf9]
        batch = [byte for i in range(5) for byte in (9, 0xf1, i, 0xf8)]
        setup = read + [9, 0xf1, 0, 0xf8] + batch + read + [0x2c, 0x38, 0xae]
        image[256:256+len(setup)] = bytes(setup)
        poll = read + [3, 0xb9, 0xf9, 9, 0xf1, 0, 0xf8, 0x2c, 0x92, 0xae]
        start = 8192 + 0xae38
        image[start:start+len(poll)] = bytes(poll)
        start = 8192 + 0xae92
        image[start:start+4] = bytes([9, 0xf1, 0, 0xf8])
        image[-512:] = bytes([127, 255] + [255]*510)
        # One store is available. The next instruction is reserved.
        image[start+4:start+6] = bytes([5, 255])
        path.write_bytes(header(2, 261888, 256) + image)
        subprocess.run(reject, env=env, check=True, timeout=30)
        path.write_bytes(header(1, 261888, 256) + image)
        subprocess.run([host, target], env=env, check=True, timeout=30)

        # The same boot passes direct playback but cannot pass the gate.
        gated = header(1, 261888, 256, next_store=True)
        path.write_bytes(gated + image)
        subprocess.run(reject, env=env, check=True, timeout=30)
        # Now provide a real indexed load and a second guarded store.
        tail = [0x2c, 0x9c, 0xae, 0, 0, 0, 0x0a, 0x30, 0x60, 1, 0x2c, 0x92, 0xae]
        image[start+4:start+4+len(tail)] = bytes(tail)
        path.write_bytes(gated + image)
        subprocess.run([host, target], env=env, check=True, timeout=30)

        # DBNZ C reaches only three more stores. The fourth must be
        # checked at load, even if the host never plays that many notes.
        cycle = header(1, 261888, 256, four_stores=True)
        setup = 8192 + 0xae38 + 11
        image[setup:setup+5] = bytes([0xba, 4, 0x2c, 0x92, 0xae])
        image[start+4:start+11] = bytes([0x32, 2, 5, 255, 0x2c, 0x92, 0xae])
        path.write_bytes(cycle + image)
        subprocess.run(reject, env=env, check=True, timeout=30)
        image[start+6:start+8] = bytes([0x14, 0])
        path.write_bytes(cycle + image)
        subprocess.run([host, target], env=env, check=True, timeout=30)

        # Opposite polarity at the start of each synthetic window.
        windows = header(1, 261632, 256, paired=True)
        image[-1024:-512] = image[-512:]
        image[-512:] = bytes([255, 255] + [127, 255]*255)
        path.write_bytes(windows + image)
        subprocess.run(reject, env=env, check=True, timeout=30)
        # Indexed loads visit a table with alternating entries on each write.
        image[start+4:start+4+len(tail)+1] = bytes(tail[:-3] + [0xc3] + tail[-3:])
        image[0x161] = image[0x163] = 1
        path.write_bytes(windows + image)
        subprocess.run([host, target, '--paired'], env=env, check=True, timeout=30)


def package_mac(bundle, host, checkpoint=False):
    """Only package known files from the signed bundle we just built."""
    name = CHECKPOINT if checkpoint else NAME
    expected = {'Contents/Info.plist', 'Contents/MacOS/' + name,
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

    archive = bundle.parent / (name.replace(' ', '-') + '-arm64.zip')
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
        smoke(host, restored, checkpoint)
        candidate.rename(archive)
    return archive


def build(sdk, *, sanitize=False, package=False, checkpoint=False):
    name = CHECKPOINT if checkpoint else NAME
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
    bundle = stage / (name + '.vst3')
    contents = bundle / 'Contents'
    binary = contents / ('MacOS' if mac else 'x86_64-linux') / (name if mac else name + '.so')
    binary.parent.mkdir(parents=True)
    resources = contents / 'Resources'
    resources.mkdir()
    shutil.copyfile(interfaces / 'LICENSE.txt', resources / 'Steinberg-LICENSE.txt')
    if mac:
        metadata = dict(CFBundleExecutable=name, CFBundleName=name,
                        CFBundleIdentifier=('org.rd50.checkpoint.vst3' if checkpoint
                                            else 'org.rd50.diagnostic.vst3'), CFBundlePackageType='BNDL',
                        CFBundleVersion='1', CFBundleShortVersionString='0.5.0',
                        CFBundleInfoDictionaryVersion='6.0', CFBundleDevelopmentRegion='en')
        (contents / 'Info.plist').write_bytes(plistlib.dumps(metadata))

    compiler = ['xcrun', 'clang++', '-arch', 'arm64'] if mac else ['g++']
    flags = ['-std=c++17', '-Wall', '-Wextra', '-isystem', sdk, '-I', ROOT / 'source/core']
    if checkpoint:
        flags.append('-DRD50_CHECKPOINT')
    flags += (['-O1', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
               '-fno-omit-frame-pointer'] if sanitize else ['-O2'])
    module = ['-bundle', '-fobjc-arc', '-framework', 'AppKit', ROOT / 'source/plugin/panel_mac.mm'] if mac else ['-shared', '-Wl,-z,defs']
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
    smoke(host, bundle if mac else binary, checkpoint)
    return package_mac(bundle, host, checkpoint) if package else bundle


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sdk', type=Path, help='Directory containing pluginterfaces/')
    parser.add_argument('--sanitize', action='store_true', help='Linux development check only')
    parser.add_argument('--package', action='store_true', help='Verify a macOS ZIP after extraction')
    parser.add_argument('--checkpoint', action='store_true', help='Build the separate AE92 audition module')
    args = parser.parse_args()
    print(build(args.sdk, sanitize=args.sanitize, package=args.package, checkpoint=args.checkpoint))
