#!/usr/bin/env python3
"""Calculates the FIR coefficients of the LTE bandwidth modes.

The FIR filter operates at two times the sample rate. The passband is the
occupied LTE bandwidth. The stopband starts at the occupied bandwidth of the
adjacent channel. The script writes src/fir_lte.h. It uses only the Python
standard library.

Usage: gen_fir_lte.py [--check] [output file]
"""
import cmath
import math
import pathlib
import sys

NUM_TAPS = 128
# The driver sets the RX FIR gain to -6 dB and the TX FIR interpolates by 2.
# Thus a sum of 65536 gives a gain of 0 dB.
COEF_SUM = 65536
KAISER_BETA = 6.2

# Name, channel bandwidth, occupied bandwidth, sample rate (all in MHz).
SETS = [
    ("1m4", 1.4, 1.08, 1.92),
    ("3m", 3.0, 2.7, 3.84),
    ("5m_20m", 20.0, 18.0, 30.72),
]

# These modes use the set 5m_20m.
SAME_RATIO = [(5.0, 4.5, 7.68), (10.0, 9.0, 15.36), (15.0, 13.5, 23.04)]

MAX_RIPPLE_DB = 0.1
MIN_STOPBAND_DB = 60.0


def bessel_i0(x):
    total = term = 1.0
    k = 1
    while term > total * 1e-12:
        term *= (x / (2 * k)) ** 2
        total += term
        k += 1
    return total


def edges(channel, occupied, rate):
    """Returns the passband and stopband edges relative to the FIR rate."""
    return occupied / 2 / (2 * rate), (channel - occupied / 2) / (2 * rate)


def design(f_pass, f_stop):
    """Designs a windowed-sinc low-pass filter with integer coefficients."""
    cutoff = (f_pass + f_stop) / 2
    mid = (NUM_TAPS - 1) / 2
    taps = []
    for n in range(NUM_TAPS):
        t = n - mid
        sinc = math.sin(2 * math.pi * cutoff * t) / (math.pi * t)
        window = bessel_i0(KAISER_BETA * math.sqrt(1 - (t / mid) ** 2))
        taps.append(sinc * window / bessel_i0(KAISER_BETA))
    scale = COEF_SUM / sum(taps)
    return [round(t * scale) for t in taps]


def response_db(taps, freq):
    total = sum(c * cmath.exp(-2j * math.pi * freq * n)
                for n, c in enumerate(taps))
    return 20 * math.log10(max(abs(total) / COEF_SUM, 1e-9))


def measure(taps, f_pass, f_stop):
    """Returns the passband ripple and the stopband attenuation in dB."""
    passband = [response_db(taps, f_pass * i / 200) for i in range(201)]
    stopband = [response_db(taps, f_stop + (0.5 - f_stop) * i / 400)
                for i in range(401)]
    return max(abs(x) for x in passband), -max(stopband)


def header():
    out = [
        "/*******************************************************************************",
        " *  @file: fir_lte.h",
        " *",
        " *  @brief: FIR coefficients of the LTE bandwidth modes.",
        " *",
        " *  scripts/gen_fir_lte.py writes this file. Do not change it by hand.",
        "*******************************************************************************/",
        "#ifndef FIR_LTE_H",
        "#define FIR_LTE_H",
        "",
        "#include <stdint.h>",
        "",
        f"#define FIR_LTE_NUM_TAPS    {NUM_TAPS}",
    ]
    for name, *band in SETS:
        f_pass, f_stop = edges(*band)
        taps = design(f_pass, f_stop)
        ripple, stop = measure(taps, f_pass, f_stop)
        print(f"{name}: ripple {ripple:.3f} dB, stopband {stop:.1f} dB, "
              f"maximum {max(taps)}")
        if ripple > MAX_RIPPLE_DB or stop < MIN_STOPBAND_DB:
            sys.exit(f"{name}: the filter does not agree with the limits.")
        if max(map(abs, taps)) > 32767 or taps != taps[::-1]:
            sys.exit(f"{name}: a coefficient is not correct.")
        out += ["", f"/* Passband ripple {ripple:.3f} dB, stopband "
                f"{stop:.1f} dB. */",
                f"static const int16_t fir_lte_{name}[FIR_LTE_NUM_TAPS] = {{"]
        for i in range(0, NUM_TAPS, 8):
            out.append("    " + ", ".join(f"{c}" for c in taps[i:i + 8]) + ",")
        out.append("};")
    return "\n".join(out + ["", "#endif", ""])


def main():
    args = sys.argv[1:]
    check = "--check" in args
    args = [a for a in args if a != "--check"]
    path = (pathlib.Path(args[0]) if args else
            pathlib.Path(__file__).parent.parent / "src" / "fir_lte.h")

    reference = edges(*SETS[-1][1:])
    for band in SAME_RATIO:
        if any(abs(a - b) > 1e-9 for a, b in zip(edges(*band), reference)):
            sys.exit(f"{band}: this mode needs a different filter.")

    text = header()
    if check:
        if path.read_text() != text:
            sys.exit(f"{path} is not up to date.")
        print(f"{path} is up to date.")
    else:
        path.write_text(text)


if __name__ == "__main__":
    main()
