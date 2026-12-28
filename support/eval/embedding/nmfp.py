# SPDX-License-Identifier: AGPL-3.0-or-later
"""NMFP teacher network in PyTorch, with weights converted from the published checkpoint.

Architecture and weights: https://github.com/raraz15/neural-music-fp (GPL-3.0-or-later).
Convert once with `python nmfp.py convert CHECKPOINT_DIR CODE_DIR OUT.npz`. That step
needs TensorFlow and Essentia and also checks the port against the original code.
"""

import sys

import numpy as np
import torch
import torch.nn.functional as F

RATE = 8000
SEGMENT = 8000
CHANNELS = [128, 128, 256, 256, 512, 512, 1024, 1024]
TIME_STRIDES = [2, 2, 2, 2, 1, 2, 1, 2]


def same(x, axis, stride):
    """TensorFlow SAME padding for a kernel of three along one axis."""
    n = x.shape[axis]
    total = max((-(-n // stride) - 1) * stride + 3 - n, 0)
    pad = (total // 2, total - total // 2)
    return F.pad(x, pad if axis == 3 else (0, 0, *pad))


class Nmfp:
    def __init__(self, path, device="mps"):
        self.w = {k: torch.tensor(v, device=device) for k, v in np.load(path).items()}
        self.device = device
        if device != "cpu":  # Cosine similarity with full precision stays above 0.9995.
            self.w = {k: v.half() if k[0] in "cd" else v for k, v in self.w.items()}

    def mel(self, x, pitch=1.0):
        """Log-mel of (batch, 8000) samples, centered frames, peak-relative over 80 dB.

        With pitch p, each band reads the spectrum at p times its frequency. This
        undoes a query whose frequencies were multiplied by p.
        """
        w = self.w
        frames = w["frames"].item()
        hop, size = 256, 1024
        x = F.pad(x, (size // 2, (frames - 1) * hop + size // 2 - SEGMENT))
        spec = torch.fft.rfft(x.unfold(1, size, hop) * w["window"]).abs()
        if pitch != 1:
            at = (torch.arange(513, device=x.device) * pitch).clamp_max(511.999)
            low = at.long()
            spec = spec[..., low] + (at - low) * (spec[..., low + 1] - spec[..., low])
        mel = (spec @ w["mel"].T).clamp_min(1e-5)
        db = 20 * torch.log10(mel / mel.amax((1, 2), keepdim=True))
        return (1 + db.clamp_min(-80) / 40).transpose(1, 2)

    def network(self, mel):
        w = self.w
        x = mel[:, None].to(w["d_b2"].dtype)
        for i, ts in enumerate(TIME_STRIDES):
            for name, axis, stride in (("1x3", 3, ts), ("3x1", 2, 2)):
                s = (1, stride) if axis == 3 else (stride, 1)
                x = F.conv2d(same(x, axis, stride), w[f"c{i}_{name}_k"], w[f"c{i}_{name}_b"], s)
                x = F.elu(x)
                x = F.layer_norm(x, x.shape[1:], w[f"c{i}_{name}_g"], w[f"c{i}_{name}_o"], 1e-3)
        x = x.permute(0, 2, 3, 1).reshape(len(x), 128, 8)
        x = F.elu(torch.einsum("bqs,qsh->bqh", x, w["d_k1"]) + w["d_b1"])
        var, mean = torch.var_mean(x, 2, correction=0, keepdim=True)
        x = (x - mean) / torch.sqrt(var + 1e-3) * w["d_g"] + w["d_o"]
        x = torch.einsum("bqh,qh->bq", x, w["d_k2"]) + w["d_b2"]
        return F.normalize(x.float(), dim=1)

    @torch.no_grad()
    def embed(self, audio, hop, batch=256, pitch=1.0):
        """One embedding per hop samples from mono 8 kHz audio."""
        x = torch.as_tensor(np.asarray(audio, np.float32))
        if len(x) < SEGMENT:
            x = F.pad(x, (0, SEGMENT - len(x)))
        out = [
            self.network(self.mel(part.to(self.device), pitch))
            for part in x.unfold(0, SEGMENT, hop).split(batch)
        ]
        return torch.cat(out)


def convert(checkpoint, code, dest):
    import essentia.standard as es
    import tensorflow as tf
    import yaml

    tf.config.set_visible_devices([], "GPU")
    sys.path.insert(0, code)
    from nmfp.audio_processing import Melspec_layer
    from nmfp.model.nnfp import FingerPrinter

    prefix = tf.train.latest_checkpoint(checkpoint)
    get = lambda n: tf.train.load_variable(prefix, f"model/{n}/.ATTRIBUTES/VARIABLE_VALUE")
    out = {}
    for i in range(8):
        for name in ("1x3", "3x1"):
            base = f"front_conv/layer_with_weights-{i}/"
            out[f"c{i}_{name}_k"] = get(f"{base}conv2d_{name}/kernel").transpose(3, 2, 0, 1)
            out[f"c{i}_{name}_b"] = get(f"{base}conv2d_{name}/bias")
            out[f"c{i}_{name}_g"] = get(f"{base}BN_{name}/gamma").transpose(2, 0, 1)
            out[f"c{i}_{name}_o"] = get(f"{base}BN_{name}/beta").transpose(2, 0, 1)
    head = lambda n: np.stack([get(n.format(q)) for q in range(128)])
    fc = "div_enc/split_fc_layers/{}/layer_with_weights-"
    out |= dict(
        d_k1=head(fc + "0/kernel"),
        d_b1=head(fc + "0/bias"),
        d_g=head("div_enc/BN/{}/gamma"),
        d_o=head("div_enc/BN/{}/beta"),
        d_k2=head(fc + "2/kernel")[..., 0],
        d_b2=head(fc + "2/bias")[..., 0],
    )
    cfg = yaml.safe_load(open(f"{checkpoint}/config.yaml"))["MODEL"]["INPUT"]
    front = Melspec_layer(f_min=cfg["F_MIN"], f_max=cfg["F_MAX"], n_mels=cfg["N_MELS"])
    # Read the exact window and filter bank out of Essentia with unit inputs.
    out["window"] = np.array(front.window(np.ones(1024, np.float32)))
    out["mel"] = np.stack([front.mb(row) for row in np.eye(513, dtype=np.float32)], 1)
    rng = np.random.default_rng(1)
    t = np.arange(4 * SEGMENT) / RATE
    audio = sum(np.sin(2 * np.pi * f * t * (1 + 0.1 * t)) for f in (220, 700, 1900))
    audio = (0.2 * audio + 0.05 * rng.standard_normal(len(t))).astype(np.float32)
    batch = audio.reshape(4, SEGMENT)
    reference = front.compute_batch(batch).astype(np.float32)
    out["frames"] = np.array(reference.shape[2])
    np.savez(dest, **out)

    model = FingerPrinter()
    model(reference[..., None])
    tf.train.Checkpoint(model=model).restore(prefix).expect_partial()
    expected = model(reference[..., None]).numpy()
    port = Nmfp(dest, "cpu")
    mel = port.mel(torch.tensor(batch))
    print("parameters", sum(v.size for k, v in out.items() if k[0] in "cd"))
    print("mel max error", np.abs(mel.numpy() - reference).max(), reference.shape)
    print("embedding max error", np.abs(port.network(mel).numpy() - expected).max())
    if torch.backends.mps.is_available():
        gpu = Nmfp(dest).embed(audio, SEGMENT).cpu().numpy()
        print("gpu max error", np.abs(gpu - expected).max())


if __name__ == "__main__":
    convert(*sys.argv[2:])
