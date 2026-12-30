import sys,hashlib,zipfile,subprocess
from pathlib import Path
import xml.etree.ElementTree as ET
root=Path(__file__).resolve().parents[1]
expected=[('IC25',8192,'f68ed97a06764ee000fe6e9d7b39017165f0efc4'),
          ('IC22',65536,'fd783abc7fbd4abe2dedfe89d59e396b5e687a27'),
          ('IC30',524288,'e9f5b38b9b5fce04beb4cf871401e821a42edacb')]

# Independent chip identities, in physical lower/upper order.
halves = [('A',262144,'55257e70bcf003439b76f96b7ae7e45a3cf24276'),
          ('B',262144,'487c62f2ef7baccf2421059a940fa707e27aefb2')]


def load(source):
    found = {}
    chips = expected + halves
    identifiers = {(size, digest): tag for tag, size, digest in chips}
    sizes = {size for _, size, _ in chips}
    with zipfile.ZipFile(source) as archive:
        for entry in archive.infolist():
            if entry.file_size not in sizes:
                continue
            data = archive.read(entry)
            tag = identifiers.get((len(data), hashlib.sha1(data).hexdigest()))
            if tag:
                found[tag] = data

    if 'IC30' not in found and 'A' in found and 'B' in found:
        pcm = found['A'] + found['B']
        if identifiers.get((len(pcm), hashlib.sha1(pcm).hexdigest())) == 'IC30':
            found['IC30'] = pcm
    missing = [tag for tag, _, _ in expected if tag not in found]
    if missing:
        if 'IC30' in missing:
            missing[-1] = 'IC30 (combined or both PCM halves A+B)'
        raise SystemExit('Missing or incorrect: ' + ', '.join(missing))
    return b''.join(found[tag] for tag, _, _ in expected)


def artwork(directory):
    for name in ['maker','model','name','rear_maker','rear_model']:
        p=directory/(name+'.svg')
        if not p.exists():continue
        if p.stat().st_size>2000000 or ET.parse(p).getroot().tag!='{http://www.w3.org/2000/svg}svg':
            raise ValueError(p)
        yield name

def panel_marks(directory):
    """Select each local SVG independently, falling back to shipped artwork."""
    for name in ('maker','model','name','rear_maker','rear_model'):
        filename = name + '.svg'
        local = directory / filename
        try:
            if (local.is_file() and local.stat().st_size <= 2000000
                    and ET.parse(local).getroot().tag == '{http://www.w3.org/2000/svg}svg'):
                yield name, local
                continue
        except (OSError, ET.ParseError, LookupError, ValueError):
            pass
        yield name, root / 'assets/defaults/d50' / filename


def main(args):
    data = load(args[0])
    print('IC25 + IC22 v2.22 + IC30 OK:', len(data), 'bytes', flush=True)
    if len(args)<2 or args[1] not in ('--survey-f9bf', '--find-cycle', '--find-pair', '--ae92-boundary', '--la32-bus', '--compare-8000', '--port-window'):
        print('Selected SVGs:', dict(panel_marks(root/'artwork/d50')), flush=True)
    return subprocess.run([root/'build'/'probe', *args[1:]], input=data).returncode


if __name__ == '__main__':
    raise SystemExit(main(sys.argv[1:]))
