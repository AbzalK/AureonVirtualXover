"""Generate mono Float32 correction impulses using only the Python standard library."""
import cmath
import math
from pathlib import Path
import struct

OUT = Path(__file__).resolve().parents[1] / "examples" / "fir"
OUT.mkdir(parents=True, exist_ok=True)

for rate in (48000, 192000):
    half = round(rate * 0.025)
    taps = []
    # Gaussian cuts: 6 dB at 1 kHz and 3 dB at 6 kHz.
    for n in range(-half, half + 1):
        t = n / rate
        value = float(n == 0)
        for frequency, sigma, cut_db in ((1000, 300, 6), (6000, 1000, 3)):
            depth = 1 - 10 ** (-cut_db / 20)
            value -= (depth * 2 * math.sqrt(2 * math.pi) * sigma / rate
                      * math.exp(-2 * math.pi**2 * sigma**2 * t**2)
                      * math.cos(2 * math.pi * frequency * t))
        taps.append(value)
    payload = struct.pack(f"<{len(taps)}f", *taps)
    fmt = struct.pack("<HHIIHH", 3, 1, rate, rate * 4, 4, 32)
    body = (b"WAVEfmt " + struct.pack("<I", len(fmt)) + fmt
            + b"fact" + struct.pack("<II", 4, len(taps))
            + b"data" + struct.pack("<I", len(payload)) + payload)
    path = OUT / f"demo_correction_{rate}Hz.wav"
    path.write_bytes(b"RIFF" + struct.pack("<I", len(body)) + body)
    # Verify the serialized Float32 coefficients rather than the design doubles.
    raw = path.read_bytes()
    assert raw[0:4] == b"RIFF" and len(raw) == struct.unpack_from("<I", raw, 4)[0] + 8
    decoded = struct.unpack(f"<{len(taps)}f", raw[56:])
    assert all(math.isfinite(x) for x in decoded)
    assert decoded == decoded[::-1]
    response = {}
    for hz in (100, 1000, 3000, 6000, 12000):
        gain = abs(sum(x * cmath.exp(-2j * math.pi * hz * i / rate)
                       for i, x in enumerate(decoded)))
        response[hz] = 20 * math.log10(gain)
    assert abs(response[1000] + 6) < 0.02
    assert abs(response[6000] + 3) < 0.02
    assert abs(response[12000]) < 0.02
    print(f"{path.name}: {len(taps)} taps, 25 ms impulse delay; "
          + ", ".join(f"{hz} Hz: {db:.2f} dB" for hz, db in response.items()))
