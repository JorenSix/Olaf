export const TILE = 512;
export const OVERVIEW_STEP = 16;
export const DB_MIN = -140;
export const DB_MAX = 60;
const LEFT = 58;
const RIGHT = 12;
const BOTTOM = 22;
const TOP = 6;

const VERTEX = `#version 300 es
uniform vec2 bounds;
out vec2 uv;
void main() {
  uv = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
  gl_Position = vec4(mix(bounds.x, bounds.y, uv.x), 2. * uv.y - 1., 0., 1.);
}`;

// Normalized coordinates keep the shader and the CSS-pixel overlay in agreement
// at every device pixel ratio.
const FRAGMENT = `#version 300 es
precision highp float;
uniform sampler2D values;
uniform vec2 hzRange, binRange;
uniform vec2 levels;
uniform int rows, bins;
uniform bool logAxis, logBins;
in vec2 uv;
out vec4 color;
void main() {
  float hz = logAxis ? hzRange.x * pow(hzRange.y / hzRange.x, uv.y) : mix(hzRange.x, hzRange.y, uv.y);
  float bin = logBins ? log(hz / binRange.x) / log(binRange.y) : (hz - binRange.x) / binRange.y;
  if (bin < -.5 || bin > float(bins) - .5) discard;
  float level = texelFetch(values, ivec2(clamp(int(floor(bin + .5)), 0, bins - 1), clamp(int(uv.x * float(rows)), 0, rows - 1)), 0).r;
  float x = clamp((level - levels.x) / (levels.y - levels.x), 0., 1.);
  vec3 dark = vec3(.035, .063, .113);
  vec3 cyan = vec3(.10, .57, .70);
  vec3 gold = vec3(1., .86, .48);
  color = vec4(mix(mix(dark, cyan, min(1., 1.65 * x)), gold, smoothstep(.47, 1., x)), 1.);
}`;

function program(gl) {
  const result = gl.createProgram();
  for (const [type, source] of [[gl.VERTEX_SHADER, VERTEX], [gl.FRAGMENT_SHADER, FRAGMENT]]) {
    const shader = gl.createShader(type);
    gl.shaderSource(shader, source);
    gl.compileShader(shader);
    if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS)) throw Error(gl.getShaderInfoLog(shader));
    gl.attachShader(result, shader);
    gl.deleteShader(shader);
  }
  gl.linkProgram(result);
  if (!gl.getProgramParameter(result, gl.LINK_STATUS)) throw Error(gl.getProgramInfoLog(result));
  return result;
}

export function lowerBound(array, target, key) {
  let lo = 0, hi = array.length;
  while (lo < hi) {
    const mid = (lo + hi) >>> 1;
    if (key(array[mid]) < target) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

const formatHz = hz => hz < 1000 ? `${hz} Hz` : `${hz / 1000} kHz`;

export class TrackRenderer {
  constructor(canvas, overlay) {
    this.canvas = canvas;
    this.overlay = overlay;
    this.textures = new Map();
    const gl = canvas.getContext("webgl2", { antialias: false, alpha: false });
    if (!gl) throw Error("This inspector requires WebGL2.");
    this.gl = gl;
    this.program = program(gl);
    this.uniforms = Object.fromEntries(["bounds", "values", "hzRange", "binRange", "levels", "rows", "bins", "logAxis", "logBins"]
      .map(name => [name, gl.getUniformLocation(this.program, name)]));
    this.ctx = overlay.getContext("2d");
    this.resize = new ResizeObserver(() => this.redraw?.());
    this.resize.observe(canvas);
  }

  clearTiles() {
    for (const texture of this.textures.values()) this.gl.deleteTexture(texture);
    this.textures.clear();
  }

  destroy() {
    this.resize.disconnect();
    this.clearTiles();
    this.gl.deleteProgram(this.program);
    this.gl.getExtension("WEBGL_lose_context")?.loseContext();
  }

  draw(track, view, settings) {
    const { gl, canvas, overlay, ctx, uniforms: u } = this;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const w = canvas.clientWidth, h = canvas.clientHeight;
    if (w <= LEFT + RIGHT || h <= TOP + BOTTOM) return;
    for (const layer of [canvas, overlay]) {
      const pxWidth = Math.round(w * dpr), pxHeight = Math.round(h * dpr);
      if (layer.width !== pxWidth || layer.height !== pxHeight) {
        layer.width = pxWidth;
        layer.height = pxHeight;
      }
    }
    const plotWidth = w - LEFT - RIGHT, plotHeight = h - TOP - BOTTOM;
    const minHz = settings.log ? 62.5 : 0, maxHz = 8000;
    const toY = hz => TOP + (1 - (settings.log ? Math.log(hz / minHz) / Math.log(maxHz / minHz) : hz / maxHz)) * plotHeight;
    const toX = time => LEFT + (time - view.start) / view.span * plotWidth;
    const data = track.data;
    const a = track.match?.timeFactor ?? 1, b = track.match?.offset ?? 0;
    const timeOf = frame => (frame * (data?.step ?? .008)) * a + b;
    const frameAt = x => ((view.start + (x - LEFT) / plotWidth * view.span - b) / a) / (data?.step ?? .008);
    this.mapping = { toX, toY, timeOf, frameAt, plotWidth, left: LEFT, right: w - RIGHT, top: TOP, bottom: h - BOTTOM, minHz };
    gl.clearColor(.038, .064, .11, 1);
    gl.clear(gl.COLOR_BUFFER_BIT);
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, w, h);
    ctx.font = "11px system-ui";
    ctx.fillStyle = "#a7b5ca";
    ctx.textAlign = "right";
    ctx.textBaseline = "middle";
    for (const hz of settings.log ? [63, 125, 250, 500, 1000, 2000, 4000, 8000] : [0, 2000, 4000, 6000, 8000]) {
      ctx.fillText(formatHz(hz), LEFT - 6, Math.max(TOP + 4, toY(hz)));
    }
    ctx.textAlign = "center";
    for (let i = 0; i <= 4; i++) {
      const x = LEFT + i * plotWidth / 4;
      ctx.textAlign = i === 0 ? "left" : i === 4 ? "right" : "center";
      ctx.fillText(`${(view.start + i * view.span / 4).toFixed(view.span < 12 ? 2 : 1)}s`, x, h - 9);
    }
    if (!data) return;
    if (this.data !== data) {
      this.clearTiles();
      this.data = data;
    }
    const { hz, maxDb } = data;
    const logBins = hz[0] > 0;
    const framesVisible = frameAt(w - RIGHT) - frameAt(LEFT);
    const stride = framesVisible > plotWidth * 3 ? OVERVIEW_STEP : 1;
    const tiles = stride === 1 ? data.tiles : data.overview;
    const first = Math.max(0, Math.floor(frameAt(LEFT) / (TILE * stride)));
    const last = Math.min(tiles.length - 1, Math.floor(frameAt(w - RIGHT) / (TILE * stride)));
    gl.viewport(Math.round(LEFT * dpr), Math.round(BOTTOM * dpr), Math.round(plotWidth * dpr), Math.round(plotHeight * dpr));
    gl.enable(gl.SCISSOR_TEST);
    gl.scissor(Math.round(LEFT * dpr), Math.round(BOTTOM * dpr), Math.round(plotWidth * dpr), Math.round(plotHeight * dpr));
    gl.useProgram(this.program);
    gl.uniform2f(u.hzRange, minHz, maxHz);
    gl.uniform2f(u.binRange, hz[0], logBins ? hz[1] / hz[0] : hz[1] - hz[0]);
    const max = Math.min(DB_MAX, Math.max(DB_MIN + 65, maxDb));
    gl.uniform2f(u.levels, (max - 60 - DB_MIN) / (DB_MAX - DB_MIN), (max - DB_MIN) / (DB_MAX - DB_MIN));
    gl.uniform1i(u.logAxis, Number(settings.log));
    gl.uniform1i(u.logBins, Number(logBins));
    gl.uniform1i(u.bins, hz.length);
    gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1);
    const drawKey = new Set();
    for (let i = first; i <= last; i++) {
      const tile = tiles[i], key = stride + ":" + i;
      drawKey.add(key);
      if (!this.textures.has(key)) {
        const texture = gl.createTexture();
        this.textures.set(key, texture);
        gl.bindTexture(gl.TEXTURE_2D, texture);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
        gl.texImage2D(gl.TEXTURE_2D, 0, gl.R8, hz.length, TILE, 0, gl.RED, gl.UNSIGNED_BYTE, tile);
      } else gl.bindTexture(gl.TEXTURE_2D, this.textures.get(key));
      const start = i * TILE * stride - .5;
      gl.uniform2f(u.bounds, (toX(timeOf(start)) - LEFT) / plotWidth * 2 - 1, (toX(timeOf(start + TILE * stride)) - LEFT) / plotWidth * 2 - 1);
      gl.uniform1i(u.rows, TILE);
      gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
    }
    gl.disable(gl.SCISSOR_TEST);
    if (this.textures.size > Math.max(16, drawKey.size + 4)) {
      for (const [key, texture] of this.textures) if (!drawKey.has(key)) {
        gl.deleteTexture(texture);
        this.textures.delete(key);
      }
    }
    ctx.save();
    ctx.beginPath();
    ctx.rect(LEFT, TOP, plotWidth, plotHeight);
    ctx.clip();
    if (track.match) {
      const x1 = toX(a * track.match.start + b), x2 = toX(a * track.match.stop + b);
      ctx.fillStyle = "#61e1e520"; ctx.fillRect(x1, TOP, x2 - x1, 4);
    }
    const f0 = frameAt(LEFT), f1 = frameAt(w - RIGHT);
    const { peaks, edges, support, supportEdges } = data;
    const visible = point => point && hz[point.bin] >= minHz;
    const x = point => toX(timeOf(point.frame));
    const y = point => toY(hz[point.bin]);
    const startPoint = lowerBound(peaks, f0, p => p.frame);
    const endPoint = lowerBound(peaks, f1, p => p.frame);
    const focus = settings.focus ?? new Set();
    if (settings.edges) {
      const startEdge = lowerBound(edges, f0 - 128, edge => peaks[edge.points[0]].frame);
      const endEdge = lowerBound(edges, f1, edge => peaks[edge.points[0]].frame);
      const overview = framesVisible > plotWidth * 2;
      const skip = Math.max(1, Math.ceil((endEdge - startEdge) / (overview ? 270 : 1400)));
      for (let i = startEdge; i < endEdge; i++) {
        const edge = edges[i];
        const focused = edge.points.some(p => focus.has(p));
        const matched = supportEdges.has(edge.id);
        if (!focused && i % skip && (overview || !matched)) continue;
        ctx.beginPath();
        edge.points.map(p => peaks[p]).forEach((point, j, points) => {
          if (!visible(point)) return;
          if (!j || !visible(points[j - 1])) ctx.moveTo(x(point), y(point));
          else ctx.lineTo(x(point), y(point));
        });
        if (edge.points.length === 3 && edge.points.every(p => visible(peaks[p]))) ctx.closePath();
        ctx.strokeStyle = focused ? "#ffce75" : matched ? "#66e4e6a8" : "#b9d1f446";
        ctx.lineWidth = focused ? 1.8 : overview ? .65 : 1;
        ctx.stroke();
      }
    }
    this.visiblePoints = [];
    if (settings.points) {
      const overview = framesVisible > plotWidth * 2;
      const skip = Math.max(1, Math.ceil((endPoint - startPoint) / (overview ? 1050 : 2600)));
      for (let i = startPoint; i < endPoint; i++) {
        const p = peaks[i], active = focus.has(i), supported = support.has(i);
        if (!visible(p) || (!active && i % skip && (overview || !supported))) continue;
        const px = x(p), py = y(p);
        this.visiblePoints.push({ index: i, x: px, y: py });
        ctx.beginPath();
        ctx.arc(px, py, active ? 5 : supported ? (overview ? 2 : 3) : (overview ? 1.25 : 1.7), 0, Math.PI * 2);
        ctx.fillStyle = active ? "#ffce75" : supported ? "#66e4e6" : "#e4ecfc";
        ctx.fill();
      }
    }
    if (Number.isFinite(settings.playhead)) {
      const px = toX(settings.playhead);
      ctx.fillStyle = "#ffce75"; ctx.fillRect(px, TOP, 1, plotHeight);
    }
    ctx.restore();
  }

  hit(x, y) {
    if (!this.mapping || x < this.mapping.left || x > this.mapping.right || y < this.mapping.top || y > this.mapping.bottom) return null;
    let best = null, distance = 9 ** 2;
    for (const point of this.visiblePoints ?? []) {
      const d = (point.x - x) ** 2 + (point.y - y) ** 2;
      if (d < distance) { best = point.index; distance = d; }
    }
    return best;
  }
}
