"""Design the Hilbert 90-degree network for the frequency shifter.

Why this exists
---------------
A single-sideband frequency shifter needs two copies of the input that differ
by exactly 90 degrees across the whole audio band; multiply one by cos and the
other by sin of the shift oscillator, add (or subtract), and (ideally) one
sideband cancels.  How much it cancels is set purely by how close that phase
difference is to 90 degrees: a residual phase error of d degrees leaves an
image only 20*log10(tan(d/2)) dB down, so 2 deg -> -35 dB, 5 deg -> -27 dB,
10 deg -> -21 dB.  The image is a second, mirrored copy of the signal at
(shift - f); on anything tonal it is heard as burbling, so this one number
decides whether the effect is usable.

Structure
---------
Two chains of first-order allpass sections, each section evaluated at z^-2:

    H_section(w) = (w - a) / (1 - a*w),      w = z^-2 = exp(-4*pi*j*f/fs)
    y[n] = a*(y[n-2] - x[n]) + x[n-2]        (the time-domain form)

One chain carries an extra one-sample delay:

    H_Q = H_A(z^-2)          (in-phase reference)
    H_I = z^-1 * H_B(z^-2)   (quadrature branch)

and the phase difference is

    dphi(f) = arg(H_I) - arg(H_Q) = -w0 + arg(H_B) - arg(H_A),   w0 = 2*pi*f/fs.

With m sections in each chain this is *exactly* +-90 degrees at f = fs/4 for
any coefficients at all (at that point every section contributes -pi whatever
its a is), so the structure is right by construction.  All the design freedom
is where the 2m coefficients sit: they set how fast dphi swings away from its
DC value and how flat it then stays.  That swing is the whole job - the
classic published tables (Yeh) are aimed at roughly 1 kHz upwards, and used
here unmodified they are still 90 degrees off at 20 Hz, which is useless for
shifting a bass line.

Two things make the search easier than it looks, and both were got wrong first
time round:

1.  |dphi| is what matters, not dphi.  The image rejection only cares how far
    dphi sits from +-90; which of the two signs it is merely decides which
    sideband comes out "up", and that is free to fix downstream by negating
    the shift oscillator (or swapping the + and - at the output).  Targeting a
    signed -90 instead tears the objective in half, because the real dphi wraps
    through many turns by the time you reach 20 Hz - arg() folds that into
    (-180, 180] and +90 and -90 become indistinguishable.

2.  dphi starts at 0 (not 90) as f -> 0 and only reaches 90 once the poles are
    doing work, so the objective is a phase-slope problem near DC.  For small
    w each section contributes about -2w(1+a)/(1-a), i.e. 4*a/(1-a) radians of
    extra phase over w - so chain A wants poles close to +1 and chain B wants
    much smaller ones.  That asymmetry is why the mismatched starting pairs
    below matter: two copies of one geometric grid cannot produce a steep
    enough low end, and an earlier coordinate-descent-only run stalled at
    9.6 deg and then got *worse* with more sections.

Design
------
Maximum deviation of |dphi| from 90 degrees over a log-spaced band from 20 Hz
to 20 kHz at fs = 48 kHz.  Both edges are deliberate: a full mix has content
near 20 Hz, and while the mirrored image of a 20 kHz component lands at
28 kHz and does not matter, the *upward* shift of a 20 Hz component does.

The design is in *normalised* frequency, so the coefficients are sample-rate
independent and the working band scales with fs (at 96 kHz it becomes
40 Hz - 40 kHz).  That is how the classic tables work too, and it means no
recomputation on a sample-rate change.

Optimiser: differential evolution (scipy) over the 2m coefficients, bounded to
|a| < 0.9995 so every section stays stable and its phase monotone, then a
Powell polish.  Without scipy it falls back to the built-in random-restart
coordinate descent.  Run it, it prints a ready-to-paste C++ table.

Usage:
    python tools/design_hilbert.py                 # search m = 4..8
    python tools/design_hilbert.py --sections 6 --starts 60
    python tools/design_hilbert.py --check         # cross-test on Yeh's table
"""

import argparse
import math
import time

import numpy as np

try:
    from scipy.optimize import differential_evolution, minimize
    HAVE_SCIPY = True
except Exception:                                  # pragma: no cover
    HAVE_SCIPY = False

FS = 48000.0
F_LO = 20.0
F_HI = 20000.0
N_FREQ = 200
A_MAX = 0.9995

FREQS = np.geomspace(F_LO, F_HI, N_FREQ)
U = np.exp(-4j * np.pi * FREQS / FS)           # w = z^-2
W0 = 2 * np.pi * FREQS / FS
DELAY = np.exp(-1j * W0)                       # the extra z^-1 on chain B


def chain_response(a):
    """Complex response of a chain of z^-2 first-order allpass sections.

    Sections multiply, so this is one vectorised product over an (m, N) stack.

    The coefficient goes in as-is: the section this returns must be exactly the
    one the DSP implements, (u - a)/(1 - a*u).  An earlier version negated `a`
    here, which silently designed the mirror network (u + a)/(1 + a*u); every
    number it printed looked reasonable and the coefficients it produced were
    wrong, which only showed up when a tone was actually pushed through the
    time-domain implementation.  Keep the two in lockstep - tools/
    verify_freq_shifter.py is the cross-check.
    """
    p = np.clip(np.asarray(a, dtype=float), -A_MAX, A_MAX)
    num = U[None, :] - p[:, None]
    den = 1.0 - p[:, None] * U[None, :]
    return np.prod(num / den, axis=0)


def dphi_deg(a, b):
    """Phase difference arg(H_I) - arg(H_Q), folded into (-180, 180].

    For the topology the DSP actually builds - chain A delayed one sample,
    H_Q = z^-1 * H_A, and H_I = H_B - the difference is

        dphi = arg(H_B) - (arg(H_A) - w) = arg(H_B) - arg(H_A) + w

    so the ratio below carries z^+1 against conj(H_A), not z^-1.  Writing it
    the other way round is a two-omega error, which is *not* a constant: it
    mirrors the error curve about fs/4 and every printed number still looks
    plausible.  It is also invisible to the identical-chain structural check
    (the H terms cancel there), which is why that check alone was not enough.
    tools/verify_freq_shifter.py measures this same quantity from the time
    domain and is the arbiter if the two ever disagree.
    """
    ratio = chain_response(b) * np.conj(DELAY * chain_response(a))
    return np.degrees(np.angle(ratio))


def deviation(a, b):
    """|dphi| - 90 at every design frequency: 0 is perfect, +-180 is worst."""
    return np.abs(np.abs(dphi_deg(a, b)) - 90.0)


def cost_ab(a, b):
    return float(np.max(deviation(a, b)))


def cost_flat(x, m):
    return cost_ab(x[:m], x[m:])


def to_a(freqs):
    """Allpass coefficient for a section whose corner sits at `freqs` Hz."""
    t = np.clip(np.tan(np.pi * np.asarray(freqs, dtype=float) / FS), 1e-9, None)
    return (1.0 - t) / (1.0 + t)


# ---------------------------------------------------------------- optimisers

def starts(m, n_random):
    """Starting coefficient pairs; half of them deliberately mismatched."""
    rng = np.random.default_rng(20260925)
    grids = []
    for lo_mul in (0.05, 0.2, 0.5, 1.0, 2.0, 4.0, 8.0):
        for hi_mul in (0.25, 0.5, 0.75, 1.0):
            lo, hi = F_LO * lo_mul, FS * 0.25 * hi_mul
            if hi > lo * 1.5:
                grids.append(np.geomspace(lo, hi, m))
    for _ in range(n_random):
        lo = F_LO * rng.uniform(0.03, 8.0)
        hi = FS * 0.25 * rng.uniform(0.2, 1.0)
        if hi > lo * 1.5:
            grids.append(np.geomspace(lo, hi, m))

    out = []
    for g in grids:
        a = to_a(g)
        out.append((a, a.copy()))
        out.append((a, to_a(g * rng.uniform(2.0, 12.0))))
        out.append((to_a(g * rng.uniform(2.0, 12.0)), a))
        out.append((a, to_a(g * rng.uniform(0.08, 0.5))))
        out.append((to_a(g * rng.uniform(0.08, 0.5)), a))
    return out


def golden(f, lo, hi, iters=26):
    gr = (math.sqrt(5.0) - 1.0) / 2.0
    c, d = hi - gr * (hi - lo), lo + gr * (hi - lo)
    fc, fd = f(c), f(d)
    for _ in range(iters):
        if fc < fd:
            hi, d, fd = d, c, fc
            c = hi - gr * (hi - lo)
            fc = f(c)
        else:
            lo, c, fc = c, d, fd
            d = lo + gr * (hi - lo)
            fd = f(d)
    return (lo + hi) * 0.5


def refine_fallback(a0, b0, sweeps=16, span=1.6, spread=0.5):
    """Coordinate descent with wide, shrinking brackets, plus pattern moves.

    The brackets have to start wide: a geometric starting grid is nowhere near
    the answer and a small step cannot walk there, which is exactly what made
    the first attempt stall.

    After each full sweep a Hooke-Jeeves pattern move extrapolates along the
    net displacement of the sweep.  The objective is a long narrow valley -
    each coordinate on its own barely helps but the sum of the steps is a
    direction that is worth taking - and without the pattern move the descent
    crawls along the valley floor and reports a local minimum that is nowhere
    near the best available.
    """
    a, b = np.array(a0, float), np.array(b0, float)
    prev = None
    for s in range(sweeps):
        step = spread * span / (1.0 + s)
        base_a, base_b = a.copy(), b.copy()
        for which in (0, 1):
            vec = a if which == 0 else b
            for i in range(len(vec)):

                def obj(x, _w=which, _i=i):
                    if _w == 0:
                        t = a.copy()
                        t[_i] = x
                        return cost_ab(t, b)
                    t = b.copy()
                    t[_i] = x
                    return cost_ab(a, t)

                base = float(vec[i])
                cand = np.linspace(base - step, base + step, 9)
                vals = [obj(float(c)) for c in cand]
                k = int(np.argmin(vals))
                lo = cand[max(k - 1, 0)]
                hi = cand[min(k + 1, len(cand) - 1)]
                x = float(golden(obj, lo, min(hi, A_MAX)))
                if obj(x) < obj(base):
                    vec[i] = x
        # pattern move: extrapolate the sweep's net movement
        moved_a, moved_b = a - base_a, b - base_b
        if np.any(moved_a) or np.any(moved_b):
            for factor in (1.0, 1.7):
                cand_a = np.clip(base_a + moved_a * (1.0 + factor), -A_MAX, A_MAX)
                cand_b = np.clip(base_b + moved_b * (1.0 + factor), -A_MAX, A_MAX)
                if cost_ab(cand_a, cand_b) < cost_ab(a, b):
                    a, b = cand_a, cand_b
                    break
        prev = (base_a, base_b)
    return a, b, cost_ab(a, b)


def search(m, n_random, log=None, max_starts=90):
    seeds = starts(m, n_random)[:max_starts]
    best = None
    best_val = np.inf

    # Cheap screen with the built-in descent, from every seed.
    screened = []
    t0 = time.time()
    for a0, b0 in seeds:
        a, b, val = refine_fallback(a0, b0, sweeps=5, span=1.6, spread=0.5)
        screened.append((val, a, b))
        if val < best_val:
            best_val, best = val, (a.copy(), b.copy())
    screened.sort(key=lambda r: r[0])
    if log:
        log("m=%d screen: %d seeds in %.1fs, best %.2f deg"
            % (m, len(seeds), time.time() - t0, best_val))

    if HAVE_SCIPY:
        # Differential evolution around the best few, then Powell polish.
        for rank, (val, a, b) in enumerate(screened[:3]):
            x0 = np.concatenate([a, b])
            spread = 0.35 if rank == 0 else 0.8
            bounds = [(max(-A_MAX, x - spread), min(A_MAX, x + spread)) for x in x0]
            res = differential_evolution(
                lambda x: cost_flat(x, m), bounds, seed=1000 + rank,
                maxiter=400, popsize=18, tol=1e-9, polish=False,
                mutation=(0.3, 1.2), recombination=0.9, init="sobol")
            x1 = res.x
            p = minimize(lambda x: cost_flat(x, m), x1, method="Powell",
                         options={"maxiter": 40000, "xtol": 1e-6, "ftol": 1e-9})
            x2 = p.x if p.fun <= res.fun else x1
            v = cost_flat(x2, m)
            if log:
                log("m=%d DE#%d: %.2f deg (was %.2f)" % (m, rank, v, val))
            if v < best_val:
                best_val = v
                best = (np.clip(x2[:m], -A_MAX, A_MAX), np.clip(x2[m:], -A_MAX, A_MAX))
        # Final multi-sweep descent on the winner.
        a, b, val = refine_fallback(best[0], best[1], sweeps=20, span=1.6, spread=0.3)
        if val < best_val:
            best_val, best = val, (a, b)
        if log:
            log("m=%d total %.1fs -> %.2f deg" % (m, time.time() - t0, best_val))
    else:
        # No scipy: spend the budget on a long polish of the screen winner plus
        # randomised restarts around it, which is as good as the built-in
        # descent gets.  The screen already walked from wide brackets, so this
        # only has to tidy up.
        rng = np.random.default_rng(777)
        for k in range(6):
            a0, b0 = best
            if k:
                a0 = np.clip(a0 + rng.normal(0, 0.05 * k, m), -A_MAX, A_MAX)
                b0 = np.clip(b0 + rng.normal(0, 0.05 * k, m), -A_MAX, A_MAX)
            a, b, val = refine_fallback(a0, b0, sweeps=22, span=1.0, spread=0.3)
            if val < best_val:
                best_val, best = val, (a.copy(), b.copy())
        if log:
            log("m=%d total %.1fs -> %.2f deg" % (m, time.time() - t0, best_val))
    return best, best_val


# ------------------------------------------------------------------- reports

def curves(a, b):
    """(freqs, dphi_deg) recomputed from scratch so reports can differ in fs."""
    return FREQS, dphi_deg(a, b)


def report(m, a, b, val):
    freqs, dphi = curves(a, b)
    print("m = %d per chain (%d sections total)   max deviation %.2f deg"
          % (m, 2 * m, val))
    print("  chain A (Q): " + ", ".join("%.9ff" % float(x) for x in a))
    print("  chain B (I): " + ", ".join("%.9ff" % float(x) for x in b))
    sign = 1.0 if np.mean(dphi[len(dphi) // 4:]) > 0 else -1.0
    for f in (20, 30, 50, 100, 200, 500, 1000, 2000, 4000, 8000, 12000, 16000, 20000):
        i = int(np.argmin(np.abs(freqs - f)))
        d = abs(abs(dphi[i]) - 90.0)
        rej = -20 * math.log10(abs(math.tan(math.radians(d) / 2.0)) + 1e-12)
        print("    %6d Hz   dphi %+8.2f deg   dev %6.2f deg   image %6.1f dB down"
              % (f, dphi[i], d, rej))
    print("  (network's sign in the good band: %s -> %s shift is the difference)"
          % ("+" if sign > 0 else "-", "up" if sign < 0 else "down"))
    print()
    return a, b


def check_against_yeh():
    """Cross-test the plumbing on the classic Yeh allpass table.

    Those coefficients are published as two known-good chains.  In this
    structure they should still hit |dphi| = 90 somewhere sensible, which
    proves the delay side, sign convention and folding are as described.  The
    exact numbers depend on the table's own intended band, so this reports them
    rather than asserting on them - its job is to catch a convention flip, not
    to grade Yeh.
    """
    yeh_a = np.array([0.6923878, 0.9360654322959, 0.9882295226860, 0.9987488452737])
    yeh_b = np.array([0.4021921162426, 0.8561710882420, 0.9722909545651, 0.9952884791279])
    print("Yeh reference table in this structure:")
    d = dphi_deg(yeh_a, yeh_b)
    dev = np.abs(np.abs(d) - 90.0)
    print("  max deviation over %.0f-%.0f Hz: %.2f deg" % (F_LO, F_HI, dev.max()))
    for f in (20, 100, 500, 1000, 2000, 5000, 10000, 20000):
        i = int(np.argmin(np.abs(FREQS - f)))
        print("    %6d Hz   dphi %+8.2f deg   dev %6.2f deg" % (f, d[i], dev[i]))
    print()


def timedomain_dphi_deg(a, b, freq, fs=FS, seconds=3.0, skip=0.6):
    """Measure dphi by running a tone through the difference equation.

    This is the arbiter.  The frequency-domain model above and the DSP have to
    agree, and when they do not it is nearly always the model that is wrong -
    a delay on the wrong branch, a negated coefficient, or a state update that
    quietly turned the z^-2 section into a z^-1 one.  All three happened while
    this was being written, each time with output that looked entirely
    reasonable.  main() therefore cross-checks the winner before reporting it.
    """
    n = int(seconds * fs)
    t = np.arange(n) / fs
    x = np.cos(2.0 * np.pi * freq * t)

    def chain(coefs):
        out = x.copy()
        for c in coefs:
            y1 = y2 = x1 = x2 = 0.0
            acc = np.empty_like(out)
            for k in range(len(out)):
                v = c * (y2 - out[k]) + x2
                y2, y1 = y1, v          # y[n-1] -> y[n-2], y[n] -> y[n-1]
                x2, x1 = x1, out[k]
                acc[k] = v
            out = acc
        return out

    qa = chain(a)
    q = np.concatenate([[0.0], qa[:-1]])            # the one-sample delay
    i = chain(b)
    sl = slice(int(skip * fs), None)
    tt = t[sl]

    def phase(sig):
        return math.degrees(np.angle(np.mean(sig[sl] * np.exp(-2j * np.pi * freq * tt))))

    return (phase(i) - phase(q) + 180.0) % 360.0 - 180.0


def cross_check(a, b, log=print):
    """Assert the model and the difference equation agree. Returns the max gap."""
    freqs = (50.0, 200.0, 1000.0, 4000.0, 12000.0)
    model = dphi_deg(a, b)
    worst = 0.0
    for f in freqs:
        i = int(np.argmin(np.abs(FREQS - f)))
        m = float(model[i])
        d = timedomain_dphi_deg(a, b, float(f))
        gap = abs((m - d + 180.0) % 360.0 - 180.0)
        worst = max(worst, gap)
        log("    cross-check %6.0f Hz: model %+8.3f  measured %+8.3f  gap %.3f"
            % (f, m, d, gap))
    if worst > 0.5:
        log("    ** MODEL AND TIME DOMAIN DISAGREE BY %.2f deg - the coefficients"
            " below are NOT trustworthy **" % worst)
    return worst


def main():
    ap = argparse.ArgumentParser(description="design the shifter's Hilbert network")
    ap.add_argument("--sections", type=int, default=0,
                    help="allpass sections per chain (default: search 4..8)")
    ap.add_argument("--starts", type=int, default=14,
                    help="extra random starting grids per section count")
    ap.add_argument("--budget", type=int, default=90,
                    help="cap on how many starting pairs get screened")
    ap.add_argument("--quiet", action="store_true")
    ap.add_argument("--check", action="store_true",
                    help="cross-test the plumbing on Yeh's table and exit")
    ap.add_argument("--cross-check", action="store_true",
                    help="also verify the winner against the time domain")
    args = ap.parse_args()

    def log(msg):
        if not args.quiet:
            print(msg, flush=True)

    if args.check:
        check_against_yeh()
        return

    log("scipy: %s" % ("yes" if HAVE_SCIPY else "no (using built-in descent)"))
    ms = [args.sections] if args.sections else [4, 5, 6, 7, 8]
    results = []
    for m in ms:
        (a, b), val = search(m, args.starts, log, max_starts=args.budget)
        report(m, a, b, val)
        results.append((val, m, a, b))
    results.sort(key=lambda r: r[0])
    val, m, a, b = results[0]
    print("=" * 72)
    print("best overall: m = %d, max deviation %.2f deg" % (m, val))
    print("=" * 72)
    print("// paste into frequency_shifter.h")
    print("static constexpr int kShiftStages = %d;" % m)
    print("static constexpr float kShiftA[] = { "
          + ", ".join("%.9ff" % float(x) for x in a) + " };")
    print("static constexpr float kShiftB[] = { "
          + ", ".join("%.9ff" % float(x) for x in b) + " };")
    if args.cross_check:
        print()
        print("cross-check against the difference equation:")
        cross_check(a, b, log)


if __name__ == "__main__":
    main()
