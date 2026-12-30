"""Build the Windows client against an exact Kodi SDK revision."""
import base64, ctypes, hashlib, pathlib, re, subprocess, sys, zipfile, shutil, xml.etree.ElementTree as ET
root=pathlib.Path(__file__).resolve().parent
pins={'21':'a3a448d26b8d560a65655dab2cd122994dc4e146','22':'1ca8866afdedd2784a25258988ac11ff9c1ec79b'}
def run(*args):subprocess.run([str(x) for x in args],check=True)
def checkout(folder,repo,sha,sparse):
    run('git','init','-q',folder)
    run('git','-C',folder,'remote','add','origin','https://github.com/'+repo+'.git')
    run('git','-C',folder,'fetch','--depth=1','--filter=blob:none','origin',sha)
    run('git','-C',folder,'sparse-checkout','set',sparse)
    run('git','-C',folder,'checkout','--detach','FETCH_HEAD')
    assert subprocess.check_output(['git','-C',str(folder),'rev-parse','HEAD'],text=True).strip()==sha
VERSION=(root/'VERSION').read_text().strip()
if not re.fullmatch(r'[0-9]+\.[0-9]+\.[0-9]+',VERSION):raise ValueError('Invalid version')
def main():
    kodi=sys.argv[1]
    work=root/'work';work.mkdir()
    checkout(work/'sdk','xbmc/xbmc',pins[kodi],'xbmc/addons/kodi-dev-kit')
    checkout(work/'json','nlohmann/json','9cca280a4d0ccf0c08f47a99aa71d1b0e52f8d03','single_include')
    sdk=work/'sdk/xbmc/addons/kodi-dev-kit/include'
    run('cmake','-S',root,'-B',work/'build','-G','Visual Studio 18 2026','-A','x64','-T','v145',
        '-DKODI_MAJOR='+kodi,'-DKODI_INCLUDE='+str(sdk),'-DJSON_INCLUDE='+str(work/'json/single_include'))
    run('cmake','--build',work/'build','--config','Release')
    run(work/'build/Release/ram-ring-test.exe')
    run(work/'build/Release/timer-window-test.exe')
    run(sys.executable,root/'tests/transport.py',work/'build/Release/transport-test.exe')
    addon=work/'pvr.tvschedulerpro';addon.mkdir()
    shutil.copyfile(work/'build/Release/pvr.tvschedulerpro.dll',addon/'pvr.tvschedulerpro.dll')
    shutil.copytree(root/'resources',addon/'resources')
    (addon/'icon.png').write_bytes(base64.b64decode((root/'artwork/icon.png.b64').read_bytes()))
    settings=ET.parse(addon/'resources'/'settings.xml')
    if settings.findtext(".//setting[@id='port']/default")!='8420' or 'GetSettingInt("port",8420)' not in (root/'src'/'Client.cpp').read_text(encoding='utf-8'):
        raise RuntimeError('Kodi settings and client must default to TVSP port 8420')
    shutil.copyfile(root/'README.md',addon/'README.md')
    shutil.copyfile(root/'LICENSE',addon/'LICENSE')
    for name in ['LICENSE.nlohmann-json','LICENSE.Kodi','THIRD_PARTY.md','SOURCE.md','DISTRIBUTION.md','BUILDING.md','API.md','TESTING.md','CHANGELOG.md']:
        shutil.copyfile(root/name,addon/name)
    revision=subprocess.check_output(['git','-C',str(root),'rev-parse','HEAD'],text=True).strip()
    (addon/'SOURCE-REVISION.txt').write_text(revision+'\n',encoding='ascii')
    versions=(sdk/'kodi/versions.h').read_text()
    def define(key):return re.search(r'#define\s+'+key+r'\s+"([^"]+)"',versions)[1]
    xml=ET.Element('addon',id=addon.name,name='TV Scheduler Pro PVR',version=VERSION,provider_name='JCalvi')
    xml.attrib['provider-name']=xml.attrib.pop('provider_name')
    req=ET.SubElement(xml,'requires')
    # Verify the real exported ABI, not merely that the SDK header or
    # generated XML reports a compatible version. A missing _USED define
    # makes GetTypeVersion return 0.0.0 despite a correct manifest.
    dll=ctypes.CDLL(str(addon/'pvr.tvschedulerpro.dll'))
    version=dll.ADDON_GetTypeVersion
    version.argtypes=[ctypes.c_int]
    version.restype=ctypes.c_char_p
    minimum=dll.ADDON_GetTypeMinVersion
    minimum.argtypes=[ctypes.c_int]
    minimum.restype=ctypes.c_char_p
    for dep in ['GLOBAL_VERSION_'+x for x in ['MAIN','GENERAL','GUI','FILESYSTEM','NETWORK','TOOLS']]+['INSTANCE_VERSION_PVR']:
        key='ADDON_'+dep
        enum=key.replace('_VERSION_','_')
        type_id=int(re.search(r'\b'+enum+r'\s*=\s*(\d+)',versions)[1])
        expected=define(key)
        actual=version(type_id).decode('ascii')
        if actual!=expected:
            raise RuntimeError(f'{enum}: DLL reports {actual}, manifest requires {expected}')
        low=minimum(type_id).decode('ascii')
        if low=='0.0.0' or tuple(map(int,low.split('.')))>tuple(map(int,actual.split('.'))):
            raise RuntimeError(f'{enum}: invalid minimum ABI {low} for {actual}')
        print(f'ABI verified: {enum} {actual} (minimum {low})')
        ET.SubElement(req,'import',addon=define(key+'_XML_ID'),version=expected)
    # Loading and checking exports does not instantiate Kodi or access a tuner.
    print('Native DLL loaded and declared ABI verified')
    ET.SubElement(xml,'extension',point='kodi.pvrclient',library_windows='pvr.tvschedulerpro.dll')
    meta=ET.SubElement(xml,'extension',point='xbmc.addon.metadata')
    ET.SubElement(meta,'platform').text='windows-x86_64'
    ET.SubElement(meta,'summary',lang='en_GB').text='TV Scheduler Pro live TV, recordings and programme guide'
    ET.SubElement(meta,'description',lang='en_GB').text='Watch and pause live TV, schedule programmes and play recordings with TV Scheduler Pro for Windows on this PC. Enter the access key from the TVSP tray.'
    ET.SubElement(meta,'license').text='GPL-3.0-or-later'
    ET.SubElement(meta,'source').text='https://github.com/JCalvi/pvr.tvschedulerpro'
    ET.SubElement(meta,'news',lang='en_GB').text=(root/'RELEASE.md').read_text(encoding='utf-8').strip()
    ET.SubElement(ET.SubElement(meta,'assets'),'icon').text='icon.png'
    ET.indent(xml);ET.ElementTree(xml).write(addon/'addon.xml',encoding='utf-8',xml_declaration=True)
    dist=root/'dist';dist.mkdir(exist_ok=True)
    package=dist/('pvr.tvschedulerpro-'+VERSION+'-Kodi'+kodi+'-windows-x64.zip')
    with zipfile.ZipFile(package,'w',zipfile.ZIP_DEFLATED) as z:
        for f in sorted(addon.rglob('*')):
            if f.is_file():z.write(f,f.relative_to(work))
    package.with_suffix('.zip.sha256').write_text(hashlib.sha256(package.read_bytes()).hexdigest()+'  '+package.name+'\n',encoding='ascii')
if __name__=='__main__':main()
