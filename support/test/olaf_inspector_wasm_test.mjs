// Runs the browser inspector's WASI reactor with generated, mono 16 kHz PCM.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";

const module = await WebAssembly.compile(readFileSync(process.argv[2]));
const sampleRate = 16000;
let wasm, capture, match;

const wasi = {
  environ_sizes_get(count, size) {
    const view = new DataView(wasm.memory.buffer);
    view.setUint32(count, 0, true);
    view.setUint32(size, 0, true);
    return 0;
  },
  environ_get: () => 0,
  fd_close: () => 0,
  fd_seek: () => 0,
  fd_write(_fd, vectors, count, written) {
    const view = new DataView(wasm.memory.buffer);
    let bytes = 0;
    for (let i = 0; i < count; ++i) bytes += view.getUint32(vectors + i * 8 + 4, true);
    view.setUint32(written, bytes, true);
    return 0;
  },
  proc_exit(code) {
    assert.fail(`WASM exited with ${code}`);
  },
};

const env = {
  olaf_inspect_axis(hz, bins, rate, hop, exponent) {
    assert.equal(rate, sampleRate);
    assert.equal(hop, 128);
    assert.equal(exponent, 10);
    const centers = new Float64Array(wasm.memory.buffer, hz, bins);
    assert.ok(centers.every((center, bin) => bin === 0 || center > centers[bin - 1]));
    capture.bins = bins;
  },
  olaf_inspect_frame(frame, values, bins) {
    assert.equal(bins, capture.bins);
    assert.equal(frame, capture.frames++);
    capture.spectra[frame % 64] = new Float32Array(wasm.memory.buffer, values, bins).slice();
  },
  olaf_inspect_peak(frame, bin, power) {
    const column = capture.spectra[(frame + capture.correction) % 64];
    assert.equal(column[bin], power);
    capture.peaks.add(`${frame}:${bin}`);
  },
  olaf_inspect_fingerprint(lo, hi, t1, f1, t2, f2, t3, f3) {
    for (const [frame, bin] of [[t1, f1], [t2, f2]]) {
      assert.ok(capture.peaks.has(`${frame}:${bin}`));
    }
    if (capture.pair) {
      assert.equal(t3, -1);
      assert.equal(f3, -1);
    } else {
      assert.ok(capture.peaks.has(`${t3}:${f3}`));
    }
    capture.records.push(lo, hi, t1, capture.records.length / 4);
  },
  olaf_inspect_result(offset, timeFactor, pitchFactor, start, stop, count, score, ambiguous) {
    match.result = { offset, timeFactor, pitchFactor, start, stop, count, score, ambiguous };
  },
  olaf_inspect_evidence(query, reference) {
    assert.ok(match.result);
    assert.ok(query >= 0 && query < match.nquery);
    assert.ok(reference >= 0 && reference < match.nreference);
    match.links++;
  },
};

wasm = (await WebAssembly.instantiate(module, {env, wasi_snapshot_preview1: wasi})).exports;
wasm._initialize();

function extract(strategy, role, samples) {
  capture = {
    correction: strategy < 2 ? 1 : 0,
    pair: strategy === 1 || strategy === 2,
    frames: 0,
    spectra: [],
    peaks: new Set(),
    records: [],
  };
  const chunkSize = 4096;
  const buffer = wasm.malloc(chunkSize * 4);
  const handle = wasm.olaf_inspect_create(strategy, role);
  assert.ok(buffer && handle);
  for (let i = 0; i < samples.length; i += chunkSize) {
    const chunk = samples.subarray(i, i + chunkSize);
    new Float32Array(wasm.memory.buffer, buffer, chunk.length).set(chunk);
    assert.equal(wasm.olaf_inspect_feed(handle, buffer, chunk.length), 1);
  }
  assert.equal(wasm.olaf_inspect_finish(handle), 1);
  wasm.olaf_inspect_destroy(handle);
  wasm.free(buffer);
  assert.ok(capture.frames > 0 && capture.records.length > 0);
  assert.equal(capture.bins, [512, 512, 128, 128, 191][strategy]);
  return capture.records;
}

function align(strategy, reference, query) {
  const ref = wasm.malloc(reference.length * 4);
  const qry = wasm.malloc(query.length * 4);
  new Uint32Array(wasm.memory.buffer, ref, reference.length).set(reference);
  new Uint32Array(wasm.memory.buffer, qry, query.length).set(query);
  match = {nreference: reference.length / 4, nquery: query.length / 4, links: 0};
  match.status = wasm.olaf_inspect_match(strategy, ref, match.nreference, qry, match.nquery);
  wasm.free(qry);
  wasm.free(ref);
  return match;
}

// Independently placed tonal bursts produce peaks across time and frequency.
function signal(seed) {
  function random(n) {
    seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0;
    return seed % n;
  }
  const samples = new Float32Array(20 * sampleRate);
  const burst = 2400;
  for (let i = 0; i < 180; ++i) {
    const start = random(samples.length - burst);
    const frequency = 300 + random(4300);
    for (let j = 0; j < burst; ++j) {
      const envelope = Math.sin(Math.PI * j / burst) ** 2;
      samples[start + j] += 0.12 * envelope * Math.sin(2 * Math.PI * frequency * j / sampleRate);
    }
  }
  return samples;
}

const input = signal(42);
const shifted = new Float32Array(26 * sampleRate);
shifted.set(input, 2 * sampleRate);
const speed = 1.1;
const changed = new Float32Array(Math.floor(input.length / speed));
for (let i = 0; i < changed.length; ++i) {
  const time = i * speed;
  const left = Math.floor(time);
  changed[i] = input[left] + (input[left + 1] - input[left]) * (time - left);
}

for (let strategy = 0; strategy < 5; ++strategy) {
  const reference = extract(strategy, 0, shifted);
  const query = extract(strategy, 1, input);
  const exact = align(strategy, reference, query);
  assert.equal(exact.status, 1);
  assert.ok(exact.links > 0 && Math.abs(exact.result.offset - 2) < 0.064);
  console.log(`Inspector strategy ${strategy}: ${exact.links} supporting fingerprint pairs`);
  if (strategy !== 4) continue;

  const scaled = align(strategy, reference, extract(strategy, 1, changed));
  assert.equal(scaled.status, 1);
  assert.ok(scaled.links > 0 && Math.abs(scaled.result.timeFactor - speed) < 0.01);
  assert.ok(Math.abs(scaled.result.pitchFactor - speed) < 0.02);
  assert.ok(Math.abs(scaled.result.offset - 2) < 0.064);

  const repeated = new Float32Array(52 * sampleRate);
  repeated.set(input, 2 * sampleRate);
  repeated.set(input, 29 * sampleRate);
  const ambiguous = align(strategy, extract(strategy, 0, repeated), query);
  assert.equal(ambiguous.status, 1);
  assert.equal(ambiguous.result.ambiguous, 1);
  assert.ok(ambiguous.links > 0);

  const unrelated = align(strategy, reference, extract(strategy, 1, signal(9)));
  assert.equal(unrelated.status, 0);
  assert.equal(unrelated.links, 0);
}
