  // Places for an import from a larger screen: which tiles this grid shows,
  // and where. Pure, host-tested (test-import-smaller-screen.mjs).

  // The smallest size a type takes on a grid (minimumTileSize without the
  // editor's own grid).
  function importMinimumSize(type, cols, rows) {
    const large = Number(type) === MEDIA_TILE_TYPE || Number(type) === 28;
    if (large) return [Math.min(2, cols), Math.min(2, rows)];
    return [1, supportsHalfSize(type) ? 0.5 : 1];
  }

  // `entries`: {type, place: {col, row, span_w, span_h}, must, stored} in any
  // order. What lies on this grid with its place free stays there; the others
  // take the first free place in reading order, in their size. A tile without
  // room goes to the storage (null), like one that lay there (`stored`). What
  // has to be reached, folders and the Settings or Back tile (`must`), comes
  // before the others, smaller when it has to, and as the last resort instead
  // of the last tile on the grid. `top`: the first row to use (screensaver).
  // `packed`: those tiles first, one cell each from the top left, when large
  // ones left no room for all of them.
  function fitImportPlaces(entries, cols, rows, top = 0, packed = false) {
    const taken = Array.from({length: Math.round(rows * 2)}, () => Array(Math.round(cols * 2)).fill(false));
    const places = entries.map(() => null);
    const half = (value, fallback) => {
      const number = Math.round(Number(value) * 2) / 2;
      return Number.isFinite(number) ? number : fallback;
    };
    const each = (p, visit) => {
      for (let y = p.row * 2; y < (p.row + p.span_h) * 2; y++) {
        for (let x = p.col * 2; x < (p.col + p.span_w) * 2; x++) if (visit(y, x) === false) return false;
      }
      return true;
    };
    const free = p => p.col >= 0 && p.row >= top && p.col + p.span_w <= cols && p.row + p.span_h <= rows &&
      each(p, (y, x) => !taken[y][x]);
    const mark = (p, on) => each(p, (y, x) => { taken[y][x] = on; });
    const wanted = entries.map(entry => {
      const [minW, minH] = importMinimumSize(entry.type, cols, rows - top);
      const p = entry.place || {};
      const most = Number(entry.type) === MEDIA_TILE_TYPE ? MEDIA_TILE_MAX_SPAN : Infinity;
      return {
        col: half(p.col, 0), row: half(p.row, 0), minW, minH,
        span_w: Math.max(minW, Math.min(half(p.span_w, 1) || 1, cols, most)),
        span_h: Math.max(minH, Math.min(half(p.span_h, 1) || 1, rows - top, most))
      };
    });
    // The first free place from the top left: whole columns before half ones,
    // a tile of half a row in half rows.
    const search = (w, h) => {
      for (const colStep of [1, 0.5]) {
        for (const rowStep of h % 1 ? [0.5] : [1, 0.5]) {
          for (let row = top; row + h <= rows; row += rowStep) {
            for (let col = 0; col + w <= cols; col += colStep) {
              const p = {col, row, span_w: w, span_h: h};
              if (free(p)) return p;
            }
          }
        }
      }
      return null;
    };
    const take = (index, p) => {
      places[index] = p;
      mark(p, true);
    };
    const reading = (a, b) => wanted[a].row - wanted[b].row || wanted[a].col - wanted[b].col || a - b;
    const shown = entries.map((entry, index) => index).filter(index => !entries[index].stored || entries[index].must)
      .sort(reading);
    const must = shown.filter(index => entries[index].must), others = shown.filter(index => !entries[index].must);

    const moved = [];
    for (const index of [...must, ...others]) {
      const {col, row, span_w, span_h} = wanted[index];
      const p = packed && entries[index].must ? search(1, 1)
        : entries[index].stored ? null : {col, row, span_w, span_h};
      if (p && free(p)) take(index, p);
      else moved.push(index);
    }
    const waiting = moved.filter(index => !entries[index].must);
    for (const index of moved.filter(index => entries[index].must)) {
      const {span_w, span_h, minW, minH} = wanted[index];
      const sizes = [[span_w, span_h], [minW, Math.max(1, minH)], [minW, minH]];
      let place = null;
      for (const [w, h] of sizes) if (!place) place = search(w, h);
      // No room even so: the last other tile that makes some waits again.
      for (const [w, h] of sizes.slice(1)) {
        for (const other of others.filter(i => places[i]).sort((a, b) => places[b].row - places[a].row || places[b].col - places[a].col)) {
          if (place) break;
          const before = places[other];
          mark(before, false);
          place = search(w, h);
          if (place) {
            places[other] = null;
            waiting.push(other);
          } else {
            mark(before, true);
          }
        }
      }
      if (place) take(index, place);
      else if (!packed) return fitImportPlaces(entries, cols, rows, top, true);
    }
    for (const index of waiting.sort(reading)) {
      const place = search(wanted[index].span_w, wanted[index].span_h);
      if (place) take(index, place);
    }
    return places;
  }
