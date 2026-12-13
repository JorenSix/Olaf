"""Check the frozen v3.4.0 ordered FFT hash and anchor stream."""
import hashlib, json, os, random, struct, subprocess, sys, tempfile
from pathlib import Path

binary = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as home:
    root = Path(home)
    (root/'.olaf').mkdir()
    audio = root/'noise.wav'
    rng = random.Random(42)
    import wave
    with wave.open(str(audio),'wb') as wav:
        wav.setparams((1,2,16000,0,'NONE',''))
        wav.writeframes(rng.randbytes(320006))
    for n in (2,3):
        (root/'.olaf/olaf_config.json').write_text(json.dumps(dict(number_of_eps_per_fp=n)))
        subprocess.run([binary,'cache',audio],env=dict(os.environ, HOME=home),check=True)
        cache = next(root.rglob('*.tdb'))
        rows = [','.join(line.split(',')[:2]) for line in cache.read_text().splitlines()[1:]]
        assert rows
        digest = hashlib.sha256('\n'.join(rows).encode()).hexdigest()
        print(n,len(rows),digest)
        cache.unlink()
        assert digest == {
            2: '4fd16d4926e1649bf22034804bb4413728010e0c3df3563a5dba23b7ff25f8af',
            3: '5dade9ab1beb1c7295f59ab71d8822bc82737879e5305ab8e72cc023b741fa61',
        }[n]
