import hashlib,zipfile,pathlib
def sha(b):return hashlib.sha256(b).hexdigest()
dirs=list(pathlib.Path('/tmp/fw').glob('launcher-049-*'))
assert len(dirs)==4
for z in dirs:
 _,_,board,p=z.name.split('-')
 assert p in ('base','rx6')
 tag={'waveshare_p4_7b':'W7B','m5stack_tab5':'Tab5'}[board]+'-'+p
 dest=pathlib.Path('firmware-test/'+tag+'.zip')
 name=f'launcher_{board}_049_{p}.bin'
 b=(z/name).read_bytes()
 assert sha(b)+'  '+name in (z/'SHA256SUMS').read_bytes().decode()
 assert b[48:80].split(b'\0')[0].decode()=='0.49.0-sh.'+p+'.1' and b[80:112].split(b'\0')[0].decode()=='launcher_'+board
 cfg=(z/('sdkconfig.'+board)).read_bytes().decode().splitlines()
 assert ('CONFIG_PORTALL_P4_RX_ENGINE=y' in cfg)==(p=='rx6')
 print(tag,len(b),sha(b),flush=True)
 with zipfile.ZipFile(dest,'w',8) as out:
  out.writestr('update/launcher.bin',b)
  out.write('LICENSE','PortallTest/LICENSE-Launcher')
  out.write('/tmp/s061/LICENSE','PortallTest/LICENSE-PortallPad')
  out.write('/tmp/s061/FONT-LICENSE','PortallTest/FONT-LICENSE')
  for f in pathlib.Path('/tmp/s061/apps/PortallPad').iterdir():out.write(f,'apps/PortallPad/'+f.name)
  out.writestr('PortallTest/build.txt',tag+'\nhttps://github.com/youkorr/ESP32_P4_Launcher/tree/32db17199cd0fbab49d34cd41aa364718ad5c322\nhttps://github.com/youkorr/PortallGames/tree/4eb842beb77097aee4ac4e54868b25f1e53a91e1\n'+sha(b)+'  update/launcher.bin\n')
