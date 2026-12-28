# SPDX-License-Identifier: AGPL-3.0-or-later
"""The small Sven network and its input, in PyTorch. src/olaf_sven_network.c runs the same steps."""

import math

import torch
import torch.nn as nn
import torch.nn.functional as F

RATE = 8000
FFT = 1024
HOP = 250  # 32 frames per second, so query steps of 125 ms share their frames.
FRAMES = 32
LENGTH = (FRAMES - 1) * HOP + FFT  # Samples behind one code, about 1.1 seconds.
PER_OCTAVE = 96  # Moving one band is a pitch change of 0.75%.
SKIP = 4  # The network sees every fourth band, so 24 per octave.
LOWEST = 125.0
ROWS = 112  # Bands the network sees.
SHIFTS = 16  # Pitch variants on both sides, up to 12%.
BANDS = SKIP * ROWS + 2 * SHIFTS


def filters():
    """Triangles that reach zero at the next band the network sees, or one FFT bin away."""
    bins = torch.arange(FFT // 2 + 1, dtype=torch.float64) * RATE / FFT
    w = torch.zeros(BANDS, FFT // 2 + 1, dtype=torch.float64)
    for b in range(BANDS):
        center = LOWEST * 2 ** (b / PER_OCTAVE)
        half = max(center * (2 ** (SKIP / PER_OCTAVE) - 1), RATE / FFT)
        w[b] = (1 - (bins - center).abs() / half).clamp_min(0)
        w[b] /= w[b].sum()
    return w.float()


def bands_db(power, bank):
    """Band levels in dB from (..., bins) power."""
    return 10 * torch.log10(power @ bank.T + 1e-10)


def view(db, shift=0):
    """Network input from (batch, frames, bands) levels for one pitch variant."""
    x = db[:, :, SHIFTS + shift :: SKIP][:, :, :ROWS]
    x = x - x.amax((1, 2), keepdim=True)
    return (1 + x.clamp_min(-80) / 40).transpose(1, 2)[:, None]


class Separable(nn.Module):
    """Depthwise 3x3 and pointwise convolution. Adds its input when the shape is unchanged."""

    def __init__(self, inside, out, stride=1):
        super().__init__()
        self.depth = nn.Conv2d(inside, inside, 3, stride, 1, groups=inside, bias=False)
        self.norm1 = nn.BatchNorm2d(inside)
        self.point = nn.Conv2d(inside, out, 1, bias=False)
        self.norm2 = nn.BatchNorm2d(out)
        self.skip = stride == 1 and inside == out

    def forward(self, x):
        y = F.relu(self.norm1(self.depth(x)))
        y = self.norm2(self.point(y))
        return F.relu(y + x if self.skip else y)


#: Output channels and stride of each separable block, after a 3x3 stem with 32 channels.
BLOCKS = [(64, 2), (64, 1), (64, 1), (128, 2), (128, 1), (128, 1), (128, 1),
          (256, 2), (256, 1), (256, 1), (256, 1), (384, 2), (384, 1)]


class SvenNet(nn.Module):
    def __init__(self, stem=32, blocks=BLOCKS):
        super().__init__()
        self.stem = nn.Conv2d(1, stem, 3, (2, 1), 1, bias=False)
        self.norm = nn.BatchNorm2d(stem)
        layers, rows, cols, c = [], (ROWS + 1) // 2, FRAMES, stem
        for out, stride in blocks:
            layers.append(Separable(c, out, stride))
            rows, cols, c = -(-rows // stride), -(-cols // stride), out
        self.blocks = nn.Sequential(*layers)
        self.head = nn.Linear(c * rows * cols, 128)
        self.shape = (c, rows, cols)

    def forward(self, x):
        x = F.relu(self.norm(self.stem(x)))
        return F.normalize(self.head(self.blocks(x).flatten(1)), dim=1)


def cost(net):
    """Parameters and multiply-adds per code."""
    ops, rows, cols = 0, (ROWS + 1) // 2, FRAMES
    ops += rows * cols * 9 * net.stem.out_channels
    for b in net.blocks:
        s = b.depth.stride[0]
        rows, cols = -(-rows // s), -(-cols // s)
        ops += rows * cols * b.point.in_channels * (9 + b.point.out_channels)
    ops += net.head.weight.numel()
    return sum(p.numel() for p in net.parameters()), ops


class Encoder:
    """Codes at regular steps from 8 kHz audio, for evaluation."""

    def __init__(self, path, device):
        state = torch.load(path, map_location=device)
        self.net = SvenNet(state["stem"], state["blocks"]).to(device).eval()
        self.net.load_state_dict(state["net"])
        self.bank = filters().to(device)
        self.window = torch.hann_window(FFT, device=device)
        self.device = device

    @torch.no_grad()
    def levels(self, audio):
        x = torch.as_tensor(audio, dtype=torch.float32, device=self.device)
        if len(x) < LENGTH:
            x = F.pad(x, (0, LENGTH - len(x)))
        spec = torch.fft.rfft(x.unfold(0, FFT, HOP) * self.window)
        return bands_db(spec.real**2 + spec.imag**2, self.bank)

    @torch.no_grad()
    def embed(self, audio, step=16, shifts=(0,), batch=1024):
        """(pitch variants, codes, 128). A step of 16 frames is half a second."""
        db = self.levels(audio).unfold(0, FRAMES, step).transpose(1, 2)
        return torch.stack([torch.cat([self.net(view(p, s)) for p in db.split(batch)]) for s in shifts])


if __name__ == "__main__":
    net = SvenNet()
    print("parameters %d, multiply-adds %.1f million, last layer %s" % (cost(net)[0], cost(net)[1] / 1e6, net.shape))
    assert net(torch.zeros(2, 1, ROWS, FRAMES)).shape == (2, 128)
    print("widest filter", int((filters() > 0).sum(1).max()), "bins, top band", round(LOWEST * 2 ** ((BANDS - 1) / PER_OCTAVE)))
