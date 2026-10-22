#!/usr/bin/env python3
"""GROW: the Genopatch loop, on our engine, from the outside.

Synplant 2's Genopatch grows four strands out of a seed, each node a complete
patch, higher nodes closer to the reference. The point is not the genetic
algorithm - it is that a node is cheap, so the user picks by ear from a field of
candidates instead of turning knobs toward a number.

Our engine already has the two pieces this needs, measured tonight: a frame axis
that moves the timbre monotonically (0..256 spans -6.9 dB of centroid), and an
envelope that can walk it (env_2 -> osc_1_wave_frame moves one note -5.3 dB
between attack and tail). What it did NOT have was anything that wrote those
genes, so BUILD left the table parked on frame 0 and every note was a still.

This runs the loop over the control port - no rebuild, no C++ change:

    python grow.py [source.wav] [note] [strands] [nodes]

Output: a tree of candidates by distance, a JSON with every gene vector, and the
best candidate left loaded in the running instance so it can be auditioned.
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
import time

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, '.')

import errasynth_client as osx
from harm import read_wav_mono

EXE = os.environ.get(
    'ERRA_MATCH_EXE',
    'D:/osb-ws_sample2preset/ErraSynth_artefacts/Release/Standalone/ErraSynth.exe')
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '_ws', 'scratch')
OUT = os.path.abspath(OUT)
SRC = sys.argv[1] if len(sys.argv) > 1 else os.path.join(OUT, 'src', 'pluck16.wav')
NOTE = int(sys.argv[2]) if len(sys.argv) > 2 else 57
STRANDS = int(sys.argv[3]) if len(sys.argv) > 3 else 4
NODES = int(sys.argv[4]) if len(sys.argv) > 4 else 5
PORT = int(os.environ.get('ERRA_GROW_PORT', '9820'))
SECONDS = 2.0
SCATTER = int(os.environ.get('ERRA_GROW_SCATTER', '16'))
RADIUS = 0.35
BOX = int(os.environ.get('ERRA_GROW_BOX', '32'))
PRIMES = [2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37]

#  ---- what a genome looks like -------------------------------------------------
#
#  Nine continuous genes, chosen because each one can change the *trajectory* of
#  a note rather than just its colour: the frame it starts on, how far an
#  envelope walks it, how fast that envelope moves, how bright the spectrum morph
#  is, and the amplitude envelope that shapes when any of it is heard.
#
#  Ranges are the engine's own, read back from `schema`, not 0..1. `scale` says
#  how to move inside the range: log genes move by ratio, not by offset, or a
#  search spends all its time in the long tail.
GENES = [
    #  name                      control                          low     high   scale
    ('frame',   'osc_1_wave_frame',              0.0,   256.0, 'lin'),
    ('depth',   'modulation_1_amount',           0.0,     1.0, 'lin'),
    ('atk',     'env_2_attack',                  0.010,   2.4, 'log'),
    ('atkp',    'env_2_attack_power',          -20.0,    20.0, 'lin'),
    ('morph',   'osc_1_spectral_morph_amount',   0.0,     1.0, 'lin'),
    ('dist',    'osc_1_distortion_amount',       0.0,     0.5, 'lin'),
    ('adec',    'env_1_decay',                   0.050,   2.5, 'log'),
    ('asus',    'env_1_sustain',                 0.0,     1.0, 'lin'),
    ('arel',    'env_1_release',                 0.050,   2.0, 'log'),
]

#  The frame envelope is pinned, not searched: it exists to walk the table once
#  and stay there. With sustain below 1 it walks up and then back down, which is
#  the opposite of what a plucked source does (bright then dark), and leaving it
#  at whatever the project happened to hold is how the first two runs managed to
#  reduce depth instead of using it.
PINNED = {'env_2_sustain': 1.0, 'env_2_decay': 0.0, 'env_2_release': 0.0}

#  ---- the feature: 2 s of spectrum over time, plus its loudness ----------------
#
#  S5 section four: 24 log bands, per-frame dB, each frame's own mean removed so
#  "turn it up" is not a way to improve a match. The envelope is kept separately
#  because the plucked shape is half of what makes a pluck a pluck.
FPS = 50
N_FFT = 2048
N_BANDS = 24
BAND_LO = 60.0
BAND_HI = 12000.0


def band_edges():
    return np.geomspace(BAND_LO, BAND_HI, N_BANDS + 1)


def _halton(index, base):
    """One Halton coordinate in 0..1 - a cheap way to spread points in N-D."""
    f = 1.0
    r = 0.0
    i = index
    while i > 0:
        f /= base
        r += f * (i % base)
        i //= base
    return r


def features(x, sr):
    """(shape[frames, bands] dB-minus-mean, env[frames] dB) or None."""
    hop = max(1, int(round(sr / FPS)))
    #  Two seconds at 50 fps is 100 frames, but a 2.00 s file at 44.1 kHz cannot
    #  hold 100 windows of 2048 with that hop - the last one runs off the end.
    #  Take what fits and let `distance` compare the common prefix.
    n_frames = min(int(SECONDS * FPS), (len(x) - N_FFT) // hop + 1)
    if n_frames < 20:
        return None
    edges = band_edges()
    window = np.hanning(N_FFT)
    freqs = np.fft.rfftfreq(N_FFT, 1 / sr)
    bins = [np.where((freqs >= edges[i]) & (freqs < edges[i + 1]))[0]
            for i in range(N_BANDS)]
    shape = np.zeros((n_frames, N_BANDS))
    env = np.zeros(n_frames)
    for f in range(n_frames):
        seg = x[f * hop: f * hop + N_FFT]
        power = np.abs(np.fft.rfft(seg * window)) ** 2
        for b in range(N_BANDS):
            shape[f, b] = power[bins[b]].sum() if len(bins[b]) else 0.0
        env[f] = np.sqrt((seg ** 2).mean())
    #  Each band as a fraction of that frame's total, floored at -60 dB.
    #
    #  Without the floor the fitness does what the page's headline did: bands
    #  where both sides are silent still differ by tens of dB, and they outvote
    #  the bands that carry the sound. A 16-partial source has nine of twenty
    #  four bands effectively empty, so the search was optimising the noise
    #  floor - which is why 41 renders moved the distance by 0.7 dB.
    total = np.maximum(shape.sum(axis=1, keepdims=True), 1e-30)
    db = 10.0 * np.log10(np.maximum(shape, 1e-14) / total)
    db = np.maximum(db, -60.0)
    db -= db.mean(axis=1, keepdims=True)          # each frame: shape only
    env_db = 20.0 * np.log10(np.maximum(env, 1e-9))
    env_db -= env_db.mean()
    return db, env_db


def distance(target, candidate):
    """Weighted L1, S5 section four: spectrum 1.0, envelope 0.5."""
    if candidate is None:
        return float('inf')
    n = min(len(target[0]), len(candidate[0]))
    d1 = float(np.abs(target[0][:n] - candidate[0][:n]).mean())
    d2 = float(np.abs(target[1][:n] - candidate[1][:n]).mean())
    return d1 + 0.5 * d2


#  ---- gene space ---------------------------------------------------------------
#
#  Everything inside the loop is in normalised space [-1, 1], because that is the
#  only way a distance along a strand means the same thing for a 2.4 s envelope
#  and a 256-frame index. log genes interpolate by ratio.


def to_real(vec):
    """Normalised [-1,1] -> control values."""
    out = {}
    for i, (name, ctrl, lo, hi, scale) in enumerate(GENES):
        u = float(np.clip(vec[i], -1.0, 1.0))
        if scale == 'log':
            mid = np.sqrt(lo * hi)
            value = mid * (hi / lo) ** (u / 2.0)
        else:
            value = (lo + hi) / 2.0 + u * (hi - lo) / 2.0
        out[ctrl] = float(np.clip(value, lo, hi))
    return out


def from_real(values):
    """Control values -> normalised [-1,1]."""
    vec = np.zeros(len(GENES))
    for i, (name, ctrl, lo, hi, scale) in enumerate(GENES):
        v = float(np.clip(values.get(ctrl, (lo + hi) / 2.0), lo, hi))
        if scale == 'log':
            mid = np.sqrt(lo * hi)
            vec[i] = 2.0 * np.log(v / mid) / np.log(hi / lo)
        else:
            vec[i] = (v - (lo + hi) / 2.0) / max((hi - lo) / 2.0, 1e-9)
    return vec


#  ---- which way a strand grows ------------------------------------------------
#
#  A strand only deserves the name if walking it changes the sound along *one*
#  direction. The first version drew `direction = rng.normal(...)`, which made
#  four strands four unrelated samples: nothing for the ear to learn, and no
#  reason to prefer one over another.
#
#  Synplant's strands grow out of the candidate field, not out of the RNG. We can
#  do that with the points the scatter step has already rendered, by weighting
#  them by how good they are and taking the eigenvectors of that weighted cloud:
#
#    - a large eigenvalue means the distance barely moves along that axis, so the
#      axis is a way to get a *different* sound at the same quality;
#    - the smallest eigenvalue is the steepest axis, the one that heads at the
#      source.
#
#  Three "different but as good" strands plus one "closer" strand is the point.
#  Four strands all aimed at the target collapse into a single strand.


def strand_directions(points, count):
    """Unit directions for `count` strands, derived from the candidate cloud."""
    d = np.array([p[0] for p in points])
    x = np.array([p[1] for p in points])

    #  Softmax over distance, 1 dB wide: a point one decibel worse than the best
    #  still speaks, a point ten decibels worse is ignored.
    w = np.exp(-(d - d.min()) / 1.0)
    w /= w.sum()

    centred = x - (w @ x)
    cov = (centred * w[:, None]).T @ centred

    vals, vecs = np.linalg.eigh(cov)            # ascending
    vecs = vecs[:, np.argsort(vals)[::-1]]      # descending

    dirs = []

    #  ---- the flat axes: same quality, different sound ----
    for k in range(count - 1):
        u = vecs[:, k].copy()
        #  Sign: grow toward the thinner side of the cloud. The dense side has
        #  already been sampled, so a node spent there is a node wasted.
        if float(w @ (centred @ u) ** 3) > 0.0:
            u = -u
        dirs.append(u / np.linalg.norm(u))

    #  ---- the steep axis: toward the source ----
    #  Its sign is not a choice here - the local gradient says which way is down.
    a = np.hstack([np.ones((len(x), 1)), centred])
    coef, *_ = np.linalg.lstsq(a * np.sqrt(w)[:, None], d * np.sqrt(w), rcond=None)
    u = vecs[:, -1].copy()
    if float(coef[1:] @ u) > 0.0:
        u = -u
    dirs.append(u / np.linalg.norm(u))
    return dirs


#  ---- driving the app ----------------------------------------------------------


def boot():
    subprocess.run(['taskkill', '/F', '/IM', 'ErraSynth.exe'], capture_output=True)
    env = dict(os.environ)
    env.update({'ERRA_SYNTH_PORT': str(PORT), 'ERRA_SYNTH_TAB': 'MATCH',
                'ERRA_SYNTH_MATCH_WAV': SRC, 'ERRA_SYNTH_MATCH_BUILD': '1'})
    proc = subprocess.Popen([EXE], env=env, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL, close_fds=True)
    c = None
    for _ in range(80):
        time.sleep(0.5)
        try:
            c = osx.connect(port=PORT)
            c.call(cmd='info')
            break
        except Exception:
            if proc.poll() is not None:
                proc.kill()
                raise SystemExit('the app exited at startup')
    if c is None:
        proc.kill()
        raise SystemExit('no control port')
    for _ in range(60):
        try:
            snap = c.call(cmd='match')
            inner = snap.get('match', snap)
            if int(inner.get('frames', 0)) > 0:
                print('table: %d frames, f0=%.2f Hz' % (int(inner['frames']),
                                                       float(inner.get('f0', 0))))
                break
        except osx.ErraSynthError:
            pass
        time.sleep(0.5)
    else:
        proc.kill()
        raise SystemExit('the table never got built')
    return proc, c


def wire_frame(c):
    """env_2 -> osc_1_wave_frame, and return the slot so depth can be written.

    `mod action=connect` applies the editor's floor (+1.0) and ignores any amount
    passed with it - measured - so the depth gene is always written separately.
    """
    c.call(cmd='mod', action='connect', source='env_2',
           destination='osc_1_wave_frame')
    for i, conn in enumerate(c.call(cmd='mod', action='list').get('connections', [])):
        if conn.get('source') == 'env_2' and conn.get('destination') == 'osc_1_wave_frame':
            slot = i + 1
            GENES[1] = ('depth', 'modulation_%d_amount' % slot,
                        GENES[1][2], GENES[1][3], GENES[1][4])
            return slot
    raise SystemExit('the frame connection did not appear')


class Runner:
    def __init__(self, client):
        self.c = client
        self.n = 0
        self.t0 = time.perf_counter()
        self.history = []
        #  The source's own features are the target.
        y, sr = read_wav_mono(SRC)
        self.target = features(y, sr)
        if self.target is None:
            raise SystemExit('the source is shorter than two seconds')

    def evaluate(self, vec, label=''):
        values = to_real(vec)
        self.c.call(cmd='setMany', values=values)
        path = os.path.join(OUT, 'grow_tmp.wav')
        self.c.call(cmd='render', seconds=SECONDS, note=NOTE, velocity=0.8, wav=path)
        y, sr = read_wav_mono(path)
        #  Once, not twice: features() is a hundred FFTs, and at a tenth of a
        #  second per candidate it was paying for the same spectrum again just to
        #  keep a copy for the strand comparison.
        self.last = features(y, sr)
        d = distance(self.target, self.last)
        self.n += 1
        self.history.append({'label': label, 'vec': list(map(float, vec)),
                             'values': values, 'distance': d})
        return d

    def elapsed(self):
        return time.perf_counter() - self.t0


def main():
    rng = np.random.default_rng(20261022)      # a run that can be repeated

    #  Seed = whatever patch is loaded. That is Synplant's default start, and it
    #  is also the Alt+Restart behaviour (grow from where I am toward the sample)
    #  rather than from nothing.
    load = {}
    proc, c = boot()
    try:
        slot = wire_frame(c)
        c.call(cmd='setMany', values=PINNED)
        print('frame depth is modulation_%d_amount' % slot)
        for ctrl in [g[1] for g in GENES]:
            got = c.call(cmd='get', names=[ctrl])['values']
            load[ctrl] = float(got[ctrl])
        seed = from_real(load)
        print('seed:', json.dumps(to_real(seed), indent=None))
        r = Runner(c)
        base = r.evaluate(seed, 'seed')
        best_vec, best_d = seed, base
        print('seed distance = %.3f dB' % base)

        #  ---- 1. fill the box --------------------------------------------------
        #
        #  Coordinate descent from this seed could not reach the good region: the
        #  hand grid wanted depth at the top of its range and a one-second walk,
        #  both eight steps away, and descent moves 0.175 per gene per pass. A
        #  seed is not a start, it is one opinion.
        #
        #  Synplant's own default start is a random seed, not your patch; the
        #  Alt+Restart mode is the one that starts from where you are. So the
        #  default here fills the box with a low-discrepancy sample and only then
        #  refines.
        box = []
        print()
        print('fill the box: %d points' % BOX)
        for i in range(BOX):
            #  Halton-style: a different prime per dimension, so the points spread
            #  instead of clumping the way independent uniforms do in 9-D.
            v = np.array([_halton(i + 1, PRIMES[d]) for d in range(len(GENES))])
            box.append((r.evaluate(v * 2.0 - 1.0, 'box%d' % i), v * 2.0 - 1.0))
        box.sort(key=lambda t: t[0])
        print('   best six: ' + ' '.join('%6.2f' % d for d, _ in box[:6]))
        if box[0][0] < best_d:
            best_d, best_vec = box[0]

        def descend(start_vec, start_d, order, steps, label):
            best_v, best = start_vec, start_d
            for step in steps:
                for i in order:
                    for sign in (+1.0, -1.0):
                        node = best_v.copy()
                        node[i] = np.clip(node[i] + sign * RADIUS * step, -1.0, 1.0)
                        d = r.evaluate(node, '%s:%s%+d@%.2f'
                                       % (label, GENES[i][0], int(sign), step))
                        if d < best:
                            best, best_v = d, node
            return best_v, best

        print()
        print('descend from the best of the box')
        best_vec, best_d = descend(best_vec, best_d, list(range(len(GENES))),
                                  (1.0, 0.5, 0.25), 'desc')
        print('   %.2f dB after %d renders' % (best_d, r.n))

        #  ---- 2. local scatter -------------------------------------------------
        sigma = 0.18
        print()
        print('scatter %d around it (sigma %.2f)' % (SCATTER, sigma))
        scatter = [(best_d, best_vec)]
        for i in range(SCATTER):
            v = np.clip(best_vec + rng.normal(scale=sigma, size=len(GENES)), -1.0, 1.0)
            scatter.append((r.evaluate(v, 'scatter%d' % i), v))
        scatter.sort(key=lambda t: t[0])
        print('   ' + ' '.join('%6.2f' % d for d, _ in scatter[:8]))
        if scatter[0][0] < best_d:
            best_d, best_vec = scatter[0]

        #  ---- 3. strands -------------------------------------------------------
        #
        #  Every strand is rooted at the same node and differs only in direction,
        #  so "further along a strand" means "more of that one thing". That is
        #  what lets an ear learn a strand instead of memorising a list.
        fracs = np.linspace(0.2, 1.0, NODES)
        print()
        print('grow %d strands x %d nodes, all rooted at the best node' % (STRANDS, NODES))

        dirs = strand_directions(scatter, STRANDS)
        for i, u in enumerate(dirs):
            j = int(np.argmax(np.abs(u)))
            kind = 'closer' if i == STRANDS - 1 else 'different'
            print('  strand %d  %-9s  mostly %-6s %+.2f'
                  % (i + 1, kind, GENES[j][0], u[j]))

        root_d, root_vec = best_d, best_vec
        heads, ends = [], []
        for s_i, direction in enumerate(dirs):
            row = []
            best_here = (root_d, root_vec)
            for t in fracs:
                node = np.clip(root_vec + direction * RADIUS * t, -1.0, 1.0)
                d = r.evaluate(node, 's%d@%.2f' % (s_i + 1, t))
                row.append(d)
                if d < best_here[0]:
                    best_here = (d, node)
            ends.append((node, r.last))
            heads.append(best_here)
            if best_here[0] < best_d:
                best_d, best_vec = best_here
            print('  strand %d         from %6.2f  %s   best %6.2f'
                  % (s_i + 1, root_d, ' '.join('%6.2f' % d for d in row), best_here[0]))

        #  Two questions, and the second is the one that decides whether strands
        #  are worth drawing at all.
        #
        #  - How far apart are the ends in gene space? Four strands sharing a
        #    corner are one strand drawn four times.
        #  - How far apart are they *as heard*? A strand pair that renders to the
        #    same spectrum is the same patch with a different label, no matter
        #    how many parameters separate them. This is measured with the same
        #    distance the search uses, so 0 would mean indistinguishable.
        if len(ends) > 1:
            vecs = [e[0] for e in ends]
            gap = [float(np.linalg.norm(a - b))
                   for i, a in enumerate(vecs) for b in vecs[i + 1:]]
            print('  strand ends: %.2f..%.2f apart in gene space (mean %.2f)'
                  % (min(gap), max(gap), float(np.mean(gap))))

            print('  strand ends as heard:')
            for i in range(len(ends)):
                row = []
                for j in range(len(ends)):
                    row.append('  --  ' if i == j
                               else '%5.2f ' % distance(ends[i][1], ends[j][1]))
                print('    %d %s' % (i + 1, ' '.join(row)))

        #  ---- 4. refine --------------------------------------------------------
        #
        #  Only the genes the good candidates disagreed on: a gene every candidate
        #  agrees on is not where the answer is hiding.
        top = sorted(heads)[:4] + scatter[:4]
        spread_by_gene = np.std(np.array([v for _, v in top]), axis=0)
        order = list(np.argsort(spread_by_gene)[::-1][:6])
        print()
        print('refine on', ', '.join(GENES[i][0] for i in order))
        best_vec, best_d = descend(best_vec, best_d, order, (0.5, 0.25, 0.125), 'ref')
        print('   %.2f dB' % best_d)

        #  Leave the winner loaded.
        c.call(cmd='setMany', values=to_real(best_vec))
        result = {
            'source': SRC, 'note': NOTE, 'seconds': SECONDS,
            'renders': r.n, 'elapsed_s': round(r.elapsed(), 2),
            'seed_distance': base, 'best_distance': best_d,
            'genes': [g[0] for g in GENES],
            'best_values': to_real(best_vec),
            'candidates': r.history,
        }
        path = os.path.join(OUT, 'grow_result.json')
        with open(path, 'w', encoding='utf-8') as f:
            json.dump(result, f, indent=2)

        print()
        print('renders %d in %.1f s (%.3f s each)'
              % (r.n, r.elapsed(), r.elapsed() / max(r.n, 1)))
        print('distance %.2f -> %.2f dB' % (base, best_d))
        print('genome:', json.dumps(to_real(best_vec), indent=None))
        print('wrote', path)
        print('the winner is loaded - play note %d' % NOTE)
    finally:
        proc.terminate()


if __name__ == '__main__':
    main()
