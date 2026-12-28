# The VM's CPU has no 32-bit mode: 64-bit zygote and ABI list only, in the unpacked copy
R=/mnt/android/root; f=$R/system/etc/init/hw/init.zygote64_32.rc; [ -f $f.orig ] || cp -p $f $f.orig
awk '/^service zygote_secondary/{skip=1} /^service / && !/zygote_secondary/{skip=0} !skip' $f.orig > $f
grep -rlE 'cpu.abilist' $R --include=build.prop --include='*.prop' | while read b; do [ -f $b.orig ] || cp -p $b $b.orig; sed -E -e 's/^(.*cpu\.abilist)=.*/\1=arm64-v8a/' -e 's/^(.*cpu\.abilist32)=.*/\1=/' $b.orig > $b; grep abilist $b; done
# 32-bit audio HAL service: load the 64-bit library inside audioserver instead; drop the other 32-bit services
m=$R/vendor/etc/vintf/manifest.xml; [ -f $m.orig ] || cp -p $m $m.orig
python3 - $m <<'P'
import re,sys
p=sys.argv[1];s=open(p+'.orig').read()
s=re.sub(r'<hal format="hidl">\s*<name>android\.hardware\.audio(\.effect)?</name>\s*<transport>hwbinder</transport>',lambda x:x[0].replace('<transport>hwbinder','<transport arch="64">passthrough'),s)
s=re.sub(r'\s*<hal format="hidl">\s*<name>android\.hardware\.(cas|media\.omx)</name>.*?</hal>','',s,flags=re.S)
open(p,'w').write(s)
P
for s in vendor/etc/init/android.hardware.audio.service.rc $(cd $R; ls vendor/etc/init/*cas@1.2* vendor/etc/init/*omx@1.0* 2>/dev/null) system/etc/init/mediaserver.rc; do [ -f $R/$s ] && mv $R/$s $R/$s.off; done
sed -i -E '/vendor\.audio-hal( |$)/d' $R/system/etc/init/audioserver.rc
grep -c passthrough $m
mkdir -p /mnt/android/off; mv $R/vendor/etc/init/*.off $R/system/etc/init/*.off /mnt/android/off/ 2>/dev/null
python3 - $R <<'P'
# libraries the audio HAL needs that its linker namespace cannot reach: copy them beside the vendor ones
import subprocess,sys,os,shutil,glob
R=sys.argv[1]; V=R+'/vendor/lib64/'
src=glob.glob(R+'/system/apex/com.android.vndk*/lib64')+[R+'/system/lib64']
ok=set()
for f in glob.glob(R+'/system/etc/*.txt')+glob.glob(R+'/system/apex/com.android.vndk*/etc/*.txt'):
    if 'llndk' in f or 'vndksp' in f: ok|=set(open(f).read().split())
print('allowed',len(ok))
todo=[V+'hw/'+n for n in('android.hardware.audio@7.0-impl.so','android.hardware.audio.effect@7.0-impl.so','audio.primary.default.so','audio.r_submix.default.so')];seen=set()
while todo:
    p=todo.pop()
    for l in subprocess.run(['readelf','-d',p],capture_output=True,text=True).stdout.splitlines():
        if '(NEEDED)' in l:
            n=l.split('[')[1][:-1]
            if n in seen or n in ok: continue
            seen.add(n)
            if not os.path.exists(V+n):
                for s in src:
                    if os.path.exists(s+'/'+n): shutil.copy(s+'/'+n,V+n); print('added',n); break
                else: print('missing',n); continue
            todo.append(V+n)
P
