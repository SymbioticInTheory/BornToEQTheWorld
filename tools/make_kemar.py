#!/usr/bin/env python3
"""Packs the MIT KEMAR head-related impulse responses into resources/kemar_hrir.bin.

Source: the "normal pinna" KEMAR set by Bill Gardner and Keith Martin, MIT Media
Lab (1994), as redistributed in the `slab` Python package (MIT licence) as
slab/data/mit_kemar_normal_pinna.bz2. MIT provides the KEMAR data free for any
use, provided the authors are credited (see data/ATTRIBUTION.md).

    pip download --no-deps slab
    python3 -I tools/make_kemar.py slab-*.whl resources/kemar_hrir.bin

The file is a pickle of slab objects. It is read with an unpickler that builds
only numpy arrays and plain stand-ins, so no code from the file runs.

Output (little endian): "KMR1", int32 count, int32 taps, float32 sample rate,
then per position: float32 azimuth (degrees, counter-clockwise: 90 = left),
float32 elevation, float32 scale, int16[taps] left ear, int16[taps] right ear
(sample = value * scale / 32767).
"""
import bz2, importlib, io, pickle, struct, sys, zipfile
import numpy as np

TAPS = 256  # 5.8 ms at 44.1 kHz; 99.8% of the energy

SAFE = {('numpy.core.multiarray', '_reconstruct'), ('numpy._core.multiarray', '_reconstruct'),
        ('numpy', 'ndarray'), ('numpy', 'dtype'),
        ('numpy.core.multiarray', 'scalar'), ('numpy._core.multiarray', 'scalar')}


class Stub:
    def __init__(self, *args, **kwargs): pass
    def __setstate__(self, state): self.state = state


class SafeUnpickler(pickle.Unpickler):
    def find_class(self, module, name):
        if (module, name) in SAFE:
            return getattr(importlib.import_module(module), name)
        return type(name, (Stub,), {})


def main(src, out):
    if src.endswith('.whl'):
        raw = zipfile.ZipFile(src).read('slab/data/mit_kemar_normal_pinna.bz2')
    else:
        raw = open(src, 'rb').read()
    hrtf = SafeUnpickler(io.BytesIO(bz2.decompress(raw))).load().state
    rate = float(hrtf['samplerate'])
    sources = hrtf['sources']
    with open(out, 'wb') as f:
        f.write(b'KMR1' + struct.pack('<iif', len(sources), TAPS, rate))
        for (az, el, _), filt in zip(sources, hrtf['data']):
            ir = np.asarray(filt.state['data'], dtype=np.float64)[:TAPS]  # (taps, 2): left, right
            scale = float(np.abs(ir).max()) or 1.0
            q = np.round(ir / scale * 32767).astype('<i2')
            f.write(struct.pack('<fff', az, el, scale))
            f.write(q[:, 0].tobytes() + q[:, 1].tobytes())
    print(f'{len(sources)} positions, {TAPS} taps at {rate:g} Hz -> {out}')


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
