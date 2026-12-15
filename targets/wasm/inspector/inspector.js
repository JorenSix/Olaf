import { TrackRenderer } from "./renderer.js";

const $ = id => document.getElementById(id);
const tracks = new Map();
const player = new Audio();
const worker = new Worker(new URL("./analysis-worker.js", import.meta.url), { type: "module" });
const descriptions = [
  "Linear FFT bands, three-peak fingerprints, and fixed-offset matching.",
  "Linear FFT bands, two-peak fingerprints, and fixed-offset matching.",
  "24 logarithmic bands per octave, two-peak fingerprints, and fixed-offset matching.",
  "24 logarithmic bands per octave, conventional triplets, and fixed-offset matching.",
  "36 logarithmic bands per octave, normalized triplets, and affine time and pitch matching.",
];

let serial = 0, revision = 0, reference = null, activeAudio = null, seekTime = null;
let hover = null, pinned = null, pendingDraw = false;
let decodeQueue = Promise.resolve();
const view = { start: 0, span: 10 };
const limits = () => {
  let min = 0, max = 1;
  for (const track of tracks.values()) {
    const { offset = 0, timeFactor = 1 } = track.match ?? {};
    min = Math.min(min, offset);
    max = Math.max(max, track.duration * timeFactor + offset);
  }
  return { min, max };
};

const strategy = () => $("preset").selectedIndex;
const note = message => { $("status").textContent = message; };
const seconds = number => `${number.toFixed(3)} s`;

function transition(start, span) {
  const { min, max } = limits();
  view.span = Math.min(max - min, Math.max(.25, span));
  view.start = Math.min(max - view.span, Math.max(min, start));
  render();
}

function zoom(multiplier, fraction = .5) {
  const { min, max } = limits();
  const span = Math.min(max - min, Math.max(.25, view.span * multiplier));
  transition(view.start + (view.span - span) * fraction, span);
}

function fit() {
  const { min, max } = limits();
  transition(min, max - min);
}

function focusMap() {
  const hit = pinned ?? hover;
  const focused = new Map();
  if (!hit || !tracks.get(hit.id)?.data) return focused;
  function add(trackId, point) {
    if (!focused.has(trackId)) focused.set(trackId, new Set());
    focused.get(trackId).add(point);
  }
  add(hit.id, hit.point);
  const ref = tracks.get(reference);
  const refPoints = hit.id === reference ? [hit.point] : tracks.get(hit.id).queryLinks?.get(hit.point) ?? [];
  for (const point of refPoints) {
    if (ref?.data) add(reference, point);
    for (const track of tracks.values()) {
      for (const counterpart of track.referenceLinks?.get(point) ?? []) add(track.id, counterpart);
    }
  }
  return focused;
}

function setDetail(field, text) {
  const element = $("detail-" + field);
  if (element.textContent !== text) element.textContent = text;
}

function render() {
  if (pendingDraw) return;
  pendingDraw = true;
  requestAnimationFrame(() => {
    pendingDraw = false;
    const focus = focusMap();
    const settings = { log: $("log").checked, points: $("points").checked, edges: $("edges").checked };
    for (const track of tracks.values()) {
      const current = track.id === activeAudio ? player.currentTime : track.id === seekTime?.id ? seekTime.time : NaN;
      const playhead = (track.match?.timeFactor ?? 1) * current + (track.match?.offset ?? 0);
      track.renderer?.draw(track, view, { ...settings, playhead, focus: focus.get(track.id) });
      track.play.textContent = track.id === activeAudio && !player.paused ? "Pause" : "Play";
    }
    $("time-range").textContent = `${view.start.toFixed(2)}–${(view.start + view.span).toFixed(2)} s`;
    const { min, max } = limits();
    const room = max - min - view.span;
    $("scrub").disabled = room <= 0;
    $("scrub").value = room > 0 ? Math.round((view.start - min) / room * 1000) : 0;
    const hit = pinned ?? hover;
    const track = tracks.get(hit?.id);
    const point = track?.data?.peaks[hit?.point];
    $("legend").hidden = Boolean(point);
    $("details").hidden = !point;
    if (point) {
      const related = [...focus.entries()].reduce((sum, [id, values]) => sum + (id === hit.id ? 0 : values.size), 0);
      const time = point.frame * track.data.step;
      // Do not reannounce the same point on every audio playback frame.
      setDetail("label", pinned ? "Pinned" : "Event point");
      setDetail("name", track.name);
      setDetail("values", `${seconds(time)} · ${track.data.hz[point.bin].toFixed(1)} Hz`);
      setDetail("links", `${related || "No"} linked ${related === 1 ? "peak" : "peaks"} on other tracks`);
    }
    if (!player.paused) render();
  });
}

function updateHeader() {
  const options = [...tracks.values()].map(track => new Option(track.name, track.id));
  $("reference").replaceChildren(...options);
  $("reference").value = reference ?? "";
  $("reference").disabled = tracks.size < 2;
  for (const id of ["timeline", "readout"]) $(id).hidden = tracks.size === 0;
  $("empty").hidden = tracks.size !== 0;
  $("strategy").textContent = $("preset").title = descriptions[strategy()];
  if (!tracks.size) setFocus(false);
}

function updateTrack(track) {
  if (track.error) {
    track.state.classList.add("error");
    track.state.textContent = track.error;
    return;
  }
  track.state.classList.remove("error");
  const suffix = track.data ? ` · ${track.data.peaks.length.toLocaleString()} peaks · ${track.data.edges.length.toLocaleString()} fingerprints` : "";
  let state;
  if (!track.data) state = track.progress == null ? "Waiting for analysis" : `Analyzing ${Math.round(track.progress * 100)}%`;
  else if (track.id === reference) state = "Reference";
  else if (track.match) {
    const m = track.match;
    state = `${m.ambiguous ? "Ambiguous match" : "Matched"} · offset ${seconds(m.offset)} · tempo ×${m.timeFactor.toFixed(3)} · pitch ×${m.pitchFactor.toFixed(3)} · ${m.count} votes/anchors`;
  } else state = track.done ? "Unaligned · source time" : "Matching…";
  track.state.title = track.state.textContent = state + suffix;
  track.element.dataset.state = track.id === reference ? "reference" : track.match ? "matched" : track.done ? "unaligned" : "pending";
}

function regenerate() {
  hover = pinned = null;
  ++revision;
  for (const track of tracks.values()) {
    track.data = track.match = track.error = null;
    track.done = false;
    track.progress = null;
    track.queryLinks = track.referenceLinks = null;
    if (track.renderer) {
      track.renderer.data = null;
      track.renderer.visiblePoints = [];
      track.renderer.clearTiles();
    }
    updateTrack(track);
  }
  note(tracks.size ? "Olaf is analyzing the tracks." : "");
  updateHeader();
  if (tracks.size) worker.postMessage({ type: "analyse", revision, strategy: strategy(), reference, ids: [...tracks.keys()] });
  else worker.postMessage({ type: "cancel" });
  render();
}

function pointSets() {
  for (const track of tracks.values()) if (track.data) {
    track.data.support.clear();
    track.data.supportEdges.clear();
  }
  const ref = tracks.get(reference)?.data;
  for (const track of tracks.values()) {
    for (const [qId, rId] of track.evidence ?? []) {
      const q = track.data?.byId.get(qId), r = ref?.byId.get(rId);
      if (!q || !r || q.points.length !== r.points.length) continue;
      track.data.supportEdges.add(qId);
      ref.supportEdges.add(rId);
      q.points.forEach((qp, i) => { track.data.support.add(qp); ref.support.add(r.points[i]); });
    }
  }
}

function addLink(map, key, value) {
  if (!map.has(key)) map.set(key, new Set());
  map.get(key).add(value);
}

worker.onmessage = ({ data: message }) => {
  if (message.revision !== revision) return;
  const track = tracks.get(message.id);
  if (message.type === "progress" && track) track.progress = message.fraction;
  if (message.type === "track" && track) {
    track.data = { ...message.visual, support: new Set(), supportEdges: new Set(),
      byId: new Map(message.visual.edges.map(edge => [edge.id, edge])) };
    track.evidence = null;
    pointSets();
  }
  if (message.type === "match" && track) {
    const ref = tracks.get(reference)?.data;
    track.match = message.result;
    track.done = true;
    track.evidence = message.edges;
    track.queryLinks = new Map();
    track.referenceLinks = new Map();
    for (const [qId, rId] of message.edges) {
      const q = track.data?.byId.get(qId), r = ref?.byId.get(rId);
      if (!q || !r || q.points.length !== r.points.length) continue;
      q.points.forEach((qp, i) => {
        addLink(track.queryLinks, qp, r.points[i]);
        addLink(track.referenceLinks, r.points[i], qp);
      });
    }
    pointSets();
  }
  if (message.type === "error") {
    if (track) track.error = message.message;
    else {
      note(message.message);
      for (const item of tracks.values()) { item.error = message.message; updateTrack(item); }
    }
  }
  if (message.type === "finished" && ![...tracks.values()].every(item => item.error)) note("");
  if (track) updateTrack(track);
  render();
};
worker.onerror = event => note(event.message || "The analysis worker stopped.");

function remove(track) {
  if (activeAudio === track.id) {
    player.pause();
    player.removeAttribute("src");
    player.load();
    activeAudio = null;
  }
  URL.revokeObjectURL(track.url);
  track.renderer?.destroy();
  track.element.remove();
  tracks.delete(track.id);
  worker.postMessage({ type: "remove", id: track.id });
  if (reference === track.id) reference = tracks.keys().next().value ?? null;
  if (seekTime?.id === track.id) seekTime = null;
  regenerate();
  transition(view.start, view.span);
}

function sourceTime(track, laneTime) {
  return Math.max(0, Math.min(track.duration, (laneTime - (track.match?.offset ?? 0)) / (track.match?.timeFactor ?? 1)));
}

async function play(track) {
  if (activeAudio === track.id && !player.paused) {
    player.pause();
    render();
    return;
  }
  if (activeAudio !== track.id) {
    player.src = track.url;
    activeAudio = track.id;
    player.currentTime = seekTime?.id === track.id ? seekTime.time : sourceTime(track, view.start);
  }
  try { await player.play(); } catch (error) { note(error.message); }
  render();
}
for (const event of ["pause", "ended", "seeked"]) player.addEventListener(event, render);

function bindPlot(track, overlay) {
  const coordinates = e => {
    const rect = overlay.getBoundingClientRect();
    return { x: e.clientX - rect.left, y: e.clientY - rect.top };
  };
  let drag = null;
  overlay.addEventListener("pointerdown", e => {
    if (e.button !== 0) return;
    drag = { startX: e.clientX, start: view.start, moved: false };
    overlay.setPointerCapture(e.pointerId);
  });
  overlay.addEventListener("pointermove", e => {
    const { x, y } = coordinates(e);
    const delta = drag ? e.clientX - drag.startX : 0;
    if (drag && Math.abs(delta) > 4) drag.moved = true;
    if (drag?.moved) {
      const width = track.renderer?.mapping?.plotWidth ?? overlay.clientWidth;
      transition(drag.start - delta / width * view.span, view.span);
      return;
    }
    if (pinned) return;
    const point = track.renderer?.hit(x, y);
    const next = point == null ? null : { id: track.id, point };
    if (hover?.id !== next?.id || hover?.point !== next?.point) { hover = next; render(); }
  });
  overlay.addEventListener("pointerleave", () => { if (!pinned) { hover = null; render(); } });
  overlay.addEventListener("pointercancel", () => { drag = null; });
  overlay.addEventListener("pointerup", e => {
    if (!drag || drag.moved) { drag = null; return; }
    drag = null;
    const { x, y } = coordinates(e);
    const point = track.renderer?.hit(x, y);
    if (point != null) {
      pinned = pinned?.id === track.id && pinned.point === point ? null : { id: track.id, point };
      hover = { id: track.id, point };
    } else {
      pinned = hover = null;
      const map = track.renderer?.mapping;
      if (map && x >= map.left && x <= map.right) {
        const time = sourceTime(track, view.start + (x - map.left) / map.plotWidth * view.span);
        seekTime = { id: track.id, time };
        if (activeAudio === track.id) player.currentTime = time;
      }
    }
    render();
  });
  overlay.addEventListener("wheel", e => {
    const map = track.renderer?.mapping;
    if (!map || !track.data) return;
    e.preventDefault();
    const { x } = coordinates(e);
    if (e.shiftKey || Math.abs(e.deltaX) > Math.abs(e.deltaY)) transition(view.start + (e.deltaX || e.deltaY) / map.plotWidth * view.span, view.span);
    else zoom(Math.exp(Math.max(-2, Math.min(2, e.deltaY * .002))), Math.max(0, Math.min(1, (x - map.left) / map.plotWidth)));
  }, { passive: false });
  overlay.addEventListener("keydown", e => {
    if (e.key === "+" || e.key === "=") { zoom(.5); e.preventDefault(); }
    else if (e.key === "-") { zoom(2); e.preventDefault(); }
    else if (["ArrowLeft", "ArrowRight"].includes(e.key)) {
      const direction = e.key === "ArrowRight" ? 1 : -1;
      const points = track.renderer?.visiblePoints ?? [];
      if (e.shiftKey || !points.length) transition(view.start + direction * view.span / 4, view.span);
      else {
        const current = points.findIndex(p => p.index === (pinned ?? hover)?.point);
        const index = current < 0 ? (direction > 0 ? 0 : points.length - 1) : Math.max(0, Math.min(points.length - 1, current + direction));
        hover = { id: track.id, point: points[index].index };
        if (pinned) pinned = hover;
        render();
      }
      e.preventDefault();
    } else if (e.key === "Enter" && hover) { pinned = pinned ? null : hover; render(); }
  });
}

function mount(id, file, pcm) {
  const element = document.createElement("article");
  element.className = "track";
  element.dataset.trackId = id;
  element.innerHTML = '<div class="track-head"><strong class="track-name"></strong><small class="track-state"></small><div class="track-actions"><button class="locate">Show</button><button class="play">Play</button><button class="remove">Remove</button></div></div><div class="plot"><canvas aria-hidden="true"></canvas><canvas class="overlay" tabindex="0"></canvas></div>';
  const name = element.querySelector(".track-name");
  name.title = name.textContent = file.name;
  $("tracks").append(element);
  const overlay = element.querySelector(".overlay");
  overlay.setAttribute("aria-label", `Spectrogram for ${file.name}. Arrow keys browse peaks. Shift and arrows pan. Enter pins.`);
  const track = { id, name: file.name, url: URL.createObjectURL(file), duration: pcm.length / 16000, element,
    state: element.querySelector(".track-state"), play: element.querySelector(".play") };
  track.play.onclick = () => void play(track);
  const locate = element.querySelector(".locate");
  locate.setAttribute("aria-label", `Show ${file.name} on the timeline`);
  locate.onclick = () => {
    const m = track.match;
    if (m) transition(m.offset + m.timeFactor * m.start - 1, (m.stop - m.start) * m.timeFactor + 2);
    else transition(0, track.duration);
  };
  element.querySelector(".remove").onclick = () => remove(track);
  try {
    track.renderer = new TrackRenderer(element.querySelector("canvas"), overlay);
    track.renderer.redraw = render;
  } catch (error) {
    const issue = document.createElement("p");
    issue.className = "error";
    issue.textContent = error.message;
    element.querySelector(".plot").replaceChildren(issue);
  }
  bindPlot(track, overlay);
  tracks.set(id, track);
  worker.postMessage({ type: "input", id, pcm }, [pcm.buffer]);
}

async function decode(files) {
  const failures = [];
  let added = 0;
  const wasEmpty = tracks.size === 0;
  for (const file of files) {
    try {
      if (tracks.size >= 8) throw Error("Up to eight tracks can be open at once.");
      if (file.size > 128 * 1024 * 1024) throw Error("The file exceeds 128 MB.");
      note(`Decoding ${file.name}…`);
      const ctx = new OfflineAudioContext(1, 1, 16000);
      const decoded = await ctx.decodeAudioData(await file.arrayBuffer());
      if (decoded.duration > 600 || decoded.duration + [...tracks.values()].reduce((s, t) => s + t.duration, 0) > 1200) {
        throw Error("Use up to 10 minutes per track and 20 minutes in total.");
      }
      const pcm = new Float32Array(decoded.length);
      for (let channel = 0; channel < decoded.numberOfChannels; channel++) {
        const samples = decoded.getChannelData(channel);
        for (let i = 0; i < samples.length; i++) pcm[i] += samples[i] / decoded.numberOfChannels;
      }
      const id = String(++serial);
      mount(id, file, pcm);
      reference ??= id;
      added++;
    } catch (error) { failures.push(`${file.name}: ${error.message}`); }
  }
  if (added) {
    regenerate();
    if (wasEmpty) fit();
  }
  if (failures.length) {
    const failure = document.createElement("p");
    failure.className = "error";
    failure.textContent = failures.join(" · ");
    $("empty").before(failure);
  }
  if (!added) note("");
}

function addFiles(files) {
  const copy = [...files];
  if (copy.length) decodeQueue = decodeQueue.then(() => decode(copy)).catch(error => note(error.message));
}
$("files").onchange = e => { addFiles(e.target.files); e.target.value = ""; };
const workspace = $("workspace");
workspace.ondragover = e => { e.preventDefault(); workspace.classList.add("dragging"); };
workspace.ondragleave = e => { if (!workspace.contains(e.relatedTarget)) workspace.classList.remove("dragging"); };
workspace.ondrop = e => { e.preventDefault(); workspace.classList.remove("dragging"); addFiles(e.dataTransfer.files); };
$("preset").onchange = regenerate;
$("reference").onchange = e => { reference = e.target.value; regenerate(); };
for (const id of ["points", "edges", "log"]) $(id).onchange = render;
$("back").onclick = () => transition(view.start - view.span / 3, view.span);
$("forward").onclick = () => transition(view.start + view.span / 3, view.span);
$("zoom-out").onclick = () => zoom(2);
$("zoom-in").onclick = () => zoom(.5);
$("fit").onclick = fit;
$("scrub").oninput = e => {
  const { min, max } = limits();
  transition(min + Number(e.target.value) / 1000 * (max - min - view.span), view.span);
};
function setFocus(enabled) {
  workspace.classList.toggle("focused", enabled);
  $("focus").setAttribute("aria-pressed", String(enabled));
  $("focus").querySelector("span").textContent = enabled ? "Exit focus" : "Focus";
}

$("focus").onclick = () => setFocus(!workspace.classList.contains("focused"));
document.addEventListener("keydown", e => {
  if (e.key === "Escape") {
    if (!pinned && !hover) setFocus(false);
    pinned = hover = null;
    render();
  } else if (e.key === "f" && !e.repeat && !e.ctrlKey && !e.metaKey && !e.altKey &&
             tracks.size && !e.target.matches("input, select")) {
    $("focus").click();
  }
});
updateHeader();
