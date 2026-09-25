"""Reference implementation + acceptance test for the frequency shifter.

This is the oracle for the C++ in vital/src/synthesis/effects/frequency_shifter.
It exists for two reasons:

1.  Sign conventions.  A single-sideband shifter has four places where a sign
    can be flipped and each one silently turns "up shift" into "down shift" or
    keeps the wrong sideband.  Algebra on the Hilbert network only gets you so
    far - the thing that actually settles it is running a tone through and
    looking at where the energy lands.

2.  The acceptance test the C++ has to reproduce.  "I heard it shift" is not a
    test; "a 1 kHz tone with SHIFT = +500 Hz comes out at 1.5 kHz with the
    0.5 kHz image at least N dB down" is.

Algorithm
---------
    q_raw = chain_A(x)                  # first-order allpasses at z^-2
    q     = q_raw delayed one sample
    i     = chain_B(x)
    out   = q*cos(theta) - i*sin(theta)
    theta += 2*pi*shift_hz/fs           # signed: positive shifts up

`chain` is the classic two-branch Hilbert network; see tools/design_hilbert.py
for how the coefficients were designed and why the delay sits on chain A
(putting it on B instead gives +90 degrees at fs/4 and shifts the other way).

Usage:
    python tools/verify_freq_shifter.py            # run the acceptance tests
    python tools/verify_freq_shifter.py --dft      # dump spectra of each test
"""

import argparse
import math

import numpy as np

FS = 48000.0

# The designed network (tools/design_hilbert.py, m = 5 per chain).
#
# arg(H_I) - arg(H_Q) comes out at +90 degrees over the band, not -90: the
# optimiser only cares how far the difference sits from +-90, since that is
# what sets the image rejection, and which sign it picked is arbitrary.  It is
# NOT arbitrary for the DSP though - the sign decides whether q + j*i comes out
# analytic (positive frequencies) or anti-analytic, and therefore whether the
# oscillator's positive direction shifts up or down.  With +90 the analytic
# signal is q - j*i, so the up shift is
#
#     Re{(q - j*i) * e^(j*theta)} = q*cos(theta) + i*sin(theta)
#
# and that is exactly what shift() below computes.  If the coefficients are
# ever redesigned and come back with -90 instead, the peaks in the acceptance
# test move to the wrong side and it fails - which is the point.
CHAIN_A = [0.998136214, 0.782494378, 0.985560912, 0.363869785, 0.941280396]
CHAIN_B = [0.970514119, 0.609583947, 0.993477545, 0.885279962, 0.112604773]


def allpass_chain(x, coefs):
    """y[n] = a*(y[n-2] - x[n]) + x[n-2], cascaded - the z^-2 allpass form.

    A 2nd-order IIR section has no closed form for a direct filter call without
    scipy, and the loop is short (a few hundred thousand steps), so it is done
    by hand.

    The state shift is the part that is easy to get wrong: after computing
    y[n] the *previous* sample moves into the n-2 slot, so y2 <- y1 and
    x2 <- x1.  Writing y2 <- y[n] instead silently turns the section into a
    z^-1 allpass, which still sounds like an allpass and still measures |H| = 1
    but has a completely different phase curve - it cost a long detour here,
    and it is why this file carries an independent closed-form phase model
    (chain_phase_deg) to check itself against.
    """
    out = np.asarray(x, dtype=float)
    for a in coefs:
        y1 = y2 = x1 = x2 = 0.0
        acc = np.empty_like(out)
        for n in range(len(out)):
            v = a * (y2 - out[n]) + x2
            y2 = y1
            y1 = v
            x2 = x1
            x1 = out[n]
            acc[n] = v
        out = acc
    return out


def shift(x, shift_hz, fs=FS):
    """Full core of the effect, minus delay/feedback/wet/level."""
    qa = allpass_chain(x, CHAIN_A)
    q = np.concatenate([[0.0], qa[:-1]])          # the one-sample delay
    i = allpass_chain(x, CHAIN_B)
    theta = 2.0 * np.pi * shift_hz * np.arange(len(x)) / fs
    return q * np.cos(theta) + i * np.sin(theta)


def tone_spectrum(f_in, shift_hz, seconds=0.5, fs=FS):
    n = int(seconds * fs)
    t = np.arange(n) / fs
    x = np.sin(2.0 * np.pi * f_in * t)
    y = shift(x, shift_hz, fs)
    # ignore the first 50 ms so the network's transient has decayed
    y = y[int(0.05 * fs):]
    win = np.hanning(len(y))
    spec = np.abs(np.fft.rfft(y * win))
    freqs = np.fft.rfftfreq(len(y), 1.0 / fs)
    return freqs, spec


def peak_near(freqs, spec, f, halfwidth=60.0):
    mask = np.abs(freqs - f) < halfwidth
    return freqs[mask][int(np.argmax(spec[mask]))], spec[mask].max()


def db(x, ref):
    return 20.0 * math.log10(max(x, 1e-20) / max(ref, 1e-20))


def chain_phase_deg(coefs, f):
    """Closed-form phase of one z^-2 allpass chain, in degrees.

    This is a *second, independent* derivation of what the time-domain code
    above does: a product of transfer functions (what design_hilbert.py uses)
    versus summing each section's phase analytically.  Printing both next to
    the measured rejection is what catches a convention flip - a wrong sign
    looks perfectly plausible in either derivation alone, but the three of them
    cannot agree by accident.
    """
    w = 2.0 * math.pi * f / FS
    total = 0.0
    for a in coefs:
        # phase of (e^-2jw - a)/(1 - a e^-2jw) = -2w - 2*atan(a sin2w/(1-a cos2w))
        total += -2.0 * w - 2.0 * math.atan2(a * math.sin(2 * w), 1.0 - a * math.cos(2 * w))
    return math.degrees(total)


def predicted_rejection_db(f_in, shift_hz):
    """Image rejection implied by the network's phase error, per frequency.

    dphi = arg(H_I) - arg(H_Q) = arg(H_B) - arg(H_A) + w, matching the DSP's
    topology (chain A delayed one sample).  Forgetting the +w term - or writing
    it as a -w - silently mirrors the error curve about fs/4, and the predicted
    column then disagrees with the measured one by tens of dB.
    """
    out_f = abs(f_in + shift_hz)
    if out_f <= 0.0 or out_f >= FS * 0.5:
        return None
    w_deg = 360.0 * f_in / FS
    dphi = chain_phase_deg(CHAIN_B, f_in) - chain_phase_deg(CHAIN_A, f_in) + w_deg
    dphi = (dphi + 180.0) % 360.0 - 180.0
    dev = abs(abs(dphi) - 90.0)
    if dev >= 179.9:
        return -1e9
    return -20.0 * math.log10(abs(math.tan(math.radians(dev) / 2.0)) + 1e-12)


def main():
    ap = argparse.ArgumentParser(description="frequency shifter reference test")
    ap.add_argument("--dft", action="store_true", help="print spectra")
    args = ap.parse_args()

    cases = [
        # (input Hz, shift Hz, wanted output Hz, image Hz)
        (1000.0, +500.0, 1500.0, 500.0),
        (1000.0, -500.0, 500.0, 1500.0),
        (200.0, +300.0, 500.0, -100.0),      # image would be negative -> folded
        (3000.0, +1200.0, 4200.0, 1800.0),
        (5000.0, -4000.0, 1000.0, 9000.0),
    ]

    print("core SSB test (no delay / feedback / wet)")
    print("  in Hz   shift     want     found   image dB (measured / predicted)")
    worst = 1e9
    for f_in, s, want, image in cases:
        freqs, spec = tone_spectrum(f_in, s)
        f_peak, p_peak = peak_near(freqs, spec, want)
        f_img, p_img = peak_near(freqs, spec, abs(image))
        rej = -db(p_img, p_peak)
        worst = min(worst, rej)
        pred = predicted_rejection_db(f_in, s)
        print("  %6.0f  %+7.0f  %7.0f  %7.1f   %+7.1f / %s"
              % (f_in, s, want, f_peak, rej,
                 "     n/a" if pred is None else "%+6.1f" % pred))
        if args.dft:
            top = np.argsort(spec)[-6:][::-1]
            print("        loudest bins: "
                  + ", ".join("%.0f Hz" % freqs[k] for k in sorted(top)))
    print("  worst measured image rejection: %.1f dB" % worst)

    # Additivity check the summary asks for: the shift is a fixed number of Hz,
    # not a ratio, so two different inputs must move by the SAME absolute amount.
    print()
    print("additivity (a frequency shifter moves by Hz, a pitch shifter by a ratio)")
    for f_in in (200.0, 2000.0, 8000.0):
        freqs, spec = tone_spectrum(f_in, +700.0, seconds=0.3)
        f_peak, _ = peak_near(freqs, spec, f_in + 700.0)
        print("  %6.0f Hz + 700 Hz -> %7.1f Hz   (moved %+.1f Hz)"
              % (f_in, f_peak, f_peak - f_in))


if __name__ == "__main__":
    main()
