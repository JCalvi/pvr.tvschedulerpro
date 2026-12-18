"""Validate the exact archives destined for the JCalvi catalog."""
import hashlib, pathlib, sys, zipfile, xml.etree.ElementTree as ET
from build import VERSION
dist=pathlib.Path('dist')
addon='pvr.tvschedulerpro'
prefix=f'{addon}-{VERSION}-'
revision=sys.argv[1]
def check(ok, reason):
    if not ok: raise ValueError(reason)
def archive(suffix):
    path=dist/(prefix+suffix+'.zip')
    digest=hashlib.sha256(path.read_bytes()).hexdigest()
    check(path.with_suffix('.zip.sha256').read_text().split()==[digest,path.name],path.name)
    z=zipfile.ZipFile(path)
    check(z.testzip() is None and len(z.namelist())==len(set(z.namelist())),path.name)
    return z
with archive('source') as z:
    for path in ['VERSION','src/Client.cpp','src/Transport.h','build.py','CMakeLists.txt','LICENSE','tests/transport.py']:
        check(z.read(addon+'-source/'+path)==pathlib.Path(path).read_bytes(),path)
for major,abi in [('21','8.3.0'),('22','9.2.0')]:
    with archive('Kodi'+major+'-windows-x64') as z:
        def read(path):return z.read(addon+'/'+path)
        manifest=ET.fromstring(read('addon.xml'))
        check(manifest.get('id')==addon and manifest.get('version')==VERSION,'manifest')
        check(manifest.find("./requires/import[@addon='kodi.binary.instance.pvr']").get('version')==abi,'ABI')
        check(manifest.findtext("./extension[@point='xbmc.addon.metadata']/platform")=='windows-x86_64','platform')
        dll=read(manifest.find("./extension[@point='kodi.pvrclient']").get('library_windows'))
        pe=int.from_bytes(dll[60:64],'little')
        check(dll[:2]==b'MZ' and dll[pe:pe+6]==b'PE\0\0\x64\x86','x64 DLL')
        check(read('SOURCE-REVISION.txt').decode().strip()==revision,'source revision')
        for path in ['LICENSE','DISTRIBUTION.md','SOURCE.md','CHANGELOG.md','resources/settings.xml']:
            check(read(path)==pathlib.Path(path).read_bytes(),path)
        icon=read('icon.png')
        check(icon.startswith(b'\x89PNG') and icon[16:24]==(1024).to_bytes(4,'big')*2,'1024 x 1024 icon')
        print('Verified Kodi',major,abi,VERSION,revision)
