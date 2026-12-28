#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Train the small Sven network to reproduce the codes of the large NMFP network.

Input is cached 8 kHz audio (one 16-bit file per track) and NMFP codes from
prepare_codes.py. The student sees damaged audio with a changed pitch, tempo and start,
and must return the rotated NMFP code of the clean audio. Tracks in the exclusion file
and every --reserve-th track never take part.
"""

import argparse
import json
import math
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
import torch
import torch.nn.functional as F

import sven_net as sn

PRE, SPAN = 8000, 21000  # Samples before the code for echoes, and in total.
PITCH_ERROR = 0.010  # A search leaves at most 0.4%, the rest makes the codes more tolerant.
PHONE = 0.5  # Part of the damaged audio that sounds like a phone recording.
SNR = (-14, 13)  # Lowest level of the music above the noise of a phone recording, and the range, in dB.
DELAY = (sn.LENGTH - 8000) // 2  # Centers the student's window on that of NMFP.


class Tracks:
    def __init__(self, audio, folders, skip, reserve, held):
        self.files, self.codes = [], []
        for folder in folders:
            for line in (folder / "shards.jsonl").read_text().splitlines():
                s = json.loads(line)
                if not s["tracks"]:
                    continue
                codes, at = None, 0
                for t in s["tracks"]:
                    n, here = t["codes"], at
                    at += n
                    path = audio / f"{t['id']}.s16"
                    reserved = int(t["id"][1:]) % reserve == 0
                    if reserved != held or t["id"] in skip or n < 60 or not path.exists():
                        continue
                    if codes is None:
                        codes = np.load(folder / f"shard{s['at']:06}.npz")["codes"]
                    self.files.append(path)
                    self.codes.append(codes[here : here + n].copy())

    def sample(self, rng, tracks, each):
        """Audio around and NMFP codes at random half-second positions."""
        def one(seed):
            r = np.random.default_rng(seed)
            i = r.integers(len(self.files))
            x = np.memmap(self.files[i], np.int16, "r")
            top = min(len(self.codes[i]), (len(x) - SPAN) // 4000) - 1
            if top < 8:
                return one(seed + 1)
            k = r.integers(4, top, each)
            start = 4000 * k - DELAY - PRE
            return np.stack([x[s : s + SPAN] for s in start]), self.codes[i][k]

        parts = list(self.pool.map(one, rng.integers(1 << 60, size=tracks)))
        return np.concatenate([p[0] for p in parts]), np.concatenate([p[1] for p in parts])

    pool = ThreadPoolExecutor(6)


class Damage:
    """Random recording conditions, computed on the GPU for a whole batch."""

    def __init__(self, folder, split, device):
        import soundfile
        from scipy.signal import resample_poly

        def load(kind, seconds):
            out = []
            for path in sorted((folder / kind / split).rglob("*.wav")):
                x, rate = soundfile.read(path, dtype="float32", always_2d=True)
                x = x.mean(1)
                out.append(x if rate == 8000 else resample_poly(x, 8000, rate).astype(np.float32))
            if seconds:
                n = int(seconds * 8000)
                out = [np.pad(x[max(np.abs(x).argmax() - 8, 0) :][:n], (0, max(0, n - len(x[max(np.abs(x).argmax() - 8, 0) :][:n])))) for x in out]
                out = np.stack([x / (np.sqrt((x**2).sum()) + 1e-9) for x in out])
            else:
                out = np.concatenate(out)
            return torch.tensor(out, device=device)

        self.rooms, self.mics, self.noise = load("room_ir", 1.0), load("microphone_ir", 0.25), load("bg_noise", None)
        self.device = device
        self.hertz = torch.fft.rfftfreq(32768, 1 / 8000, device=device)
        self.octave = torch.log2(self.hertz.clamp_min(20) / 1000)
        print("rooms", len(self.rooms), "microphones", len(self.mics), "noise", round(len(self.noise) / 8000 / 60), "minutes", flush=True)

    def speaker(self, b):
        """Gain of small loudspeakers: no bass and an uneven response."""
        d = self.device
        cut = 2 ** (torch.rand(b, 1, device=d) * 2.6 - 2.8)  # From 144 to 870 Hz.
        order = torch.rand(b, 1, device=d) * 4 + 2
        gain = 1 / torch.sqrt(1 + (cut * 1000 / self.hertz.clamp_min(1)) ** (2 * order))
        wave = torch.cos(math.pi * self.octave * torch.arange(1, 6, device=d)[:, None] / 2.5 + 0.7)
        return gain * 10 ** (((torch.randn(b, 5, device=d) * 3) @ wave) / 20)

    def rumble(self, b):
        """Noise that gets up to 15 dB stronger with every octave down."""
        d = self.device
        slope = torch.rand(b, 1, device=d) * 15
        spectrum = torch.randn(b, len(self.hertz), 2, device=d)
        return torch.fft.irfft(torch.view_as_complex(spectrum) * 10 ** (-slope * self.octave / 20) * (self.hertz > 30))[:, :SPAN]

    def loudness(self, x):
        """Level above 300 Hz, so rumble can be stronger than the bass of the music."""
        X = torch.fft.rfft(x, 32768) * (self.hertz > 300)
        return X.abs().square().mean(1, keepdim=True).sqrt() + 1e-6

    def phone(self, x):
        """A phone that records a loudspeaker. Steady noise covers many bands, mostly low ones.

        The ranges follow measurements of SD-RR recordings: how much band levels still vary,
        how well they follow the original and how strong each band is.
        """
        b, d = len(x), self.device
        size = 32768
        room = torch.fft.rfft(self.rooms[torch.randint(len(self.rooms), (b,), device=d)], size)
        mic = torch.fft.rfft(self.mics[torch.randint(len(self.mics), (b,), device=d)], size)
        near = torch.rand(b, 1, device=d) < 0.3
        X = torch.fft.rfft(x, size) * self.speaker(b)
        x = torch.fft.irfft(torch.where(near, X, X * room) * mic, size)[:, :SPAN]
        slope = 4 + 12 * torch.rand(b, 1, device=d)
        wave = torch.cos(math.pi * self.octave * torch.arange(1, 9, device=d)[:, None] / 2.5 + 0.7)
        color = 10 ** ((-slope * self.octave + (torch.randn(b, 8, device=d) * 2) @ wave) / 20)
        spectrum = torch.view_as_complex(torch.randn(b, len(self.hertz), 2, device=d))
        noise = torch.fft.irfft(spectrum * color * (self.hertz > 30), size)[:, :SPAN]
        snr = torch.rand(b, 1, device=d) * SNR[1] + SNR[0]
        return x / self.loudness(x) + noise / self.loudness(noise) * 10 ** (-snr / 20)

    def audio(self, x):
        by_phone = torch.rand(len(x), 1, device=self.device) < PHONE
        usual, phone = self.usual(x), self.phone(x)
        rms = lambda y: y.square().mean(1, keepdim=True).sqrt() + 1e-6
        return torch.where(by_phone, phone / rms(phone), usual / rms(usual))

    def usual(self, x):
        b, d = len(x), self.device
        size = 32768
        pick = lambda p: (torch.rand(b, 1, device=d) < p)
        X = torch.fft.rfft(x, size)
        playback = pick(0.5)
        X = torch.where(playback, X * self.speaker(b), X)
        room = torch.fft.rfft(self.rooms[torch.randint(len(self.rooms), (b,), device=d)], size)
        x = torch.fft.irfft(torch.where(pick(0.6), X * room, X), size)[:, :SPAN]
        at = torch.randint(len(self.noise) - SPAN, (b, 1), device=d) + torch.arange(SPAN, device=d)
        noise = self.noise[at]
        noise = torch.where(pick(0.3), self.rumble(b), noise)
        rms = lambda y: y.square().mean(1, keepdim=True).sqrt() + 1e-6
        snr = torch.rand(b, 1, device=d) * 25 - 5
        by_ear = pick(0.5)
        x = x / torch.where(by_ear, self.loudness(x), rms(x))
        noise = noise / torch.where(by_ear, self.loudness(noise), rms(noise))
        x = torch.where(pick(0.75), x + noise * 10 ** (-snr / 20), x)
        mic = torch.fft.rfft(self.mics[torch.randint(len(self.mics), (b,), device=d)], size)
        X = torch.fft.rfft(x, size)
        x = torch.fft.irfft(torch.where(pick(0.5), X * mic, X), size)[:, :SPAN]
        drive = 10 ** (torch.rand(b, 1, device=d) * 1.2 - 0.6)
        return torch.where(pick(0.25), torch.tanh(x / rms(x) * drive), x)

    def bands(self, db):
        b, frames, bands = db.shape
        d = self.device
        pick = lambda p: (torch.rand(b, 1, 1, device=d) < p)
        f = torch.arange(bands, device=d) / bands
        # A smooth random tone control, then steep cuts at both ends.
        wave = torch.cos(math.pi * f * torch.arange(1, 7, device=d)[:, None])
        db = db + pick(0.7) * ((torch.randn(b, 6, device=d) * 4) @ wave)[:, None]
        low = torch.rand(b, 1, 1, device=d) * 0.45
        high = 1 - torch.rand(b, 1, 1, device=d) * 0.45
        db = db - pick(0.3) * (low - f).clamp_min(0) * 200 - pick(0.3) * (f - high).clamp_min(0) * 200
        # Codecs drop quiet parts of a frame.
        floor = db.amax(2, keepdim=True) - 20 - 25 * torch.rand(b, 1, 1, device=d)
        db = torch.where(pick(0.2) & (db < floor), db - 40, db)
        t = torch.arange(frames, device=d)[None, :, None]
        g = torch.arange(bands, device=d)[None, None]
        t0, g0 = torch.rand(b, 1, 1, device=d) * frames, torch.rand(b, 1, 1, device=d) * bands
        hole = ((t - t0).abs() < frames * 0.12) | ((g - g0).abs() < bands * 0.08)
        return torch.where(pick(0.25) & hole, db.amin((1, 2), keepdim=True), db)


class Input:
    def __init__(self, device):
        self.bank, self.window = sn.filters().to(device), torch.hann_window(sn.FFT, device=device)
        self.device = device

    def __call__(self, x, tempo=None, pitch=None, late=None):
        """Band levels of the window after PRE samples, optionally sped up, tuned and moved."""
        b, d = len(x), self.device
        one = torch.ones(b, device=d)
        tempo, late = one if tempo is None else tempo, 0 * one if late is None else late
        center = PRE + sn.LENGTH / 2 + late
        hop = sn.HOP * tempo
        start = center[:, None] + (torch.arange(sn.FRAMES, device=d) - (sn.FRAMES - 1) / 2) * hop[:, None] - sn.FFT / 2
        at = start.round().long().clamp(0, SPAN - sn.FFT)[..., None] + torch.arange(sn.FFT, device=d)
        spec = torch.fft.rfft(x.gather(1, at.flatten(1)).view(b, sn.FRAMES, sn.FFT) * self.window)
        power = spec.real**2 + spec.imag**2
        if pitch is not None:
            f = torch.arange(sn.FFT // 2 + 1, device=d) * pitch[:, None]
            f = f.clamp_max(sn.FFT / 2 - 1e-3)
            lo = f.long()
            g = lambda i: power.gather(2, i[:, None].expand(-1, sn.FRAMES, -1))
            power = g(lo) + (f - lo)[:, None] * (g(lo + 1) - g(lo))
        return sn.bands_db(power, self.bank)


def spread(n, limit, device):
    return torch.exp((torch.rand(n, device=device) * 2 - 1) * limit)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("audio", type=Path)
    p.add_argument("degradation", type=Path)
    p.add_argument("rotation", type=Path, help="spreads information over all dimensions, made when absent")
    p.add_argument("out", type=Path)
    p.add_argument("folders", type=Path, nargs="+")
    p.add_argument("--exclude", type=Path)
    p.add_argument("--reserve", type=int, default=12)
    p.add_argument("--steps", type=int, default=36000)
    p.add_argument("--tracks", type=int, default=96)
    p.add_argument("--each", type=int, default=8)
    p.add_argument("--rate", type=float, default=2e-3)
    p.add_argument("--device", default="cuda")
    p.add_argument("--resume", action="store_true")
    p.add_argument("--start", type=Path, help="continue from this network and stay close to its codes")
    a = p.parse_args()
    d = a.device
    torch.backends.cudnn.benchmark = True
    skip = set(json.loads(a.exclude.read_text())) if a.exclude else set()
    train = Tracks(a.audio, a.folders, skip, a.reserve, False)
    held = Tracks(a.audio, a.folders, skip, a.reserve, True)
    print("training tracks", len(train.files), "validation tracks", len(held.files), flush=True)
    if not a.rotation.exists():
        torch.manual_seed(1)
        torch.linalg.qr(torch.randn(128, 128))[0].numpy().astype(np.float32).tofile(a.rotation)
    rotation = torch.tensor(np.fromfile(a.rotation, np.float32).reshape(128, 128), device=d)
    damage, front = Damage(a.degradation, "train", d), Input(d)
    net = sn.SvenNet().to(d)
    mean = sn.SvenNet().to(d)
    decay = [q for q in net.parameters() if q.ndim > 1]
    rest = [q for q in net.parameters() if q.ndim <= 1]
    opt = torch.optim.AdamW([dict(params=decay, weight_decay=0.02), dict(params=rest, weight_decay=0)], lr=a.rate)
    step = 0
    if a.resume and a.out.exists():
        s = torch.load(a.out, map_location=d)
        net.load_state_dict(s["raw"]), mean.load_state_dict(s["net"]), opt.load_state_dict(s["opt"])
        step = s["step"]
    else:
        if a.start:
            net.load_state_dict(torch.load(a.start, map_location=d)["net"])
        mean.load_state_dict(net.state_dict())
    old = sn.Encoder(a.start, d).net if a.start else None
    rng = np.random.default_rng(step)

    def batch(source, r):
        x, t = source.sample(r, a.tracks, a.each)
        x = torch.tensor(x, device=d).float() / 32768
        return x, F.normalize(torch.tensor(t.astype(np.float32), device=d) @ rotation, dim=1)

    def distort(x):
        n = len(x)
        db = front(damage.audio(x), spread(n, 0.125, d), spread(n, PITCH_ERROR, d), (torch.rand(n, device=d) * 2 - 1) * 600)
        return sn.view(damage.bands(db))

    @torch.no_grad()
    def validate():
        mean.eval()
        torch.manual_seed(5)
        r = np.random.default_rng(5)
        refs, seen, target = [], [], []
        for _ in range(16):
            x, t = batch(held, r)
            refs.append(mean(sn.view(front(x)))), seen.append(mean(distort(x)))
            target.append(old(sn.view(front(x))) if old else t)
        refs, seen, target = map(torch.cat, (refs, seen, target))
        own = torch.arange(len(refs), device=d)
        hit = lambda q, k: ((q @ k.T).argmax(1) == own).float().mean().item()
        torch.manual_seed(int(time.time()))
        return dict(clean=(refs * target).sum(1).mean().item(), damaged=(seen * target).sum(1).mean().item(),
                    own=(seen * refs).sum(1).mean().item(), found=hit(seen, refs), codes=len(refs))

    ahead = ThreadPoolExecutor(2)
    queue = [ahead.submit(train.sample, np.random.default_rng([step, i]), a.tracks, a.each) for i in range(3)]
    began, first, sums = time.time(), step, torch.zeros(3, device=d)
    while step < a.steps:
        x, t = queue.pop(0).result()
        queue.append(ahead.submit(train.sample, np.random.default_rng([step, 7]), a.tracks, a.each))
        x = torch.tensor(x, device=d).float() / 32768
        t = F.normalize(torch.tensor(t.astype(np.float32), device=d) @ rotation, dim=1)
        lr = a.rate * min(1, (step + 1) / 1000) * (0.5 + 0.5 * math.cos(math.pi * step / a.steps)) + 1e-6
        for g in opt.param_groups:
            g["lr"] = lr
        net.train()
        with torch.no_grad():
            both = torch.cat([sn.view(front(x)), distort(x)])
            t = old(both[: len(t)]) if old else t
        z = net(both)
        clean, seen = z.chunk(2)
        same = torch.arange(len(t), device=d)
        far, near = 1 - (seen * t).sum(1).mean(), 1 - (clean * t).sum(1).mean()
        # Tell the right code from all others, against both the target and the student's own clean codes.
        rank = (F.cross_entropy(seen @ t.T / 0.06, same) + F.cross_entropy(seen @ clean.T / 0.06, same)) / 2
        loss = far + near + 0.25 * rank
        opt.zero_grad(set_to_none=True)
        loss.backward()
        torch.nn.utils.clip_grad_norm_(net.parameters(), 2.0)
        opt.step()
        step += 1
        with torch.no_grad():
            keep = min(0.999, step / (step + 20))
            for m, n in zip(mean.state_dict().values(), net.state_dict().values()):
                m.lerp_(n, 1 - keep) if m.dtype.is_floating_point else m.copy_(n)
            sums += torch.stack([near, far, rank]).detach()
        if step % 200 == 0:
            s = (sums / 200).tolist()
            sums.zero_()
            print(f"{step} clean {1 - s[0]:.4f} damaged {1 - s[1]:.4f} rank {s[2]:.3f} lr {lr:.1e} "
                  f"{(step - first) * len(t) / (time.time() - began):.0f} segments/s", flush=True)
        if step % 1000 == 0 and len(list(a.audio.iterdir())) > 1.02 * (len(train.files) + len(held.files) + len(skip)):
            # The audio cache may still be growing.
            train = Tracks(a.audio, a.folders, skip, a.reserve, False)
            print("training tracks", len(train.files), flush=True)
        if step % 2000 == 0 or step == a.steps:
            print("validation", step, {k: round(v, 4) for k, v in validate().items()}, flush=True)
            torch.save(dict(net=mean.state_dict(), raw=net.state_dict(), opt=opt.state_dict(), step=step,
                            stem=32, blocks=sn.BLOCKS), a.out)


if __name__ == "__main__":
    main()
