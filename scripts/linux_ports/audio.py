"""Exercise production FXP conversion with locally generated WAVs."""
from pathlib import Path
import sys, subprocess, json
d=Path.cwd()
if not __debug__:
    raise SystemExit("Python assertions are required")
import struct,base64,wave,math
cap=1<<22
cases=[('w',n,1) for n in [0,1,2047,2048,2049,4095,4096,3*2048,2048*255,524287,524288,524289,526336]]
cases+=[('s',n,c) for c in (1,2) for n in ([0,1,10,2048,cap-1,cap,cap+1] if c==1 else [1,10,4097,cap+1])]
(d/'cases.txt').write_bytes(''.join('%s %d %d\n'%t for t in cases).encode())
pattern=[0,1,-1,8192,-8192,16384,-16384,20480,-20480,32767,-32768,1023,-30001]
def raw(seq,size):
    return (seq*(1+size//len(seq)))[:size]
def stereo(ch):return [pattern[(i+5*ch)%len(pattern)] for i in range(len(pattern))]
for kind,n,c in cases:
    seq=b''.join(struct.pack('<h',stereo(ch)[i]) for i in range(len(pattern)) for ch in range(c))
    with wave.open(str(d/f'fixture-{c}-{n}.wav'),'wb') as fp:
        fp.setparams((c,2,48000,0,'NONE','not compressed'))
        fp.writeframes(raw(seq,n*c*2))
subprocess.run([sys.argv[1], 'port'], check=True)
peak=0;pcm_max=0;frames=0;points=0
for i,(kind,n,c) in enumerate(cases):
    j=json.loads((d/f'port-{i}.json').read_bytes())
    if not j:
        assert n<(2048 if kind=='w' else 1)
    elif kind=='w':
        keys=j['groups'][0]['components'][0]['keyframes']
        for idx,k in enumerate(keys):
            x=base64.b64decode(k['wave_data'],validate=True)
            assert len(x)==8192
            frames+=1
            for offset,(v,) in enumerate(struct.iter_unpack('<f',x)):
                assert math.isfinite(v)
                peak=max(peak,abs(v-pattern[(idx*2048+offset)%len(pattern)]/32768.))
    else:
        for ch in range(c):
            suf='-'+str(ch)+'.pcm'
            after=(d/f'port-{i}{suf}').read_bytes()
            assert len(after)==2*min(cap,n)
            points+=len(after)//2
            ref=stereo(ch)
            first=after[:2*len(pattern)]
            assert raw(first,len(after))==after
            for x,(v,) in enumerate(struct.iter_unpack('<h',first)):
                pcm_max=max(pcm_max,abs(v-ref[x]*32767./32768))
print('frames decoded',frames,'peak abs delta vs int16/32768',peak,'PCM samples',points,'max deviation in int16 units from x*32767/32768',pcm_max)
assert peak<1e-6 and pcm_max<=0.501
print('PASS 24 FXP WAV conversion cases')
