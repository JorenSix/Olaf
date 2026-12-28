#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Write a trained Sven network and its cell centers as the model file read by src/olaf_sven.c."""

import hashlib
import sys

import numpy as np
import torch

import sven_net as sn


def fold(conv, norm):
    """Merge batch normalization into the convolution before it."""
    scale = norm.weight / torch.sqrt(norm.running_var + norm.eps)
    w = conv.weight * scale[:, None, None, None]
    return [w.flatten(), norm.bias - norm.running_mean * scale]


def weights(net):
    out = fold(net.stem, net.norm)
    for b in net.blocks:
        out += fold(b.depth, b.norm1) + fold(b.point, b.norm2)
    out += [net.head.weight.flatten(), net.head.bias]
    return torch.cat([p.detach().flatten() for p in out]).cpu().numpy().astype("<f4")


def write(net, centers, path):
    data = weights(net).tobytes() + centers.astype(np.int8).tobytes()
    header = b"SVEN-MODEL-0001\n" + hashlib.sha256(data).hexdigest().encode()
    with open(path, "wb") as f:
        f.write(header + data)
    return len(header + data)


if __name__ == "__main__":
    state = torch.load(sys.argv[1], map_location="cpu")
    net = sn.SvenNet(state["stem"], state["blocks"]).eval()
    net.load_state_dict(state["net"])
    centers = np.fromfile(sys.argv[2], np.int8)
    assert len(centers) == 65536 * 128
    print(write(net, centers, sys.argv[3]), "bytes")
