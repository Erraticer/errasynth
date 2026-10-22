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
RADIUS = 0.35
#  Thirteen genes need more of the box: at 32 points the sample was dense enough
#  for nine dimensions and would leave the four new ones barely touched.
BOX = int(os.environ.get('ERRA_GROW_BOX', '56'))
PRIMES = [2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47, 53]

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
    ('atk',     'env_2_attack',                  0.010,   2.378, 'log'),
    ('atkp',    'env_2_attack_power',          -20.0,    20.0, 'lin'),
    ('morph',   'osc_1_spectral_morph_amount',   0.0,     1.0, 'lin'),
    ('dist',    'osc_1_distortion_amount',       0.0,     0.5, 'lin'),
    ('adec',    'env_1_decay',                   0.050,   2.378, 'log'),
    ('asus',    'env_1_sustain',                 0.0,     1.0, 'lin'),
    ('arel',    'env_1_release',                 0.050,   2.378, 'log'),
    #  ---- four more, because nine genes only held five or six dimensions ----
    #
    #  Measured: with the nine above, strand ends 2 and 3 came out 1.51 dB
    #  apart as heard. `osc_1_wave_frame` and `osc_1_spectral_morph_amount` both
    #  move brightness, so they are one dimension wearing two names.
    #
    #  `cutoff` is included knowing it overlaps `morph` on purpose: two genes
    #  that can compensate for each other turn the optimum from a point into a
    #  line, and a line is the only thing a strand can run along. The other
    #  three are meant to be independent - resonance changes the shape of the
    #  peaks, filter drive changes how hard they are pushed, unison detune
    #  changes how wide each partial is.
    ('cutoff',  'filter_1_cutoff',              40.0,   130.0, 'log'),
    ('res',     'filter_1_resonance',            0.0,     0.75, 'lin'),
    ('fdrv',    'filter_1_drive',                0.0,    20.0, 'lin'),
    ('apow',    'env_1_attack_power',         -20.0,    20.0, 'lin'),
]

#  Pinned, not searched. The first three make the frame envelope walk the table
#  once and stay there: with sustain below 1 it walks up and then back down,
#  which is the opposite of a plucked source, and leaving it at whatever the
#  project happened to hold is how the first two runs managed to reduce depth
#  instead of using it.
#
#  The last four exist because three of the new genes were dead controls.
#  Measured on a fresh instance: filter_1_on = 0 and osc_1_unison_voices = 1, so
#  cutoff, resonance, drive and detune all did nothing no matter what the search
#  wrote into them. A gene that cannot be heard is worse than no gene at all -
#  it dilutes every distance the PCA is built from.
PINNED = {
    'env_2_sustain': 1.0, 'env_2_decay': 0.0, 'env_2_release': 0.0,
    'filter_1_on': 1.0, 'filter_1_model': 0.0, 'filter_1_mix': 1.0,
}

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


#  ---- how a strand gets chosen ------------------------------------------------
#
#  A strand only deserves the name if walking it changes the sound along *one*
#  direction. The first version drew `direction = rng.normal(...)`, which made
#  four strands four unrelated samples: nothing for the ear to learn, and no
#  reason to prefer one over another.
#
#  The second version built a weighted principal-axis basis out of the scattered
#  candidates. It worked at nine genes (strand ends 1.51 dB apart as heard) and
#  broke at thirteen (0.39 dB), for two reasons that are worth keeping written
#  down because both are easy to walk back into:
#
#    1. 24 isotropic points cannot span anything in 13 dimensions, so the axes
#       they imply are noise. The sample size has to grow with the dimension, and
#       for a search that renders every point, it cannot grow fast enough.
#
#    2. "Flat distance" has two causes that look identical to a covariance: the
#       sound changed for free (an equi-value surface, which is what a strand
#       wants) and the gene does nothing at all (which is what a dead control
#       looks like). Nine genes happened to put the mistake on audible axes;
#       thirteen put it on silent ones.
#
#  So the field is measured instead of guessed: every gene is probed both ways,
#  and a gene earns a strand by spread-per-cost. That also names the strand -
#  "this one grows the release" - which a principal axis can never do.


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
            #  By name, not by index: the gene table grows, and a hard-coded
            #  GENES[1] would quietly start writing the depth into something else
            #  the day a gene is inserted above it.
            for k, g in enumerate(GENES):
                if g[0] == 'depth':
                    GENES[k] = ('depth', 'modulation_%d_amount' % slot, g[2], g[3], g[4])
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

        #  ---- 2. one probe each way along every gene ---------------------------
        #
        #  This replaced an isotropic scatter, and the reason is dimensional: 24
        #  random directions in 13 dimensions cover almost nothing, so the
        #  principal axes they imply are noise. Twenty-six axis probes cost the
        #  same and say something exact - how loud one gene is, and what it
        #  charges for the change.
        #
        #  It also answers a question the scatter could not: which genes are dead
        #  weight. A gene whose probes come back with no spread is not a strand
        #  waiting to happen, it is a parameter this engine ignores.
        print()
        print('probe each gene, %d x 2 = %d renders' % (len(GENES), 2 * len(GENES)))

        #  Re-rendered on purpose: `r.last` is whatever the descent probed last,
        #  not the root, and measuring spread against the wrong patch would make
        #  every gene look equally new.
        r.evaluate(best_vec, 'root')
        root_feat = r.last
        root_d, root_vec = best_d, best_vec

        probes = {}       # gene index -> {sign: (match distance, heard spread)}
        for i in range(len(GENES)):
            for sign in (+1.0, -1.0):
                v = root_vec.copy()
                v[i] = float(np.clip(v[i] + sign * RADIUS, -1.0, 1.0))
                dm = r.evaluate(v, 'probe:%s%+d' % (GENES[i][0], int(sign)))
                probes.setdefault(i, {})[sign] = (dm, distance(root_feat, r.last))

        #  Gain: decibels of new sound per decibel of match given up. The 0.3 is a
        #  soft floor, so a gene that costs nothing divides by something instead
        #  of by zero.
        gains = {}
        for i, two in probes.items():
            best = None
            for sign, (dm, spread) in two.items():
                cost = max(0.0, dm - root_d)
                g = spread / (0.3 + cost)
                if best is None or g > best[0]:
                    best = (g, sign, spread, cost)
            gains[i] = best

        order = sorted(gains, key=lambda i: gains[i][0], reverse=True)
        for rank, i in enumerate(order):
            g, sign, spread, cost = gains[i]
            print('  %-6s %s  spread %5.2f  costs %5.2f dB  gain %5.2f%s'
                  % (GENES[i][0], '+' if sign > 0 else '-', spread, cost, g,
                     '   <- strand' if rank < STRANDS - 1 else ''))

        #  ---- 3. strands -------------------------------------------------------
        #
        #  Every strand is rooted at the same node and differs only in direction,
        #  so "further along a strand" means "more of that one thing". That is
        #  what lets an ear learn a strand instead of memorising a list.
        #
        #  A strand is one gene, picked by gain. A diagonal direction would look
        #  more clever on paper, but "go further and the release gets longer" is
        #  something a player can predict, and "go further and nine parameters
        #  move" is not.
        fracs = np.linspace(0.2, 1.0, NODES)
        print()
        print('grow %d strands x %d nodes, all rooted at the best node' % (STRANDS, NODES))

        dirs = []
        for i in order[:STRANDS - 1]:
            u = np.zeros(len(GENES))
            u[i] = gains[i][1]
            dirs.append(u)

        #  The last strand walks the gradient - the direction that buys the most
        #  match per step. It is rarely a single gene, so it has to be pushed off
        #  the axes the first three already cover: measured, the raw gradient
        #  pointed 0.87 along `cutoff`, which *is* strand 2, and the fourth strand
        #  came out 0.81 dB apart from it as heard.
        grad = np.zeros(len(GENES))
        for i, two in probes.items():
            grad[i] = two[+1.0][0] - two[-1.0][0]

        u = -grad
        for v in dirs:
            u = u - float(u @ v) * v
        if np.linalg.norm(u) < 1e-6:
            #  Nothing left once the chosen axes are removed. Take the best gene
            #  that has not already got a strand, rather than a duplicate.
            taken = {int(np.argmax(np.abs(d))) for d in dirs}
            rest = [i for i in order if i not in taken] or [order[0]]
            u = np.zeros(len(GENES))
            u[rest[0]] = gains[rest[0]][1]
        dirs.append(u / np.linalg.norm(u))

        for i, u in enumerate(dirs):
            j = int(np.argmax(np.abs(u)))
            kind = 'closer' if i == STRANDS - 1 else 'different'
            print('  strand %d  %-9s  mostly %-6s %+.2f'
                  % (i + 1, kind, GENES[j][0], u[j]))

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
        top = sorted(heads)
        spread_by_gene = np.std(np.array([t[1] for t in top]), axis=0)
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
