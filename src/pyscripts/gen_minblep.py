#!/usr/bin/env python3
import argparse, numpy as np

def minblep_table(zc, os, cutoff=0.48, beta=10.0):
    n = zc * os + 1 # odd -> symmetric, centred
    t = (np.arange(n) - (n - 1) / 2) / os # time in output samples, +-zc/2
    proto = 2 * cutoff * np.sinc(2 * cutoff * t) * np.kaiser(n, beta)

    # minimum phase by folding the real cepstrum (big FFT = no cepstral aliasing)
    nfft = 1 << int(np.ceil(np.log2(n * 64)))
    mag = np.abs(np.fft.fft(proto, nfft))
    logmag = np.log(np.maximum(mag, mag[0] * 1e-7)) # -140 dB floor (10^(-140/20) = 1e-7)
    cep = np.fft.ifft(logmag).real
    fold = np.zeros(nfft); fold[0] = 1; fold[1:nfft // 2] = 2; fold[nfft // 2] = 1
    mp = np.fft.ifft(np.exp(np.fft.fft(cep * fold))).real

    step = np.cumsum(mp[:zc * os]) # integrate -> minBLEP
    step /= step[-1] # final value exactly 1
    return 1.0 - step # residual: ~1 -> 0

def c_array(tab, zc, os, name="fMinBlepData"):
    vals = [f"{v: .19f}f" for v in tab]
    lines = []
    for i in range(0, len(vals), 4):
        lines.append(",".join(vals[i:i + 4]) + ",")
    body = "\n".join(lines)
    return (f"static const float {name}[(BLEP_ZC * BLEP_OS)+1] = // zero-crossings = {zc}, oversampling = {os}\n"
            f"{{\n{body}\n\n{vals[-1]} // copy of last point required for interpolation\n}};\n")

if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--zc", type=int, default=32, help="zero crossings, the number of ripples in the impulse")
    ap.add_argument("--os", type=int, default=128, help="oversampling, how many samples per zero crossing are taken")
    ap.add_argument("--cutoff", type=float, default=0.48, help="fraction of output rate (0.5 = Nyquist)")
    ap.add_argument("--beta", type=float, default=10.0, help="Kaiser-Bessel window beta")
    a = ap.parse_args()
    print(c_array(minblep_table(a.zc, a.os, a.cutoff, a.beta), a.zc, a.os), end="")
