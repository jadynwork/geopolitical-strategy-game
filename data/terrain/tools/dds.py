"""Minimal DDS writer/reader (DX10 header) with numpy BC1 / BC4 encoders.

The game decodes these with its own loader (src/terrain); BC1/BC4 blocks go
straight to the GPU. Encoders here are simple principal-axis fits: good
enough for satellite colour and height, and fully reproducible.
"""

from __future__ import annotations

import struct
from pathlib import Path

import numpy as np

DXGI_R8G8B8A8_UNORM = 28
DXGI_R16_UNORM = 56
DXGI_BC1_UNORM = 71
DXGI_BC4_UNORM = 80
DXGI_BC5_UNORM = 83

_BLOCK_BYTES = {DXGI_BC1_UNORM: 8, DXGI_BC4_UNORM: 8, DXGI_BC5_UNORM: 16}


def _header(width: int, height: int, mips: int, dxgi: int) -> bytes:
    DDSD_CAPS, DDSD_HEIGHT, DDSD_WIDTH, DDSD_PIXELFORMAT, DDSD_MIPMAPCOUNT, DDSD_LINEARSIZE = (
        0x1, 0x2, 0x4, 0x1000, 0x20000, 0x80000)
    flags = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH | DDSD_PIXELFORMAT | DDSD_LINEARSIZE
    if mips > 1:
        flags |= DDSD_MIPMAPCOUNT
    caps = 0x1000 | (0x400008 if mips > 1 else 0)
    if dxgi in _BLOCK_BYTES:
        pitch = max(1, (width + 3) // 4) * max(1, (height + 3) // 4) * _BLOCK_BYTES[dxgi]
    elif dxgi == DXGI_R16_UNORM:
        pitch = width * height * 2
    else:
        pitch = width * height * 4
    pf = struct.pack("<II4sIIIII", 32, 0x4, b"DX10", 0, 0, 0, 0, 0)
    hdr = struct.pack("<IIIIIII", 124, flags, height, width, pitch, 0, mips)
    hdr += b"\0" * 44 + pf + struct.pack("<IIIII", caps, 0, 0, 0, 0)
    dx10 = struct.pack("<IIIII", dxgi, 3, 0, 1, 0)  # TEXTURE2D, arraySize 1
    return b"DDS " + hdr + dx10


def _mip_chain(img: np.ndarray, levels: int | None):
    out = [img]
    while (levels is None or len(out) < levels) and min(out[-1].shape[:2]) > 4:
        a = out[-1].astype(np.float32)
        h, w = a.shape[:2]
        a = a[: h // 2 * 2, : w // 2 * 2]
        a = (a[0::2, 0::2] + a[1::2, 0::2] + a[0::2, 1::2] + a[1::2, 1::2]) * 0.25
        out.append(np.clip(np.round(a), 0, 255 if img.dtype == np.uint8 else 65535).astype(img.dtype))
    return out


def _blocks(img: np.ndarray) -> np.ndarray:
    h, w = img.shape[:2]
    c = img.shape[2] if img.ndim == 3 else 1
    a = img.reshape(h // 4, 4, w // 4, 4, c).transpose(0, 2, 1, 3, 4)
    return a.reshape(-1, 16, c)


def _to565(c: np.ndarray) -> np.ndarray:
    r = np.clip(np.round(c[:, 0] * 31 / 255), 0, 31).astype(np.uint32)
    g = np.clip(np.round(c[:, 1] * 63 / 255), 0, 63).astype(np.uint32)
    b = np.clip(np.round(c[:, 2] * 31 / 255), 0, 31).astype(np.uint32)
    return (r << 11) | (g << 5) | b


def _from565(v: np.ndarray) -> np.ndarray:
    r = (v >> 11) & 31
    g = (v >> 5) & 63
    b = v & 31
    return np.stack([r * 255 / 31, g * 255 / 63, b * 255 / 31], -1).astype(np.float32)


def encode_bc1(img: np.ndarray) -> bytes:
    """img: HxWx3 uint8, H and W multiples of 4."""
    out = []
    blocks_all = _blocks(img[..., :3])
    step = 1 << 18
    for s in range(0, len(blocks_all), step):
        px = blocks_all[s:s + step].astype(np.float32)
        mean = px.mean(1, keepdims=True)
        d = px - mean
        cov = np.einsum("nki,nkj->nij", d, d)
        axis = np.ones((len(px), 3), np.float32)
        for _ in range(6):
            axis = np.einsum("nij,nj->ni", cov, axis)
            axis /= np.maximum(np.linalg.norm(axis, axis=1, keepdims=True), 1e-6)
        proj = np.einsum("nki,ni->nk", d, axis)
        lo = proj.min(1)
        hi = proj.max(1)
        inset = (hi - lo) / 32.0
        c0 = mean[:, 0] + axis * (hi - inset)[:, None]
        c1 = mean[:, 0] + axis * (lo + inset)[:, None]
        q0 = _to565(c0)
        q1 = _to565(c1)
        swap = q0 < q1
        q0, q1 = np.where(swap, q1, q0), np.where(swap, q0, q1)
        e0 = _from565(q0)
        e1 = _from565(q1)
        pal = np.stack([e0, e1, (2 * e0 + e1) / 3, (e0 + 2 * e1) / 3], 1)
        dist = ((px[:, :, None, :] - pal[:, None, :, :]) ** 2).sum(-1)
        idx = dist.argmin(-1).astype(np.uint32)
        idx = np.where((q0 == q1)[:, None], 0, idx)
        bits = (idx << (2 * np.arange(16, dtype=np.uint32))[None, :]).sum(1, dtype=np.uint64).astype(np.uint32)
        rec = np.zeros(len(px), dtype=[("c0", "<u2"), ("c1", "<u2"), ("i", "<u4")])
        rec["c0"] = q0
        rec["c1"] = q1
        rec["i"] = bits
        out.append(rec.tobytes())
    return b"".join(out)


def encode_bc4(img: np.ndarray) -> bytes:
    """img: HxW uint8."""
    out = []
    blocks_all = _blocks(img[..., None] if img.ndim == 2 else img)[:, :, 0]
    step = 1 << 19
    for s in range(0, len(blocks_all), step):
        px = blocks_all[s:s + step].astype(np.float32)
        hi = px.max(1)
        lo = px.min(1)
        # 8-value mode needs e0 > e1; equal endpoints decode to e0 everywhere.
        e0 = hi.astype(np.uint32)
        e1 = lo.astype(np.uint32)
        t = np.arange(8, dtype=np.float32)
        w0 = np.array([7, 0, 6, 5, 4, 3, 2, 1], np.float32) / 7.0
        pal = e0[:, None] * w0[None, :] + e1[:, None] * (1 - w0[None, :])
        idx = np.abs(px[:, :, None] - pal[:, None, :]).argmin(-1).astype(np.uint64)
        idx = np.where((e0 == e1)[:, None], 0, idx)
        del t
        bits = (idx << (3 * np.arange(16, dtype=np.uint64))[None, :]).sum(1, dtype=np.uint64)
        rec = np.zeros((len(px), 8), np.uint8)
        rec[:, 0] = e0
        rec[:, 1] = e1
        for k in range(6):
            rec[:, 2 + k] = ((bits >> np.uint64(8 * k)) & np.uint64(255)).astype(np.uint8)
        out.append(rec.tobytes())
    return b"".join(out)


def write_bc1(path: Path, img: np.ndarray, mips: bool = True) -> None:
    chain = _mip_chain(img, None if mips else 1)
    data = b"".join(encode_bc1(m) for m in chain)
    Path(path).write_bytes(_header(img.shape[1], img.shape[0], len(chain), DXGI_BC1_UNORM) + data)


def write_bc4(path: Path, img: np.ndarray, mips: bool = True) -> None:
    chain = _mip_chain(img, None if mips else 1)
    data = b"".join(encode_bc4(m) for m in chain)
    Path(path).write_bytes(_header(img.shape[1], img.shape[0], len(chain), DXGI_BC4_UNORM) + data)


def write_r16(path: Path, img: np.ndarray) -> None:
    Path(path).write_bytes(_header(img.shape[1], img.shape[0], 1, DXGI_R16_UNORM) + img.astype("<u2").tobytes())


def write_rgba8(path: Path, img: np.ndarray) -> None:
    Path(path).write_bytes(_header(img.shape[1], img.shape[0], 1, DXGI_R8G8B8A8_UNORM) + img.astype(np.uint8).tobytes())


def decode_bc1(data: bytes, width: int, height: int) -> np.ndarray:
    rec = np.frombuffer(data, dtype=[("c0", "<u2"), ("c1", "<u2"), ("i", "<u4")], count=(width // 4) * (height // 4))
    q0 = rec["c0"].astype(np.uint32)
    q1 = rec["c1"].astype(np.uint32)
    e0 = _from565(q0)
    e1 = _from565(q1)
    four = (q0 > q1)[:, None]
    p2 = np.where(four, (2 * e0 + e1) / 3, (e0 + e1) / 2)
    p3 = np.where(four, (e0 + 2 * e1) / 3, 0)
    pal = np.stack([e0, e1, p2, p3], 1)
    idx = (rec["i"][:, None] >> (2 * np.arange(16, dtype=np.uint32))[None, :]) & 3
    px = np.take_along_axis(pal, idx[:, :, None].astype(np.int64), 1)
    px = px.reshape(height // 4, width // 4, 4, 4, 3).transpose(0, 2, 1, 3, 4).reshape(height, width, 3)
    return np.clip(np.round(px), 0, 255).astype(np.uint8)


def encode_bc5(r: np.ndarray, g: np.ndarray) -> bytes:
    """Two BC4 channels per 16-byte block (red block first)."""
    a = np.frombuffer(encode_bc4(r), np.uint8).reshape(-1, 8)
    b = np.frombuffer(encode_bc4(g), np.uint8).reshape(-1, 8)
    return np.concatenate([a, b], 1).tobytes()


def write_bc5(path: Path, r: np.ndarray, g: np.ndarray, mips: bool = True) -> None:
    cr = _mip_chain(r, None if mips else 1)
    cg = _mip_chain(g, None if mips else 1)
    data = b"".join(encode_bc5(x, y) for x, y in zip(cr, cg))
    Path(path).write_bytes(_header(r.shape[1], r.shape[0], len(cr), DXGI_BC5_UNORM) + data)
