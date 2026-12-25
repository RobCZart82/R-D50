import sys,hashlib,zipfile,subprocess
from pathlib import Path
import xml.etree.ElementTree as ET
root=Path(__file__).resolve().parents[1]
expected=[('IC25',8192,'f68ed97a06764ee000fe6e9d7b39017165f0efc4'),
          ('IC22',65536,'fd783abc7fbd4abe2dedfe89d59e396b5e687a27'),
          ('IC30',524288,'e9f5b38b9b5fce04beb4cf871401e821a42edacb')]
def load(source):
    found={}
    with zipfile.ZipFile(source) as z:
        for i in z.infolist():
            if i.file_size not in (8192,65536,524288): continue
            data=z.read(i)
            for tag,size,digest in expected:
                if len(data)==size and hashlib.sha1(data).hexdigest()==digest: found[tag]=data
    missing=[t for t,_,_ in expected if t not in found]
    if missing: raise SystemExit('Missing or incorrect: '+', '.join(missing))
    return b''.join(found[t] for t,_,_ in expected)
def artwork(directory):
    for name in ['maker','model','name','rear_maker','rear_model']:
        p=directory/(name+'.svg')
        if not p.exists():continue
        if p.stat().st_size>2000000 or ET.parse(p).getroot().tag!='{http://www.w3.org/2000/svg}svg':
            raise ValueError(p)
        yield name
if __name__=='__main__':
    data=load(sys.argv[1])
    print('IC25 + IC22 v2.22 + IC30 OK:',len(data),'bytes',flush=True)
    print('Optional SVGs:',list(artwork(root/'artwork/d50')),flush=True)
    raise SystemExit(subprocess.run([root/'build'/'probe',*sys.argv[2:]],input=data).returncode)
