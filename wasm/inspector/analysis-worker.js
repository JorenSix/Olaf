import { TILE, OVERVIEW_STEP, DB_MIN, DB_MAX } from "./renderer.js";

const CACHE_BUDGET = 160 * 1024 * 1024;
const CHUNK = 8192;
const inputs = new Map(), cache = new Map();
let desired = null, running = false, wasmPromise;
let capture, matching;

async function loadWasm() {
  const request = await fetch(new URL("./olaf-inspector.wasm", import.meta.url));
  if (!request.ok) throw Error(`Could not load the inspector WASM (${request.status}). Run zig build web-inspector.`);
  const module = await WebAssembly.compile(await request.arrayBuffer());
  let wasm;
  const wasi = {
    environ_sizes_get(count, size) {
      const mem = new DataView(wasm.memory.buffer);
      mem.setUint32(count, 0, true); mem.setUint32(size, 0, true); return 0;
    },
    environ_get() { return 0; },
    fd_write(_fd, ptr, length, written) {
      const mem = new DataView(wasm.memory.buffer);
      let bytes = 0;
      for (let i = 0; i < length; i++) bytes += mem.getUint32(ptr + i * 8 + 4, true);
      mem.setUint32(written, bytes, true); return 0;
    },
    proc_exit(code) { throw Error(`Olaf WASM exited with code ${code}`); },
  };
  for (const entry of WebAssembly.Module.imports(module)) {
    if (entry.module === "wasi_snapshot_preview1" && !Object.hasOwn(wasi, entry.name)) wasi[entry.name] = () => 52;
  }
  const env = {
    olaf_inspect_axis(ptr, bins, rate, hop, exponent) {
      capture.hz = new Float64Array(wasm.memory.buffer, ptr, bins).slice();
      capture.step = hop / rate;
      capture.exponent = exponent;
    },
    olaf_inspect_frame(frame, ptr, bins) {
      const c = capture;
      const tile = Math.floor(frame / TILE), row = frame % TILE * bins;
      const overviewFrame = Math.floor(frame / OVERVIEW_STEP);
      const overviewTile = Math.floor(overviewFrame / TILE), overviewRow = overviewFrame % TILE * bins;
      c.tiles[tile] ??= new Uint8Array(TILE * bins);
      c.overview[overviewTile] ??= new Uint8Array(TILE * bins);
      const values = new Float32Array(wasm.memory.buffer, ptr, bins);
      for (let bin = 0; bin < bins; bin++) {
        const db = c.exponent * Math.log10(Math.max(1e-20, values[bin]));
        c.maxDb = Math.max(c.maxDb, db);
        const byte = Math.round(Math.max(0, Math.min(1, (db - DB_MIN) / (DB_MAX - DB_MIN))) * 255);
        c.tiles[tile][row + bin] = byte;
        const j = overviewRow + bin;
        c.overview[overviewTile][j] = Math.max(c.overview[overviewTile][j], byte);
      }
    },
    olaf_inspect_peak(frame, bin, power) {
      capture.peaks.push({ frame, bin, power });
    },
    olaf_inspect_fingerprint(lo, hi, t1, f1, t2, f2, t3, f3) {
      const tuple = t3 < 0 ? [t1, f1, t2, f2] : [t1, f1, t2, f2, t3, f3];
      const id = capture.tuples.length;
      capture.tuples.push(tuple);
      capture.records.push(lo, hi, t1, id);
    },
    olaf_inspect_result(offset, timeFactor, pitchFactor, start, stop, count, score, ambiguous) {
      matching.result = { offset, timeFactor, pitchFactor, start, stop, count, score, ambiguous: !!ambiguous };
    },
    olaf_inspect_evidence(queryFingerprint, referenceFingerprint) {
      matching.edges.push([queryFingerprint, referenceFingerprint]);
    },
  };
  wasm = (await WebAssembly.instantiate(module, { env, wasi_snapshot_preview1: wasi })).exports;
  wasm._initialize();
  return wasm;
}

const pause = () => new Promise(resolve => setTimeout(resolve, 0));
const canceled = job => desired !== job;

function cacheBytes() {
  return [...cache.values()].reduce((sum, item) => sum + item.size, 0);
}

async function extract(wasm, job, id, role) {
  const key = `${id}:${job.strategy}:${role}`;
  if (cache.has(key)) {
    const data = cache.get(key);
    cache.delete(key);
    cache.set(key, data);
    return data;
  }
  const pcm = inputs.get(id);
  if (!pcm) throw Error("The audio was removed.");
  const c = { hz: null, step: 0, exponent: 10, maxDb: DB_MIN, tiles: [], overview: [], peaks: [], tuples: [], records: [] };
  capture = c;
  const handle = wasm.olaf_inspect_create(job.strategy, role);
  if (!handle) throw Error("Olaf could not initialize this preset.");
  const input = wasm.malloc(CHUNK * 4);
  try {
    if (!input) throw Error("Olaf could not allocate its input buffer.");
    for (let offset = 0; offset < pcm.length; offset += CHUNK) {
      const chunk = pcm.subarray(offset, offset + CHUNK);
      new Float32Array(wasm.memory.buffer, input, chunk.length).set(chunk);
      if (!wasm.olaf_inspect_feed(handle, input, chunk.length)) throw Error("Olaf could not analyze the audio.");
      if (offset % (CHUNK * 8) === 0) {
        postMessage({ type: "progress", revision: job.revision, id, fraction: offset / pcm.length });
        await pause();
        if (canceled(job)) return null;
      }
    }
    if (!wasm.olaf_inspect_finish(handle)) throw Error("Olaf could not finish the audio analysis.");
  } finally {
    if (input) wasm.free(input);
    wasm.olaf_inspect_destroy(handle);
    capture = null;
  }
  const peakIndex = new Map();
  c.peaks.sort((a, b) => a.frame - b.frame || a.bin - b.bin);
  const correction = job.strategy < 2 ? 1 : 0;
  c.peaks.forEach((point, index) => {
    peakIndex.set(`${point.frame}:${point.bin}`, index);
    point.frame += correction;
  });
  const edges = [];
  c.tuples.forEach((coords, id) => {
    const points = [];
    for (let i = 0; i < coords.length; i += 2) points.push(peakIndex.get(`${coords[i]}:${coords[i + 1]}`));
    if (points.every(point => point !== undefined)) edges.push({ id, points });
  });
  edges.sort((a, b) => c.peaks[a.points[0]].frame - c.peaks[b.points[0]].frame || a.id - b.id);
  const { hz, step, maxDb, tiles, overview, peaks } = c;
  const visual = { hz, step, maxDb, tiles, overview, peaks, edges };
  const records = Uint32Array.from(c.records);
  const size = [...tiles, ...overview].reduce((sum, tile) => sum + (tile?.byteLength ?? 0), records.byteLength)
    + peaks.length * 64 + edges.length * 112;
  const data = { records, visual, size };
  if (inputs.has(id)) cache.set(key, data);
  while (cache.size > 1 && cacheBytes() > CACHE_BUDGET) cache.delete(cache.keys().next().value);
  return data;
}

function match(wasm, strategy, reference, query) {
  if (!reference.length || !query.length) return { result: null, edges: [] };
  const r = wasm.malloc(reference.byteLength), q = wasm.malloc(query.byteLength);
  matching = { result: null, edges: [] };
  try {
    if (!r || !q) throw Error("Olaf could not allocate the match index.");
    new Uint32Array(wasm.memory.buffer, r, reference.length).set(reference);
    new Uint32Array(wasm.memory.buffer, q, query.length).set(query);
    if (wasm.olaf_inspect_match(strategy, r, reference.length / 4, q, query.length / 4) < 0) throw Error("Olaf could not match this query.");
    return matching;
  } finally {
    if (r) wasm.free(r);
    if (q) wasm.free(q);
    matching = null;
  }
}

async function drain() {
  if (running) return;
  running = true;
  while (desired) {
    const job = desired;
    try {
      const wasm = await (wasmPromise ??= loadWasm().catch(error => {
        wasmPromise = null;
        throw error;
      }));
      let reference = null;
      for (const id of [job.reference, ...job.ids.filter(id => id !== job.reference)]) {
        if (canceled(job)) break;
        try {
          const data = await extract(wasm, job, id, Number(id !== job.reference));
          if (!data || canceled(job)) break;
          if (id === job.reference) reference = data.records;
          postMessage({ type: "track", revision: job.revision, id, visual: data.visual });
          if (id !== job.reference) {
            const found = reference ? match(wasm, job.strategy, reference, data.records) : { result: null, edges: [] };
            if (found.result && job.strategy < 2) {
              found.result.start += data.visual.step;
              found.result.stop += data.visual.step;
            }
            postMessage({ type: "match", revision: job.revision, id, ...found });
          }
          await pause();
        } catch (error) {
          postMessage({ type: "error", revision: job.revision, id, message: error.message });
        }
      }
    } catch (error) {
      postMessage({ type: "error", revision: job.revision, message: error.message });
    }
    if (!canceled(job)) {
      desired = null;
      postMessage({ type: "finished", revision: job.revision });
    }
  }
  running = false;
}

self.onmessage = ({ data }) => {
  if (data.type === "cancel") desired = null;
  if (data.type === "input") inputs.set(data.id, data.pcm);
  if (data.type === "remove") {
    inputs.delete(data.id);
    for (const key of cache.keys()) if (key.startsWith(data.id + ":")) cache.delete(key);
  }
  if (data.type === "analyse") {
    desired = data;
    void drain();
  }
};
