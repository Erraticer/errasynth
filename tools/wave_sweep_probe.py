"""Developer A/B measurement. Requires numpy and a disposable ErraAgentProbe."""
import argparse
import json
import math
from pathlib import Path
import subprocess
import tempfile

import numpy as np
import errasynth_client as es


def measure(x, fs, hz):
    # Two whole seconds at steady state. Keep +/- 500 Hz around A6.
    n = 2 * fs
    y = x[fs//2:fs//2+n]
    assert len(y) == n and np.isfinite(x).all()
    ft = np.fft.rfft(y) * (2/n)
    side = ft[3520-1000:3520+1001]
    amp = np.abs(side)
    k = round(hz*2)
    stats = dict(peak=float(np.max(np.abs(y))), rms=float(np.sqrt(np.mean(y*y))),
                 carrier=float(amp[1000]), second=float(abs(ft[7040])))
    if not k:
        return stats
    idx = np.arange(-1000, 1001)
    wanted = (idx == 0) | ((abs(idx) % (2*k)) == k)
    # Total energy not on triangle sidebands, relative to the carrier band.
    stats.update(offGridDb=float(10*np.log10(max(1e-20, np.sum(amp[~wanted]**2)/np.sum(amp**2)))),
                 mainHz=float((np.argmax(amp[1001:])+1)/2))
    # Least-squares fit to a delayed, scaled triangle. Include intended odd
    # sidebands in the reference. RMS residual includes any shape changes.
    z = np.fft.ifft(np.fft.ifftshift(side), n=len(side)) * len(side)
    z *= np.exp(-.5j*np.angle(np.mean(z*z)))
    a = z.real
    t = np.arange(len(a))*2/len(a)
    phase = np.angle(np.sum(a*np.exp(-2j*np.pi*hz*t)))/(2*np.pi)
    ref = 4*abs((t*hz+phase) % 1-.5)-1
    fit = np.linalg.lstsq(np.stack([ref, np.ones_like(ref)], axis=1), a, rcond=None)[0]
    err = a - fit[0]*ref - fit[1]
    stats.update(shapeErrorPct=float(100*np.std(err)/max(np.std(a),1e-12)),
                 depth=float(abs(fit[0])))
    return stats


def run(c, fs, folder, blend):
    rows = []
    if blend:
        assert c.hello()['capabilities']['frameBlend']
        c.set_many({'osc_1_frame_blend': 1}, strict=True)
    param = 'osc_1_wave_frame'
    c.set_many(dict(osc_1_random_phase=0, osc_1_unison_voices=1, osc_1_unison_detune=0,
                    osc_1_wave_frame=0, osc_1_distortion_type=0, lfo_1_sync=0,
                    lfo_1_smooth_mode=0, lfo_1_frequency=-1), strict=True)
    c.lfo_shape(1, 'set', [[0, 0], [.5, 1], [1, 0]])
    def render(case, hz=0):
        batch = c.call(cmd="analyzeIsolated", seconds=4, wavDir=folder,
                       grid=dict(notes=[93], velocitiesMidi=[100]))
        assert batch['sampleRate'] == fs and batch['warmupDiscarded']
        wav = Path(batch['renders'][0]['wav'])
        data = wav.read_bytes()
        at = data.index(b'data', data.index(b'fmt '))+8
        x = np.frombuffer(data, dtype='<f4', offset=at, count=8*fs).reshape(-1,2)[:,0].astype(float)
        metrics = measure(x, fs, hz)
        print(fs, case, hz, *(f'{v:.5g}' for v in metrics.values()), flush=True)
        rows.append(dict(rate=fs, case=case, hz=hz, **metrics))
    for case, span in [('wide',255), ('narrow',8), ('adjacent',1), ('opposite',1)]:
        c.generate_harmonics(1, [1])
        samples = np.sin(np.arange(2048)*(2*np.pi/2048)*(1 if case=='opposite' else 2))
        c.wave_frame(1, span, 'set', revision=c.wave_frame(1,0)['revision'], insert=True,
                     samples=(-samples if case=='opposite' else samples).tolist(), morph='time')
        assert c.wave_frame(1,span)['positions'] == [0,span]
        if span == 1:
            for pos in (0, .25, .5, .75, 1):
                c.set(param, pos)
                render(case+str(pos))
        c.set(param,0)
        c.mod_connect('lfo_1',param,amount=span/256,bipolar=False)
        for hz in (.5, 16, 64):
            c.set('lfo_1_frequency',math.log2(hz))
            render(case,hz)
        if case=='narrow':
            c.set_many({'osc_1_unison_voices':4,'osc_1_frame_spread':2},strict=True)
            for hz in (.5,16):
                c.set('lfo_1_frequency',math.log2(hz))
                render('spread4',hz)
            c.set_many({'osc_1_unison_voices':1,'osc_1_frame_spread':0},strict=True)
        c.mod_disconnect('lfo_1',param)
    return rows


if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('probe')
    parser.add_argument('output',type=Path)
    parser.add_argument('--blend', action='store_true', help='enable Frame Blend on OSC 1')
    args=parser.parse_args()
    p=subprocess.Popen([args.probe,'--pair'],stdout=subprocess.PIPE,text=True)
    rows=[]
    try:
        pair,a,b=p.stdout.readline().split()
        assert pair=='PAIR'
        for port,fs in ((a,48000),(b,44100)):
            with es.Client(int(port)) as c, tempfile.TemporaryDirectory() as folder:
                assert c.hello()['pid']==p.pid
                rows.extend(run(c,fs,folder,args.blend))
                args.output.write_text(json.dumps(rows,indent=2),encoding='utf8')
    finally:
        p.terminate()
        p.wait(timeout=10)
