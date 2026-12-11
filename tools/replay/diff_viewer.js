"use strict";

const element = (id) => document.getElementById(id);
const data = JSON.parse(element("replay-data").textContent);
const timeline = element("timeline");
const deviationIndices = data.ticks.flatMap((tick, i) => data.frames[tick].deviations.length ? [i] : []);

function svgNode(tag, attributes = {}, content) {
  const node = document.createElementNS("http://www.w3.org/2000/svg", tag);
  for (const [key, value] of Object.entries(attributes)) node.setAttribute(key, value);
  if (content !== undefined) node.textContent = content;
  return node;
}

function positioned(pawns) {
  return (pawns || []).filter(pawn => Number.isFinite(pawn.x) && Number.isFinite(pawn.z) && pawn.spawned !== false);
}

function bounds(pawns) {
  const {width, height} = data.map;
  if (!pawns.length) return [0, 0, width, height];
  const xs = pawns.map(pawn => pawn.x);
  const ys = pawns.map(pawn => height - pawn.z - 1);
  const left = Math.max(0, Math.min(...xs) - 4);
  const top = Math.max(0, Math.min(...ys) - 4);
  const right = Math.min(width, Math.max(...xs) + 5);
  const bottom = Math.min(height, Math.max(...ys) + 5);
  return right > left && bottom > top ? [left, top, right - left, bottom - top] : [0, 0, width, height];
}

function drawMap(side, pawns, viewport, alerts) {
  const svg = element(side);
  const missing = pawns === null;
  svg.toggleAttribute("hidden", missing);
  element(`${side}-missing`).hidden = !missing;
  svg.replaceChildren();
  if (missing) return;
  svg.setAttribute("viewBox", viewport.join(" "));
  const height = data.map.height;
  const [left, top, width, depth] = viewport;
  const layer = svgNode("g");
  const pattern = svgNode("pattern", {id: `${side}-grid`, width: 1, height: 1, patternUnits: "userSpaceOnUse"});
  pattern.append(svgNode("path", {d: "M 1 0 H 0 V 1", fill: "none", stroke: "var(--grid)", "stroke-width": .045}));
  layer.append(pattern, svgNode("rect", {x: left, y: top, width, height: depth, fill: `url(#${side}-grid)`}));
  for (const [x, z] of data.map.buildings) {
    const y = height - z - 1;
    if (x >= left && x < left + width && y >= top && y < top + depth) {
      layer.append(svgNode("rect", {class: "building", x, y, width: 1, height: 1}));
    }
  }
  for (const pawn of positioned(pawns)) {
    const x = pawn.x + .5;
    const y = height - pawn.z - .5;
    const kind = pawn.dead ? "dead" : pawn.downed ? "downed" : "standing";
    const alert = alerts.has(pawn.id) ? " alert" : "";
    const marker = svgNode("circle", {class: `marker ${kind}${alert}`, cx: x, cy: y, r: .34, "data-pawn": pawn.id});
    marker.append(svgNode("title", {}, `Pawn ${pawn.id} (${pawn.x}, ${pawn.z})`));
    layer.append(marker, svgNode("text", {class: "marker-label", x, y: y + .72}, pawn.id));
  }
  svg.append(layer);
}

function adjacentDeviation(index, direction) {
  return direction < 0 ? deviationIndices.findLast(value => value < index) : deviationIndices.find(value => value > index);
}

function render() {
  const index = Number(timeline.value);
  const tick = data.ticks[index];
  const frame = data.frames[tick];
  element("tick").textContent = String(tick);
  timeline.setAttribute("aria-valuetext", `Tick ${tick}`);
  const alerts = new Set(frame.deviations.map(row => row.pawn_id));
  const viewport = bounds([...positioned(frame.live), ...positioned(frame.sim)]);
  drawMap("live", frame.live, viewport, alerts);
  drawMap("sim", frame.sim, viewport, alerts);
  element("previous").disabled = adjacentDeviation(index, -1) === undefined;
  element("next").disabled = adjacentDeviation(index, 1) === undefined;
  element("none").hidden = frame.deviations.length > 0;
  element("deviations").hidden = frame.deviations.length === 0;
  element("rows").replaceChildren(...frame.deviations.map(diff => {
    const row = document.createElement("tr");
    for (const value of [diff.pawn_id ?? "Map", diff.field, JSON.stringify(diff.live), JSON.stringify(diff.sim)]) {
      const cell = document.createElement("td");
      cell.textContent = value;
      row.append(cell);
    }
    return row;
  }));
}

for (const [id, direction] of [["previous", -1], ["next", 1]]) {
  element(id).addEventListener("click", () => {
    const index = adjacentDeviation(Number(timeline.value), direction);
    if (index !== undefined) timeline.value = index;
    render();
  });
}
timeline.max = data.ticks.length - 1;
timeline.value = deviationIndices[0] ?? 0;
timeline.addEventListener("input", render);
render();
