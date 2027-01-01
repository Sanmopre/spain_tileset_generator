// The "Area types" tab: draw zones on the map, pick the kind of town of each one, and set how it blends into its
// neighbours. The dots (or the buildings of a fetched workspace) show at once which type every building will get.
//
//   AreaZones({map, el, styles, load, save, buildings, draw})
//     styles     [{name, title}]
//     load()     -> the zones GeoJSON; save(doc) writes it; both may be async
//     buildings  async ([west, south, east, north]) -> [{ref, x, y, rings}] or null when there is no data there
//     draw(mode, done, snap)  "rect" or "poly"; done(geometry), or done(null) when it is given up; snap(latlng) -> latlng
(function () {
  "use strict";
  // light enough for the dark map
  const COLORS = {andalusian: "#ffc233", urban: "#ff7d4d", business: "#5b9dff", suburb: "#a5d84a", village: "#4fc47a", medieval: "#b08cff",
    industrial: "#9aa9b8", seaside: "#35c6e0"};
  const SPARE = ["#ff7ab8", "#4fd1c0", "#d9b26a", "#8f94ff"];
  const PROFILE = {metropolis: "#ff6b5c", town: "#ffb648", rural: "#5fd38a"};
  const esc = s => String(s ?? "").replace(/[&<>"]/g, c => ({"&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;"}[c]));

  window.AreaZones = function ({map, el, styles, load, save, buildings, draw, saveLabel = "Save zones"}) {
    let doc = {type: "FeatureCollection", features: []}, sel = -1, dirty = false, wide = 0;
    // above the page's canvas, which would take the clicks: the outlines as SVG, the buildings without mouse events
    map.createPane("zoneDots").style.cssText += "z-index:440;pointer-events:none";
    map.createPane("zoneShapes").style.zIndex = 450;
    const outline = L.svg({pane: "zoneShapes"}), renderer = L.canvas({pane: "zoneDots", padding: .1});
    const shapes = L.featureGroup().addTo(map), dots = L.featureGroup().addTo(map), corners = L.featureGroup().addTo(map);
    const names = Object.fromEntries(styles.map(s => [s.name, s.title]));
    const color = s => COLORS[s] || (s ? SPARE[Math.max(0, styles.findIndex(x => x.name === s)) % SPARE.length] : "#9ca3af");
    const zoneColor = p => p.style ? color(p.style) : PROFILE[p.profile] || "#9ca3af";
    const defaults = () => ({...StyleZones.DEFAULTS, ...(doc.style_defaults || {})});
    const value = (p, k) => p[k] ?? defaults()[k];

    // ---- on the map ---------------------------------------------------------------------------------------------
    function drawShapes() {
      shapes.clearLayers();
      doc.features.forEach((f, i) => {
        const p = f.properties, on = i === sel;
        const layer = L.geoJSON(f, {pane: "zoneShapes", renderer: outline, style: {color: zoneColor(p), weight: on ? 3.5 : 2, fillColor: zoneColor(p), fillOpacity: on ? .16 : .08, dashArray: p.style ? null : "5 4"}});
        layer.bindTooltip(`<b>${esc(names[p.style] || p.style || "profile " + p.profile)}</b><br>${esc(p.name)}`, {sticky: true});
        layer.on("click", e => { if (map.getContainer().classList.contains("drawing")) return; L.DomEvent.stopPropagation(e); select(i); });
        layer.addTo(shapes);
      });
      drawCorners();
    }
    function drawCorners() {
      corners.clearLayers();
      const f = doc.features[sel];
      if (!f || f.geometry.type !== "Polygon") return;
      const ring = f.geometry.coordinates[0], icon = small => L.divIcon({className: "", iconSize: [small ? 10 : 14, small ? 10 : 14],
        html: `<div style="width:100%;height:100%;border-radius:50%;background:#fff;border:2px solid ${zoneColor(f.properties)};opacity:${small ? .6 : 1}"></div>`});
      const n = ring.length - 1;
      const move = (k, ll) => { ring[k] = [+ll.lng.toFixed(6), +ll.lat.toFixed(6)]; if (k === 0) ring[n] = ring[0]; };
      for (let k = 0; k < n; k++) {
        L.marker([ring[k][1], ring[k][0]], {draggable: true, icon: icon(false), title: "Drag to move, double-click to remove", keyboard: false})
          .on("drag", e => { move(k, e.latlng); shapes.getLayers()[sel].clearLayers().addData(f); later(); })
          .on("dragend", () => changed())
          .on("dblclick", e => { L.DomEvent.stop(e); if (n > 3) { ring.splice(k, 1); if (k === 0) ring[ring.length - 1] = ring[0]; changed(); } }).addTo(corners);
        const a = ring[k], b = ring[k + 1];
        L.marker([(a[1] + b[1]) / 2, (a[0] + b[0]) / 2], {draggable: true, icon: icon(true), title: "Drag to add a corner", keyboard: false})
          .on("dragend", e => { const ll = e.target.getLatLng(); ring.splice(k + 1, 0, [+ll.lng.toFixed(6), +ll.lat.toFixed(6)]); changed(); }).addTo(corners);
      }
    }

    // new shapes start on the corners of the zones that are there, so neighbours share their border
    function snap(ll) {
      const at = map.latLngToContainerPoint(ll); let best = null, d = 14;
      for (const f of doc.features) for (const p of f.geometry.type === "Polygon" ? [f.geometry.coordinates] : f.geometry.coordinates)
        for (const c of p[0]) { const q = map.latLngToContainerPoint([c[1], c[0]]).distanceTo(at); if (q < d) { d = q; best = c; } }
      return best ? L.latLng(best[1], best[0]) : ll;
    }

    // every building in the type it will get; where nothing is fetched yet, a dot every few metres stands for one
    let seq = 0, timer = null, cache = {key: "", rows: null};
    const later = () => { clearTimeout(timer); timer = setTimeout(preview, 60); };
    async function preview() {
      const mine = ++seq, b = map.getBounds(), z = map.getZoom(), sm = new StyleZones.StyleMap(doc);
      if (z < 13 || !sm.zones.length) { dots.clearLayers(); return note(sm.zones.length ? "Zoom in to see the buildings of each type." : ""); }
      const key = [b.toBBoxString(), z].join();
      if (cache.key !== key) {
        const rows = z >= 15 && buildings ? await buildings([b.getWest(), b.getSouth(), b.getEast(), b.getNorth()]).catch(() => null) : null;
        if (mine !== seq) return;
        cache = {key, rows};
      }
      const count = {};
      const add = (layer, s) => { count[s] = (count[s] || 0) + 1; layer.addTo(dots); };
      dots.clearLayers();
      if (cache.rows?.length) {
        for (const r of cache.rows) {
          const s = sm.styleOf(r.ref, r.x, r.y), c = color(s);
          add(L.polygon(r.rings.map(q => q.map(p => [p[1], p[0]])), {pane: "zoneDots", renderer, interactive: false, color: c, weight: .8, fillColor: c, fillOpacity: s ? .75 : .25}), s);
        }
      } else {
        const [k, m] = (() => { const lat = b.getCenter().lat, mpp = 40075016.7 * Math.cos(lat * Math.PI / 180) / 2 ** (z + 8); return [180 / Math.PI / 6378137, Math.max(18, mpp * 11)]; })();
        const dy = m * k, dx = dy / Math.cos(b.getCenter().lat * Math.PI / 180);
        for (let j = Math.floor(b.getSouth() / dy); j <= b.getNorth() / dy; j++)
          for (let i = Math.floor(b.getWest() / dx); i <= b.getEast() / dx; i++) {
            const ref = `${i},${j}`, x = (i + .5 + .5 * (StyleZones.hash32(ref, 11) / 2 ** 32 - .5)) * dx, y = (j + .5 + .5 * (StyleZones.hash32(ref, 12) / 2 ** 32 - .5)) * dy, s = sm.styleOf(ref, x, y);
            if (sm.zoneOf(ref, x, y) >= 0 || sm.defaults.style) add(L.circleMarker([y, x], {pane: "zoneDots", renderer, interactive: false, radius: 3, stroke: false, fillColor: color(s), fillOpacity: .85}), s);
          }
      }
      const parts = Object.entries(count).sort((p, q) => q[1] - p[1]).map(([s, n]) => `<span class="chip"><i style="display:inline-block;width:8px;height:8px;border-radius:50%;background:${color(s === "null" ? null : s)}"></i> ${esc(names[s] || (s === "null" ? "no type" : s))}${cache.rows?.length ? " " + n : ""}</span>`);
      note((cache.rows?.length ? "Buildings in view, by type:" : "Every dot stands for a building.") + `<div class="chips">${parts.join("")}</div>`);
    }
    const note = html => { const n = el.querySelector("[data-note]"); if (n) n.innerHTML = html; };
    map.on("moveend", later);

    // ---- in the panel ---------------------------------------------------------------------------------------------
    const options = (cur, none) => (none ? `<option value="">${none}</option>` : "") + [...styles, ...(cur && !names[cur] ? [{name: cur, title: cur}] : [])]
      .map(s => `<option value="${esc(s.name)}" ${s.name === cur ? "selected" : ""}>${esc(s.title)}</option>`).join("");
    const sliders = (get, own) => `
      <label>Transition width: <b data-show="transition_m">${get("transition_m")} m</b></label>
      <input type="range" min="0" max="400" step="10" value="${get("transition_m")}" data-k="transition_m" aria-label="Transition width in metres">
      <label>How strongly the types mix in it: <b data-show="mix">${Math.round(get("mix") * 100)} %</b></label>
      <input type="range" min="0" max="100" step="5" value="${Math.round(get("mix") * 100)}" data-k="mix" aria-label="Mix in percent">
      <label>Building heights</label>
      <select data-k="heights"><option value="data" ${get("heights") === "data" ? "selected" : ""}>as in the real data</option><option value="style" ${get("heights") === "style" ? "selected" : ""}>typical of the type, evened out in the transition</option></select>`;

    function render() {
      const d = defaults(), list = doc.features.map((f, i) => [f, i]).reverse();
      el.innerHTML = `
        <div class="hint">Draw an area and choose what kind of town it is. Where two areas meet, buildings of both types stand side by side.</div>
        <div class="row"><button data-a="rect">▭ Rectangle</button><button data-a="poly">⬠ Polygon</button>
          <button class="primary" data-a="save" ${dirty ? "" : "disabled"}>${esc(saveLabel)}</button><button data-a="undo" ${dirty ? "" : "disabled"}>Discard changes</button></div>
        <div class="hint" data-hint style="margin-top:6px"></div><div class="err" data-err></div>
        <div class="hint" data-note style="margin:8px 0"></div>
        ${list.map(([f, i]) => { const p = f.properties; return `<div class="card ${i === sel ? "sel" : ""}" data-i="${i}">
          <h3 data-a="select"><i style="width:12px;height:12px;border-radius:3px;background:${zoneColor(p)}"></i><span style="flex:1">${esc(p.name || "Zone")}</span>
            <span class="pill">${esc(names[p.style] || p.style || p.profile)}${p.style && p.buildings === "simple" ? ", simple" : ""}</span></h3>
          ${i !== sel ? "" : `<label>Name</label><input type="text" data-k="name" value="${esc(p.name)}">
          <label>Type</label><select data-k="style">${options(p.style, p.profile ? `no type, only the look of the simple buildings (${esc(p.profile)})` : "")}</select>
          ${p.style ? `<label>Buildings</label><select data-k="buildings"><option value="">detailed, made in Blender (takes hours for a large zone)</option>
            <option value="simple" ${p.buildings === "simple" ? "selected" : ""}>simple and fast, without paved streets</option></select>` : ""}
          ${p.style ? sliders(k => value(p, k)) : ""}
          <div class="row"><button data-a="zoom">Zoom</button><button data-a="up" ${i === doc.features.length - 1 ? "disabled" : ""}>Bring forward</button>
            <button data-a="down" ${i === 0 ? "disabled" : ""}>Send back</button><button data-a="del">Delete</button></div>`}
        </div>`; }).join("")}
        <div class="card" data-i="defaults"><h3 data-a="wide"><span>Outside the areas, and new areas</span></h3>
          ${wide ? `<label>Type outside every area</label><select data-k="style">${options(d.style, "none: the usual buildings of the place")}</select>
          <label>An area in which no zone is drawn</label><select data-k="buildings"><option value="">gets detailed buildings: all of it, or its densest spot when it is large</option>
            <option value="simple" ${d.buildings === "simple" ? "selected" : ""}>only simple ones</option></select>
          ${sliders(k => d[k])}
          <label>Language of shop signs and street names</label><select data-k="lang">${[["", "the one of each type"], ["es", "Spanish"], ["en", "English"], ["de", "German"]].map(([v, t]) => `<option value="${v}" ${v === d.lang ? "selected" : ""}>${t}</option>`).join("")}</select>` : ""}</div>`;
    }

    function changed(redraw = true) { dirty = true; if (redraw) { drawShapes(); render(); } later(); }
    function select(i) { sel = sel === i ? -1 : i; drawShapes(); render(); later(); }
    const target = card => { if (card.dataset.i === "defaults") return doc.style_defaults ??= {}; return doc.features[+card.dataset.i].properties; };
    const read = i => i.dataset.k === "transition_m" ? +i.value : i.dataset.k === "mix" ? +i.value / 100 : i.value;

    el.addEventListener("input", e => {
      const k = e.target.dataset.k, card = e.target.closest("[data-i]"); if (!k || !card || e.target.tagName === "SELECT") return;
      target(card)[k] = read(e.target);
      const show = card.querySelector(`[data-show="${k}"]`); if (show) show.textContent = k === "mix" ? e.target.value + " %" : e.target.value + " m";
      dirty = true; el.querySelectorAll('[data-a="save"],[data-a="undo"]').forEach(b => b.disabled = false); later();
    });
    el.addEventListener("change", e => {
      const k = e.target.dataset.k, card = e.target.closest("[data-i]"); if (!k || !card) return;
      const p = target(card), v = read(e.target);
      if (k === "style" && !v) { if (card.dataset.i === "defaults" || p.profile) delete p.style; } else if (k === "buildings" && !v) delete p[k]; else p[k] = v;
      changed();
    });
    el.addEventListener("click", async e => {
      const b = e.target.closest("[data-a]"), a = b?.dataset.a, i = +b?.closest("[data-i]")?.dataset.i;
      if (!a) return;
      if (a === "select") select(i);
      if (a === "wide") { wide = !wide; render(); later(); }
      if (a === "zoom") map.fitBounds(L.geoJSON(doc.features[i]).getBounds(), {padding: [40, 40]});
      if (a === "del") { doc.features.splice(i, 1); sel = -1; changed(); }
      if (a === "up" || a === "down") { const j = i + (a === "up" ? 1 : -1); [doc.features[i], doc.features[j]] = [doc.features[j], doc.features[i]]; sel = j; changed(); }
      if (a === "undo") { await api.reload(); }
      if (a === "rect" || a === "poly") {
        el.querySelector("[data-hint]").textContent = a === "rect" ? "Press and drag on the map." : "Click the corners; double-click to finish, Esc to cancel.";
        corners.clearLayers();                                             // (they would catch the clicks)
        draw(a, geom => {
          const h = el.querySelector("[data-hint]"); if (h) h.textContent = "";
          if (!geom) return drawCorners();
          geom.coordinates = geom.coordinates.map(r => r.map(c => c.map(v => +v.toFixed(6))));
          const last = doc.features.findLast(f => f.properties.style)?.properties.style, next = styles[(styles.findIndex(s => s.name === last) + 1) % styles.length];
          doc.features.push({type: "Feature", properties: {name: `Zone ${doc.features.length + 1}`, style: next.name}, geometry: geom});
          sel = doc.features.length - 1; changed();
        }, snap);
      }
      if (a === "save") {
        try { b.disabled = true; await save(doc); dirty = false; render(); later(); }
        catch (err) { b.disabled = false; el.querySelector("[data-err]").textContent = err.message; }
      }
    });
    window.addEventListener("beforeunload", e => { if (dirty) e.preventDefault(); });

    const api = {
      dirty: () => dirty,
      async reload() { doc = structuredClone(await load()); doc.features ??= []; sel = -1; dirty = false; drawShapes(); render(); later(); },
      get doc() { return doc; }, select, layers: [shapes, dots, corners], refresh() { cache.key = ""; later(); },
    };
    return api;
  };
  window.AreaZones.color = s => COLORS[s];
})();
