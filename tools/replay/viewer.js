'use strict';
// The rwsim replay player. createModel reads the view tool/replay/viewer.py embeds (the timeline's tracks) and
// answers stateAt(tick) with the semantics of model.Timeline.state_at; the rest draws it on a canvas. The page
// runs startViewer; node can require this file for createModel alone.

// ---------------------------------------------------------------- model

function bisectRight(a, x) {
  let lo = 0, hi = a.length;
  while (lo < hi) {
    const mid = (lo + hi) >> 1;
    if (a[mid] <= x) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

function bisectLeft(a, x) {
  let lo = 0, hi = a.length;
  while (lo < hi) {
    const mid = (lo + hi) >> 1;
    if (a[mid] < x) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

// A flat [tick, value..., tick, value...] list as parallel tick and value arrays (stride values per change).
function track(flat, stride) {
  const n = flat.length / (stride + 1);
  const t = new Array(n), v = new Array(n);
  for (let i = 0; i < n; i++) {
    const k = i * (stride + 1);
    t[i] = flat[k];
    v[i] = stride === 1 ? flat[k + 1] : flat.slice(k + 1, k + 1 + stride);
  }
  return { t, v };
}

function valueAt(tr, tick, fallback) {
  const i = bisectRight(tr.t, tick) - 1;
  return i >= 0 ? tr.v[i] : fallback;
}

// A counter at tick from its records [value, held, start] (model.CounterTrack): a counting record drops one a tick
// after its own, not below 0, a held one stays; start is the value its run began with. Null before the first.
function counterAt(tr, tick) {
  const i = bisectRight(tr.t, tick) - 1;
  if (i < 0) return null;
  const [value, held, start] = tr.v[i];
  return { value: held ? value : Math.max(0, value - (tick - tr.t[i])), start };
}

// A recorded target: a thing id, a cell [x, z] or -1 for none.
function isCell(target) {
  return Array.isArray(target);
}

// The value at tick, the tick it took it and the tick of the next change (null when it holds to the end).
function spanAt(tr, tick) {
  const i = bisectRight(tr.t, tick) - 1;
  if (i < 0) return null;
  let until = null;
  for (let j = i + 1; j < tr.t.length; j++) {
    if (tr.t[j] !== tr.t[i]) {
      until = tr.t[j];
      break;
    }
  }
  return { value: tr.v[i], since: tr.t[i], until, index: i };
}

function typicalStep(pos) {
  const gaps = [];
  for (let i = 1; i < pos.t.length; i++) {
    const a = pos.v[i - 1], b = pos.v[i], gap = pos.t[i] - pos.t[i - 1];
    if (Math.max(Math.abs(a[0] - b[0]), Math.abs(a[1] - b[1])) === 1 && gap > 0 && gap <= 120) gaps.push(gap);
  }
  if (!gaps.length) return 13;
  gaps.sort((x, y) => x - y);
  return gaps[gaps.length >> 1];
}

function createModel(view) {
  const S = view.strings, E = view.enums;
  const first = view.meta.first_tick, last = view.meta.last_tick, recent = view.meta.recent_ticks;
  const castTicks = view.meta.cast_ticks;
  const things = view.things.map((r, i) => ({
    id: r[0],
    type: S[r[1]],
    def: S[r[2]],
    stuff: S[r[3]],
    fact: view.facts[r[4]],
    x: r[5],
    z: r[6],
    rot: r[7],
    faction: r[8],
    maxHp: r[9],
    kind: S[r[10]],
    weapon: S[r[11]],
    team: r[12] < 0 ? null : r[12],
    rect: [r[13], r[14], r[15], r[16]],
    present: track(view.present[i], 1),
    hp: track(view.hit_points[i], 1),
    moves: (view.moves[r[0]] || []).map((m) => ({ tick: m[0], x: m[1], z: m[2], rot: m[3], rect: m.slice(4) })),
  }));
  things.forEach((t) => {
    t.moveTicks = t.moves.map((m) => m.tick);
  });
  const thingById = new Map(things.map((t) => [t.id, t]));
  const intents = view.intents.map((r) => ({
    kind: E.intent_kinds[r[0]],
    x: r[1],
    z: r[2],
    target: r[3],
    melee: r[4] === null ? null : !!r[4],
  }));
  const decisions = view.decisions.map((r) => ({
    tick: r[0],
    pawn: r[1],
    policy: !!r[2],
    action: r[3] < 0 ? null : { kind: E.action_kinds[r[3]], argument: r[4] },
    intent: r[5] < 0 ? null : intents[r[5]],
    candidate: r[6] === null ? null : {
      cell: [r[6][0], r[6][1]],
      generator: E.candidate_generators[r[6][2]],
      generators: r[6][3].map((g) => E.candidate_generators[g]),
    },
    use: r[7] === null ? null : {
      usable: E.usables[r[7][0]],
      def: S[r[7][1]],
      effects: r[7][2].map((e) => E.effect_families[e]),
      target: r[7][3],
      destination: r[7][4],
    },
  }));
  const decisionTicks = decisions.map((d) => d.tick);
  const participants = new Map();
  view.teams.forEach((team, index) =>
    team.participants.forEach((p) => participants.set(p.pawn, { team: index, ...p }))
  );
  const pawns = view.pawns.map((p) => {
    const pos = track(p.pos, 2);
    const ds = p.decisions.map((i) => decisions[i]);
    return {
      id: p.id,
      participant: participants.get(p.id),
      team: participants.get(p.id).team,
      pos,
      step: typicalStep(pos),
      rot: track(p.rot, 1),
      health: track(p.health, 1),
      downed: track(p.downed, 1),
      dead: track(p.dead, 1),
      stance: track(p.stance, 1),
      stanceTicks: track(p.stance_ticks, 3),
      burst: track(p.burst, 1),
      aim: track(p.aim, 1),
      stun: track(p.stun, 3),
      stagger: track(p.stagger, 3),
      staggerFactor: track(p.stagger_factor, 1),
      job: track(p.job, 1),
      jobTarget: track(p.job_target, 1),
      destination: track(p.destination, 1),
      mental: track(p.mental, 1),
      intent: track(p.intent, 1),
      lord: track(p.lord, 1),
      invisible: track(p.invisible, 1),
      death: p.death === null ? null : {
        tick: p.death[0],
        cell: [p.death[1], p.death[2]],
        rot: p.death[3],
        spawned: !!p.death[4],
        instigator: p.death[5],
      },
      decisions: ds,
      decisionTicks: ds.map((d) => d.tick),
    };
  });
  const pawnById = new Map(pawns.map((p) => [p.id, p]));
  const turrets = view.turrets.map((r) => ({
    id: r.id,
    active: track(r.active, 1),
    powered: track(r.powered, 1),
    stunned: track(r.stunned, 1),
    warmup: track(r.warmup, 3),
    cooldown: track(r.cooldown, 3),
    target: track(r.target, 1),
    battery: track(r.battery, 3),
  }));
  const shields = view.shields.map((r) => ({
    id: r.id,
    radius: track(r.radius, 1),
    hp: track(r.hit_points, 1),
    maxHp: track(r.max_hit_points, 1),
    active: track(r.active, 1),
    charging: track(r.charging, 3),
    disarmed: track(r.disarmed, 3),
    expires: track(r.expires, 3),
  }));
  // Per gas, the cells that ever held it, each with its density track.
  const gas = view.gas.map(([g, cells]) => ({
    gas: E.gases[g],
    cells: cells.map((c) => ({ index: c[0], track: track(c.slice(1), 1) })),
  }));
  const flights = view.flights.map((r) => {
    const records = [];
    for (let i = 0; i < r[5].length; i += 7) {
      const x = r[5];
      records.push({
        tick: x[i],
        origin: [x[i + 1], x[i + 2]],
        cell: [x[i + 3], x[i + 4]],
        ticks: x[i + 5],
        flying: x[i + 6],
      });
    }
    return { start: r[0], end: r[1] < 0 ? null : r[1], id: r[2], pawn: r[3], def: S[r[4]], records };
  });
  const flightStarts = flights.map((f) => f.start);
  let longestFlightTime = 0;
  flights.forEach((f) => {
    longestFlightTime = Math.max(longestFlightTime, (f.end !== null ? f.end : last + 1) - f.start);
  });
  const effects = view.effects.map((r) => ({
    pawn: r[0],
    hediff: r[1],
    def: S[r[2]],
    family: E.effect_kinds[r[3]],
    start: r[4],
    end: r[5] < 0 ? null : r[5],
    ticks: track(r[6], 3),
  }));
  const abilities = view.abilities.map((r) => ({
    tick: r[0],
    caster: r[1],
    ability: S[r[2]],
    effects: r[3].map((e) => E.effect_families[e]),
    target: r[4],
    destination: r[5],
  }));
  const abilityTicks = abilities.map((a) => a.tick);

  const shots = view.shots.map((r) => ({
    tick: r[0],
    id: r[1],
    launcher: r[2],
    def: S[r[3]],
    origin: [r[4], r[5]],
    destination: [r[6], r[7]],
    target: r[8],
    ticksToImpact: r[9],
    impact: r[10] < 0 ? null : r[10],
    impactCell: r[11] === null ? null : [r[11], r[12]],
  }));
  const shotTicks = shots.map((s) => s.tick);
  let longestFlight = 0;
  const shotsByLauncher = new Map();
  shots.forEach((s, i) => {
    longestFlight = Math.max(longestFlight, (s.impact !== null ? s.impact : last + 1) - s.tick);
    if (!shotsByLauncher.has(s.launcher)) shotsByLauncher.set(s.launcher, []);
    shotsByLauncher.get(s.launcher).push(i);
  });
  shotsByLauncher.forEach((list) => {
    list.ticks = list.map((i) => shots[i].tick);
  });
  const impacts = shots.filter((s) => s.impact !== null).sort((a, b) => a.impact - b.impact);
  const impactTicks = impacts.map((s) => s.impact);
  const explosions = view.explosions.map((r) => ({
    tick: r[0],
    id: r[1],
    cell: [r[2], r[3]],
    radius: r[4],
    damage: S[r[5]],
    instigator: r[6],
  }));
  const explosionTicks = explosions.map((e) => e.tick);
  const blasts = view.blasts.map((r) => {
    const cells = [];
    for (let i = 0; i < r[2].length; i += 2) cells.push([r[2][i], r[2][i + 1]]);
    return { tick: r[0], id: r[1], cells };
  });
  const blastTicks = blasts.map((b) => b.tick);
  const melee = view.melee.map((r) => ({ tick: r[0], attacker: r[1], target: r[2], result: E.melee_results[r[3]] }));
  const meleeTicks = melee.map((m) => m.tick);
  const beams = view.beams.map((r) => ({ tick: r[0], caster: r[1], target: r[2], source: [r[3], r[4]], hit: r[5] }));
  const beamTicks = beams.map((b) => b.tick);
  const fires = view.fires.map((r) => ({
    start: r[0],
    end: r[1] < 0 ? null : r[1],
    id: r[2],
    cell: [r[3], r[4]],
    size: r[5],
    attached: r[6],
    instigator: r[7],
    sizes: track(r[8], 1),
  }));
  const fireStarts = fires.map((f) => f.start);
  let longestFire = 0;
  fires.forEach((f) => {
    longestFire = Math.max(longestFire, (f.end !== null ? f.end : last + 1) - f.start);
  });
  const damage = view.damage.map((r) => ({
    tick: r[0],
    victim: r[1],
    damage: S[r[2]],
    amount: r[3],
    instigator: r[4],
    hp: r[5],
    wearer: r[6],
  }));
  const damageTicks = damage.map((d) => d.tick);
  const doors = view.doors.map(([id, flat]) => ({ id, track: track(flat, 1) }));
  const lords = view.lords.map(([id, flat]) => ({ id, track: track(flat, 2) }));
  const rewards = view.rewards.map((r) => ({
    tick: r[0],
    pawn: r[1],
    component: E.reward_components[r[2]],
    value: r[3],
    subject: r[4],
    tags: r[5],
    subjectValue: r[6],
    permanentHarm: r[7],
    bleedRate: r[8],
  }));
  const rewardTicks = rewards.map((r) => r.tick);
  const markers = view.markers.map((r) => ({ tick: r[0], kind: S[r[1]], id: r[2] }));
  // Combat Extended's state (view.ce, a fight that records it): each participant's tracks, each shot's kind
  // (projectile, pellet or fragment) and the embrasures. Absent for any other fight, which reads as before.
  const ce = view.ce || null;
  if (ce) {
    const CE = ce.enums;
    const cePawns = new Map(
      ce.pawns.map((r) => [
        r.id,
        {
          suppression: track(r.suppression, 1),
          suppressed: track(r.suppressed, 1),
          hunkered: track(r.hunkered, 1),
          crouching: track(r.crouching, 1),
          crouchWalking: track(r.crouch_walking, 1),
          reloading: track(r.reloading, 1),
          reload: track(r.reload, 3),
          magazine: track(r.magazine, 1),
          magazineSize: track(r.magazine_size, 1),
          aimMode: track(r.aim_mode, 1),
          fireMode: track(r.fire_mode, 1),
        },
      ])
    );
    pawns.forEach((p) => {
      p.ce = cePawns.get(p.id) || null;
    });
    shots.forEach((s, i) => {
      s.kind = ce.shot_kinds[i] < 0 ? null : CE.shot_kinds[ce.shot_kinds[i]];
    });
    const embrasures = new Set(ce.embrasures);
    things.forEach((t) => {
      t.embrasure = embrasures.has(t.id);
    });
  }

  // A participant's Combat Extended state at tick (model.PawnState's CE fields); null without it.
  function ceState(p, tick) {
    if (!ce || !p.ce) return null;
    const c = p.ce, reload = counterAt(c.reload, tick), aim = valueAt(c.aimMode, tick), fire = valueAt(c.fireMode, tick);
    return {
      suppression: valueAt(c.suppression, tick),
      suppressed: !!valueAt(c.suppressed, tick),
      hunkered: !!valueAt(c.hunkered, tick),
      crouching: !!valueAt(c.crouching, tick),
      crouchWalking: !!valueAt(c.crouchWalking, tick),
      reloading: !!valueAt(c.reloading, tick),
      reload: reload.value,
      reloadTotal: reload.start,
      magazine: valueAt(c.magazine, tick),
      magazineSize: valueAt(c.magazineSize, tick),
      aimMode: aim < 0 ? '' : ce.enums.aim_modes[aim],
      fireMode: fire < 0 ? '' : ce.enums.fire_modes[fire],
    };
  }

  function windowOf(items, ticks, after, until) {
    return items.slice(bisectRight(ticks, after), bisectRight(ticks, until));
  }

  function pawnState(p, tick, thing) {
    if (bisectRight(p.pos.t, tick) === 0) return null;
    const stance = spanAt(p.stance, tick);
    const cell = valueAt(p.pos, tick);
    const di = bisectRight(p.decisionTicks, tick) - 1;
    const stanceTicks = counterAt(p.stanceTicks, tick), stun = counterAt(p.stun, tick);
    return {
      id: p.id,
      pawn: p,
      cell,
      rot: valueAt(p.rot, tick),
      health: valueAt(p.health, tick),
      downed: !!valueAt(p.downed, tick),
      dead: !!valueAt(p.dead, tick),
      stance: E.stances[stance.value],
      since: stance.since,
      until: stance.until,
      stanceTicks: stanceTicks.value,
      stanceTotal: stanceTicks.start,
      burst: valueAt(p.burst, tick),
      aim: valueAt(p.aim, tick),
      stun: stun.value,
      stunTotal: stun.start,
      stagger: counterAt(p.stagger, tick).value,
      staggerFactor: valueAt(p.staggerFactor, tick),
      job: S[valueAt(p.job, tick)],
      jobTarget: valueAt(p.jobTarget, tick),
      destination: valueAt(p.destination, tick),
      mental: S[valueAt(p.mental, tick)],
      intent: intents[valueAt(p.intent, tick)],
      lord: valueAt(p.lord, tick),
      spawned: thing ? thing.spawned : false,
      decision: di >= 0 ? p.decisions[di] : null,
      death: p.death !== null && p.death.tick <= tick ? p.death : null,
      invisible: !!valueAt(p.invisible, tick, 0),
      ce: ceState(p, tick),
    };
  }

  function turretState(r, tick) {
    const warmup = counterAt(r.warmup, tick), cooldown = counterAt(r.cooldown, tick);
    const battery = counterAt(r.battery, tick);
    return {
      id: r.id,
      active: !!valueAt(r.active, tick),
      powered: !!valueAt(r.powered, tick),
      stunned: !!valueAt(r.stunned, tick),
      warmup: warmup.value,
      warmupTotal: warmup.start,
      cooldown: cooldown.value,
      cooldownTotal: cooldown.start,
      target: valueAt(r.target, tick),
      battery: battery ? battery.value : null,
      batteryTotal: battery ? battery.start : null,
    };
  }

  function shieldState(r, tick) {
    const charging = counterAt(r.charging, tick), expires = counterAt(r.expires, tick);
    return {
      id: r.id,
      radius: valueAt(r.radius, tick),
      hp: valueAt(r.hp, tick),
      maxHp: valueAt(r.maxHp, tick),
      active: !!valueAt(r.active, tick),
      charging: charging.value,
      chargingTotal: charging.start,
      disarmed: counterAt(r.disarmed, tick).value,
      expires: expires ? expires.value : null,
      expiresTotal: expires ? expires.start : null,
    };
  }

  // A flight's record in force at tick and the share of its flight time flown (model.Flight.at).
  function flightAt(f, tick) {
    let i = 0;
    while (i + 1 < f.records.length && f.records[i + 1].tick <= tick) i++;
    const r = f.records[i];
    return { record: r, fraction: Math.min(1, Math.max(0, (r.flying + tick - r.tick) / r.ticks)) };
  }

  // Fire.fireSize at tick.
  function fireSizeAt(f, tick) {
    return valueAt(f.sizes, tick, f.size);
  }

  function clamp(tick) {
    return Math.min(Math.max(tick, first), last);
  }

  // The fight after tick, as model.Timeline.state_at gives it.
  function stateAt(tick) {
    tick = clamp(tick);
    const st = {
      tick,
      things: new Map(),
      pawns: new Map(),
      turrets: new Map(),
      doors: new Map(),
      lords: [],
      projectiles: [],
      shotsFired: [],
      fires: [],
      impacts: [],
      explosions: [],
      blasts: [],
      melee: [],
      beams: [],
      damage: [],
      shields: new Map(),
      gas: new Map(),
      flights: [],
      effects: new Map(),
      casts: [],
      rewardCount: 0,
      outcome: null,
    };
    for (const t of things) {
      // Where the thing stands: its record of the last spawn at or before tick (model.ThingTracks.records).
      const m = t.moves.length ? t.moves[Math.max(0, bisectRight(t.moveTicks, tick) - 1)] : t;
      st.things.set(t.id, {
        thing: t,
        x: m.x,
        z: m.z,
        rot: m.rot,
        rect: m.rect,
        // Before its first spawn a thing holds the hit points its spawn record gives (model.ThingTracks).
        hp: valueAt(t.hp, tick, t.hp.v.length ? t.hp.v[0] : -1),
        spawned: !!valueAt(t.present, tick, 0),
      });
    }
    for (const p of pawns) st.pawns.set(p.id, pawnState(p, tick, st.things.get(p.id)));
    // A turret's state is recorded while it stands on the map.
    for (const r of turrets) if (st.things.get(r.id).spawned) st.turrets.set(r.id, turretState(r, tick));
    // So is a shield's.
    for (const r of shields) if (st.things.get(r.id).spawned) st.shields.set(r.id, shieldState(r, tick));
    for (const g of gas) {
      const cells = new Map();
      for (const c of g.cells) {
        const density = valueAt(c.track, tick, 0);
        if (density > 0) cells.set(c.index, density);
      }
      if (cells.size) st.gas.set(g.gas, cells);
    }
    const glo = bisectLeft(flightStarts, tick - longestFlightTime), ghi = bisectRight(flightStarts, tick);
    for (let i = glo; i < ghi; i++) {
      const f = flights[i];
      if (f.end === null || tick < f.end) st.flights.push({ flight: f, ...flightAt(f, tick) });
    }
    for (const e of effects) {
      if (e.start > tick || (e.end !== null && tick >= e.end)) continue;
      const left = counterAt(e.ticks, tick);
      if (!st.effects.has(e.pawn)) st.effects.set(e.pawn, []);
      st.effects.get(e.pawn).push({ effect: e, ticks: left.value, total: left.start });
    }
    st.casts = windowOf(abilities, abilityTicks, tick - castTicks, tick);
    for (const d of doors) if (bisectRight(d.track.t, tick) > 0) st.doors.set(d.id, !!valueAt(d.track, tick));
    for (const l of lords) {
      const span = spanAt(l.track, tick);
      if (span) st.lords.push({ id: l.id, toil: S[span.value[0]], trigger: S[span.value[1]], since: span.since });
    }
    const lo = bisectLeft(shotTicks, tick - longestFlight), hi = bisectRight(shotTicks, tick);
    for (let i = lo; i < hi; i++) {
      const s = shots[i], end = s.impact !== null ? s.impact : last + 1;
      if (s.tick <= tick && tick < end) st.projectiles.push(s);
      if (s.tick === tick) st.shotsFired.push(s);
    }
    const flo = bisectLeft(fireStarts, tick - longestFire), fhi = bisectRight(fireStarts, tick);
    for (let i = flo; i < fhi; i++) if (fires[i].end === null || tick < fires[i].end) st.fires.push(fires[i]);
    st.explosions = windowOf(explosions, explosionTicks, tick - recent, tick);
    st.blasts = windowOf(blasts, blastTicks, tick - recent, tick);
    st.melee = windowOf(melee, meleeTicks, tick - recent, tick);
    st.beams = windowOf(beams, beamTicks, tick - recent, tick);
    st.damage = windowOf(damage, damageTicks, tick - recent, tick);
    st.impacts = windowOf(impacts, impactTicks, tick - recent, tick);
    st.rewardCount = bisectRight(rewardTicks, tick);
    const o = view.outcome;
    if (o.state !== 'running' && o.end_tick >= 0 && tick >= o.end_tick) st.outcome = o;
    return st;
  }

  // Projectile.ExactPosition on the ground plane at a fractional tick.
  function projectileAt(s, t) {
    if (s.ticksToImpact <= 0) return s.destination;
    const f = Math.min(1, Math.max(0, (t - s.tick) / s.ticksToImpact));
    return [s.origin[0] + (s.destination[0] - s.origin[0]) * f, s.origin[1] + (s.destination[1] - s.origin[1]) * f];
  }

  // Where a pawn is drawn at a fractional tick: its cell center, moving into the next cell over its usual step
  // time before it arrives there (the replay records arrivals only).
  function pawnDrawPos(p, t) {
    const i = bisectRight(p.pos.t, Math.floor(t)) - 1;
    if (i < 0) return null;
    const c = p.pos.v[i];
    if (i + 1 < p.pos.t.length) {
      const n = p.pos.v[i + 1], arrive = p.pos.t[i + 1];
      const dx = n[0] - c[0], dz = n[1] - c[1];
      if (Math.max(Math.abs(dx), Math.abs(dz)) === 1) {
        const step = Math.min(arrive - p.pos.t[i], p.step * (dx && dz ? 1.41 : 1));
        const f = (t - (arrive - step)) / step;
        if (f > 0) return [c[0] + 0.5 + dx * Math.min(f, 1), c[1] + 0.5 + dz * Math.min(f, 1)];
      }
    }
    return [c[0] + 0.5, c[1] + 0.5];
  }

  function lastShot(launcher, tick, within) {
    const list = shotsByLauncher.get(launcher);
    if (!list) return null;
    const i = bisectRight(list.ticks, tick) - 1;
    if (i < 0) return null;
    const s = shots[list[i]];
    return within === undefined || tick - s.tick <= within ? s : null;
  }

  function nextDecision(tick, pawn) {
    const ticks = pawn !== null && pawnById.has(pawn) ? pawnById.get(pawn).decisionTicks : decisionTicks;
    const i = bisectRight(ticks, tick);
    return i < ticks.length ? ticks[i] : null;
  }

  function previousDecision(tick, pawn) {
    const ticks = pawn !== null && pawnById.has(pawn) ? pawnById.get(pawn).decisionTicks : decisionTicks;
    const i = bisectLeft(ticks, tick) - 1;
    return i >= 0 ? ticks[i] : null;
  }

  return {
    view,
    combatExtended: !!ce,
    first,
    last,
    recent,
    castTicks,
    things,
    thingById,
    pawns,
    pawnById,
    shots,
    explosions,
    blasts,
    melee,
    beams,
    fires,
    turrets,
    shields,
    flights,
    effects,
    abilities,
    damage,
    damageTicks,
    rewards,
    markers,
    decisions,
    stateAt,
    flightAt,
    fireSizeAt,
    projectileAt,
    pawnDrawPos,
    lastShot,
    nextDecision,
    previousDecision,
  };
}

// docs/formats.md: option = target slot * verb slots + verb slot; enemy rows 0 to 15, structure rows 16 to 31, cell
// target rows 32 to 39. Vanilla uses primary and melee. Combat Extended (odd schemas from 3) uses aimed shot,
// snapshot, suppressive fire and melee.
function describeAttackOptionOf(actionSchema, argument) {
  const combatExtended = actionSchema >= 3 && actionSchema % 2 === 1;
  const verbs = combatExtended ? ['aimed shot', 'snapshot', 'suppressive fire', 'melee'] : ['primary', 'melee'];
  const slot = Math.floor(argument / verbs.length), verb = verbs[argument % verbs.length];
  const families = [['enemy', 0, 16], ['structure', 16, 32], ['cell target', 32, 40]];
  for (const [name, lo, hi] of families) if (slot >= lo && slot < hi) return `${name} row ${slot - lo}, ${verb}`;
  return `option ${argument}`;
}

// An option of action schemas 1 and 2 (rwsim-obs-schema-1 and -2).
function describeAttackOption(argument) {
  return describeAttackOptionOf(2, argument);
}

// ---------------------------------------------------------------- player

function startViewer(view) {
  const model = createModel(view);
  const S = view.strings;
  const TAGS = view.enums.reward_tags;
  const W = view.map.width, H = view.map.height;
  const $ = (id) => document.getElementById(id);
  const canvas = $('map'), ctx = canvas.getContext('2d');
  const strip = $('strip'), sctx = strip.getContext('2d');
  const scheme = window.matchMedia('(prefers-color-scheme: dark)');
  const LAYERS = [
    ['intents', 'Intents', true],
    ['aim', 'Aim lines', true],
    ['crossfire', 'Crossfire', true],
    ['turrets', 'Turret ranges', false],
    ['tracers', 'Tracers', true],
    ['labels', 'Labels', false],
    ['roofs', 'Roofs', true],
    ['flags', 'Structure flags', true],
    ['paths', 'Destinations', true],
  ];
  const SPEEDS = [1, 2, 5, 10, 20, 30, 60];
  const ui = {
    tick: model.first,
    time: model.first,
    playing: false,
    speed: 10,
    selected: null,
    follow: false,
    layers: Object.fromEntries(LAYERS.map(([k, , on]) => [k, on])),
    hover: null,
    mouse: null,
    cam: { x: W / 2, z: H / 2, scale: 10 },
    drag: null,
    theme: null,
    colors: null,
    teams: null,
    terrain: null,
    roofs: null,
    stripBase: null,
    lastPanel: -1,
    lastFrame: null,
    rewardFilter: 'all',
    afterDraw: null,
  };

  // Theme.
  function applyTheme() {
    ui.theme = scheme.matches ? 'dark' : 'light';
    ui.colors = view.ce ? { ...view.theme.themes[ui.theme], ...view.ce.themes[ui.theme] } : view.theme.themes[ui.theme];
    ui.teams = view.theme.teams[ui.theme];
    buildTerrain();
    buildStrip();
    draw();
  }
  function teamColor(team) {
    return team === null || team === undefined ? ui.colors.neutral : ui.teams[team % ui.teams.length];
  }
  function rgb(c, f) {
    return `rgb(${Math.round(c[0] * f)},${Math.round(c[1] * f)},${Math.round(c[2] * f)})`;
  }

  function decodeRuns(runs) {
    const out = new Int32Array(W * H);
    let k = 0;
    for (let i = 0; i < runs.length; i += 2) out.fill(runs[i + 1], k, k += runs[i]);
    return out;
  }
  const terrainCells = decodeRuns(view.map.terrain), roofCells = decodeRuns(view.map.roofs);

  function buildTerrain() {
    const shade = ui.colors.terrain_shade;
    const img = new ImageData(W, H);
    const roofImg = new ImageData(W, H);
    for (let z = 0; z < H; z++) {
      for (let x = 0; x < W; x++) {
        const cell = z * W + x, row = H - 1 - z, o = (row * W + x) * 4;
        const c = view.map.terrain_facts[terrainCells[cell]].color;
        img.data[o] = c[0] * shade;
        img.data[o + 1] = c[1] * shade;
        img.data[o + 2] = c[2] * shade;
        img.data[o + 3] = 255;
        if (roofCells[cell] >= 0) roofImg.data[o + 3] = 255;
      }
    }
    ui.terrain = document.createElement('canvas');
    ui.terrain.width = W;
    ui.terrain.height = H;
    ui.terrain.getContext('2d').putImageData(img, 0, 0);
    ui.roofs = document.createElement('canvas');
    ui.roofs.width = W;
    ui.roofs.height = H;
    const rctx = ui.roofs.getContext('2d');
    rctx.putImageData(roofImg, 0, 0);
    rctx.globalCompositeOperation = 'source-in';
    rctx.fillStyle = ui.colors.roof;
    rctx.fillRect(0, 0, W, H);
  }

  // Camera: world (x, z) with z north to screen pixels.
  function sx(x) {
    return (x - ui.cam.x) * ui.cam.scale + canvas.clientWidth / 2;
  }
  function sy(z) {
    return (ui.cam.z - z) * ui.cam.scale + canvas.clientHeight / 2;
  }
  function wx(px) {
    return (px - canvas.clientWidth / 2) / ui.cam.scale + ui.cam.x;
  }
  function wz(py) {
    return ui.cam.z - (py - canvas.clientHeight / 2) / ui.cam.scale;
  }
  function fit() {
    const w = canvas.clientWidth, h = canvas.clientHeight;
    ui.cam = { x: W / 2, z: H / 2, scale: Math.max(1, Math.min(w / W, h / H) * 0.97) };
  }
  function resize() {
    const dpr = window.devicePixelRatio || 1;
    for (const c of [canvas, strip]) {
      c.width = Math.max(1, Math.round(c.clientWidth * dpr));
      c.height = Math.max(1, Math.round(c.clientHeight * dpr));
      c.getContext('2d').setTransform(dpr, 0, 0, dpr, 0, 0);
    }
    buildStrip();
    draw();
  }

  // Positions of things and pawns in world units (cell centers at + 0.5).
  function thingCenter(t) {
    return [(t.rect[0] + t.rect[2] + 1) / 2, (t.rect[1] + t.rect[3] + 1) / 2];
  }
  function positionOf(id, st, t) {
    const p = model.pawnById.get(id);
    if (p) return model.pawnDrawPos(p, t);
    const ts = st.things.get(id);
    return ts ? thingCenter(ts) : null;
  }
  // Where a recorded target is drawn: a cell's center, a thing's position; null for none or a thing not drawn.
  function targetPos(target, st, t) {
    if (isCell(target)) return [target[0] + 0.5, target[1] + 0.5];
    return target >= 0 ? positionOf(target, st, t) : null;
  }
  function describeTarget(target) {
    if (isCell(target)) return `cell (${target[0]}, ${target[1]})`;
    return target >= 0 ? labelOf(target) : 'none';
  }
  function labelOf(id) {
    const p = model.pawnById.get(id);
    if (p) {
      const thing = model.thingById.get(id);
      const kind = thing && thing.kind ? (view.kind_labels[thing.kind] || thing.kind) : 'pawn';
      return `#${id} ${kind}`;
    }
    const t = model.thingById.get(id);
    return t ? `#${id} ${t.fact.label}` : `#${id}`;
  }
  function swatch(team) {
    return `<span class="swatch" style="background:${teamColor(team)}"></span>`;
  }
  function esc(s) {
    return String(s).replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' })[c]);
  }
  function describeIntent(intent) {
    if (!intent) return 'none';
    if (intent.kind === 'move') return `move to (${intent.x}, ${intent.z})`;
    if (intent.kind === 'man_turret') return `man ${labelOf(intent.target)}`;
    if (intent.kind === 'attack') {
      const verb = intent.melee ? 'melee' : 'primary';
      return intent.target >= 0
        ? `attack ${labelOf(intent.target)} (${verb})`
        : `attack cell (${intent.x}, ${intent.z}) (${verb})`;
    }
    return intent.kind === 'native' ? "native (the game's AI)" : intent.kind;
  }
  function describeCandidate(c) {
    const others = c.generators.filter((g) => g !== c.generator);
    return `${c.generator}${others.length ? '; also ' + others.join(', ') : ''}`;
  }
  function describeAction(d) {
    if (!d.action) return d.policy ? 'policy (no answer)' : 'bot';
    const a = d.action;
    if (a.kind === 'move') {
      const c = d.candidate;
      return `policy: move to candidate row ${a.argument}` +
        (c ? ` (${c.cell[0]}, ${c.cell[1]}), ${describeCandidate(c)}` : '');
    }
    if (a.kind === 'attack') {
      return `policy: attack option ${a.argument} (${describeAttackOptionOf(view.meta.action_schema, a.argument)})`;
    }
    if (a.kind === 'use_ability' && d.use) return `policy: use ability row ${a.argument}, ${describeUse(d.use)}`;
    return `policy: ${a.kind}`;
  }
  // A Use ability's use: the ability or pack by its label (a field tend's medicine, a weapon order's weapon; none for
  // a field tend without medicine, a beat or a carry), on its target, to its destination.
  function describeUse(use) {
    const label = use.def && use.def !== use.usable ? ` ${view.labels.uses[use.def] || use.def}` : '';
    const target = use.target === -1 ? '' : ` on ${describeTarget(use.target)}`;
    const destination = use.destination === -1 ? '' : ` to ${describeTarget(use.destination)}`;
    return `${use.usable}${label}${target}${destination}`;
  }
  function describeCast(cast) {
    const target = cast.target === -1 || cast.target === cast.caster ? '' : ` on ${describeTarget(cast.target)}`;
    const destination = cast.destination === -1 || cast.destination === cast.target
      ? ''
      : ` to ${describeTarget(cast.destination)}`;
    return `${abilityLabel(cast.ability)}${target}${destination}`;
  }
  function hediffLabel(name) {
    return view.labels.hediffs[name] || name;
  }
  function tagText(tags) {
    return TAGS.filter((_, i) => tags & (1 << i)).join(', ');
  }
  function seconds(ticks) {
    return (ticks / 60).toFixed(1) + ' s';
  }

  // ------------------------------------------------------------ drawing

  function line(x1, z1, x2, z2) {
    ctx.beginPath();
    ctx.moveTo(sx(x1), sy(z1));
    ctx.lineTo(sx(x2), sy(z2));
    ctx.stroke();
  }
  function circle(x, z, r) {
    ctx.beginPath();
    ctx.arc(sx(x), sy(z), r * ui.cam.scale, 0, Math.PI * 2);
  }
  function rectCells(rect, inset) {
    const s = ui.cam.scale;
    ctx.beginPath();
    ctx.rect(
      sx(rect[0] + inset),
      sy(rect[3] + 1 - inset),
      (rect[2] - rect[0] + 1 - 2 * inset) * s,
      (rect[3] - rect[1] + 1 - 2 * inset) * s,
    );
  }
  function arrow(x1, z1, x2, z2, color, dashed) {
    const s = ui.cam.scale;
    ctx.strokeStyle = color;
    ctx.fillStyle = color;
    ctx.lineWidth = Math.max(1.2, s * 0.07);
    ctx.setLineDash(dashed ? [s * 0.3, s * 0.2] : []);
    line(x1, z1, x2, z2);
    ctx.setLineDash([]);
    const a = Math.atan2(-(z2 - z1), x2 - x1), hx = sx(x2), hy = sy(z2), l = Math.max(6, s * 0.35);
    ctx.beginPath();
    ctx.moveTo(hx, hy);
    ctx.lineTo(hx - l * Math.cos(a - 0.4), hy - l * Math.sin(a - 0.4));
    ctx.lineTo(hx - l * Math.cos(a + 0.4), hy - l * Math.sin(a + 0.4));
    ctx.closePath();
    ctx.fill();
  }
  function text(str, x, z, color, size, align) {
    ctx.fillStyle = color;
    ctx.font = `${size}px system-ui, sans-serif`;
    ctx.textAlign = align || 'center';
    ctx.textBaseline = 'middle';
    ctx.fillText(str, sx(x), sy(z));
  }
  function hpColor(f) {
    return f > 0.5 ? ui.colors.hp_good : f > 0.25 ? ui.colors.flash : ui.colors.hp_bad;
  }
  // A stance or turret ring of radius r pixels around (x, y) screen: a warmup fills clockwise as its recorded ticks
  // run out, a cooldown empties.
  function timerRing(x, y, r, kind, left, total) {
    const s = ui.cam.scale;
    const done = total > 0 ? Math.min(1, Math.max(0, 1 - left / total)) : 0.5;
    const frac = kind === 'warmup' ? done : 1 - done;
    ctx.strokeStyle = kind === 'warmup' ? ui.colors.aim : ui.colors.cooldown;
    ctx.lineWidth = Math.max(1.5, s * 0.1);
    ctx.beginPath();
    ctx.arc(x, y, r, -Math.PI / 2, -Math.PI / 2 + frac * Math.PI * 2);
    ctx.stroke();
  }
  // A stun: short spikes around (x, y) screen.
  function stunMark(x, y, r) {
    const s = ui.cam.scale;
    ctx.strokeStyle = ui.colors.stun;
    ctx.lineWidth = Math.max(1.2, s * 0.06);
    ctx.beginPath();
    for (let i = 0; i < 8; i++) {
      const a = i * Math.PI / 4;
      ctx.moveTo(x + Math.cos(a) * r * 1.15, y + Math.sin(a) * r * 1.15);
      ctx.lineTo(x + Math.cos(a) * r * 1.55, y + Math.sin(a) * r * 1.55);
    }
    ctx.stroke();
  }

  // Participants are drawn from their tracks; any other pawn (and a corpse) where its record puts it.
  const DRAW_ORDER = {
    ethereal: 0,
    plant: 0,
    item: 1,
    corpse: 1,
    tree: 2,
    cover: 3,
    projector: 3,
    building: 4,
    wall: 5,
    rock: 5,
    door: 6,
    turret: 7,
    pawn: 8,
  };
  const orderedThings = model.things.filter((t) => !model.pawnById.has(t.id))
    .sort((a, b) => DRAW_ORDER[a.fact.cls] - DRAW_ORDER[b.fact.cls] || a.id - b.id);

  function drawThings(st, t) {
    const s = ui.cam.scale, c = ui.colors;
    for (const thing of orderedThings) {
      const ts = st.things.get(thing.id), f = thing.fact;
      const color = f.color ? rgb(f.color, c.stuff_shade) : c.wall;
      // An ethereal thing (a jump's flyer, the skipshield) is drawn as its flight or its bubble.
      if (f.cls === 'ethereal') continue;
      if (!ts.spawned) {
        // A raised rock that fell leaves nothing behind.
        if (f.cls === 'rock') continue;
        if (thing.type === 'building' && bisectRight(thing.present.t, st.tick) > 1) {
          ctx.strokeStyle = c.destroyed;
          ctx.lineWidth = Math.max(1, s * 0.06);
          ctx.setLineDash([s * 0.15, s * 0.12]);
          rectCells(ts.rect, 0.1);
          ctx.stroke();
          ctx.setLineDash([]);
          line(ts.rect[0] + 0.2, ts.rect[1] + 0.2, ts.rect[2] + 0.8, ts.rect[3] + 0.8);
        }
        continue;
      }
      ctx.lineWidth = Math.max(1, s * 0.05);
      ctx.strokeStyle = c.outline;
      if (f.cls === 'wall') {
        ctx.fillStyle = color;
        rectCells(ts.rect, 0);
        ctx.fill();
        if (s >= 16) {
          ctx.strokeStyle = c.outline;
          ctx.lineWidth = 1;
          rectCells(ts.rect, 0.02);
          ctx.stroke();
        }
      } else if (f.cls === 'door') {
        ctx.fillStyle = color;
        if (st.doors.get(thing.id)) {
          // An open door's leaves slide into the walls beside it.
          const x = sx(ts.x), y = sy(ts.z + 1), leaf = s * 0.18;
          if (wallAt(ts.x, ts.z + 1) || wallAt(ts.x, ts.z - 1)) {
            ctx.fillRect(x, y, s, leaf);
            ctx.fillRect(x, y + s - leaf, s, leaf);
          } else {
            ctx.fillRect(x, y, leaf, s);
            ctx.fillRect(x + s - leaf, y, leaf, s);
          }
          rectCells(ts.rect, 0.05);
          ctx.strokeStyle = teamColor(thing.team);
          ctx.lineWidth = Math.max(1, s * 0.06);
          ctx.setLineDash([s * 0.12, s * 0.1]);
          ctx.stroke();
          ctx.setLineDash([]);
        } else {
          rectCells(ts.rect, 0.04);
          ctx.fill();
          ctx.strokeStyle = teamColor(thing.team);
          ctx.lineWidth = Math.max(1.5, s * 0.12);
          ctx.stroke();
        }
      } else if (f.cls === 'rock') {
        // Raised rocks: rubble in the rock's color with a hatch, and a ring through the life left until it falls.
        ctx.fillStyle = color;
        rectCells(ts.rect, 0.03);
        ctx.fill();
        ctx.strokeStyle = c.outline;
        ctx.lineWidth = Math.max(1, s * 0.06);
        ctx.stroke();
        if (s >= 6) {
          ctx.lineWidth = Math.max(1, s * 0.04);
          for (const k of [0.3, 0.6]) line(ts.rect[0] + k, ts.rect[1] + 0.1, ts.rect[0] + 0.1, ts.rect[1] + k);
          line(ts.rect[0] + 0.9, ts.rect[1] + 0.4, ts.rect[0] + 0.4, ts.rect[1] + 0.9);
        }
        const life = rockLife(thing, st.tick);
        if (life && s >= 8) {
          ctx.strokeStyle = c.rock;
          ctx.lineWidth = Math.max(1.2, s * 0.08);
          ctx.beginPath();
          const [cx, cz] = thingCenter(ts);
          ctx.arc(sx(cx), sy(cz), s * 0.32, -Math.PI / 2, -Math.PI / 2 + Math.PI * 2 * life.left / life.total);
          ctx.stroke();
        }
      } else if (f.cls === 'projector') {
        // A shield projector: a small device in its owner's color; its bubble is drawn with the shields.
        const [cx, cz] = thingCenter(ts);
        ctx.fillStyle = teamColor(thing.team);
        ctx.beginPath();
        ctx.moveTo(sx(cx), sy(cz + 0.3));
        ctx.lineTo(sx(cx + 0.3), sy(cz));
        ctx.lineTo(sx(cx), sy(cz - 0.3));
        ctx.lineTo(sx(cx - 0.3), sy(cz));
        ctx.closePath();
        ctx.fill();
        ctx.stroke();
      } else if (f.cls === 'cover') {
        const inset = Math.max(0.08, (1 - f.fill) * 0.35);
        ctx.fillStyle = color;
        rectCells(ts.rect, inset);
        ctx.fill();
        ctx.stroke();
        if (s >= 8) {
          ctx.strokeStyle = c.outline;
          ctx.lineWidth = 1;
          line(ts.rect[0] + inset, ts.z + 0.5, ts.rect[2] + 1 - inset, ts.z + 0.5);
        }
      } else if (f.cls === 'item') {
        ctx.fillStyle = color;
        rectCells(ts.rect, f.fill > 0 ? 0.18 : 0.32);
        ctx.fill();
        ctx.stroke();
      } else if (f.cls === 'pawn') {
        ctx.fillStyle = teamColor(thing.team);
        circle(ts.x + 0.5, ts.z + 0.5, 0.3);
        ctx.fill();
        ctx.stroke();
      } else if (f.cls === 'corpse') {
        ctx.strokeStyle = c.dead;
        ctx.lineWidth = Math.max(1, s * 0.08);
        line(ts.x + 0.25, ts.z + 0.25, ts.x + 0.75, ts.z + 0.75);
        line(ts.x + 0.25, ts.z + 0.75, ts.x + 0.75, ts.z + 0.25);
      } else if (f.cls === 'tree' || f.cls === 'plant') {
        ctx.fillStyle = f.cls === 'tree' ? '#3f7d3a' : 'rgba(80,140,70,0.5)';
        circle(ts.x + 0.5, ts.z + 0.5, f.cls === 'tree' ? 0.38 : 0.18);
        ctx.fill();
      } else if (f.cls === 'turret') {
        // Its recorded state: an inactive turret (unpowered, dormant or waiting) is grey and crossed out, a
        // stunned one spiked; the barrel points at the current target, else at the last shot; the ring is the
        // burst warmup filling or the cooldown emptying.
        const tst = st.turrets.get(thing.id);
        ctx.fillStyle = color;
        rectCells(ts.rect, 0.12);
        ctx.fill();
        ctx.stroke();
        const [cx, cz] = thingCenter(ts), r = (ts.rect[2] - ts.rect[0] + 1) * 0.3;
        circle(cx, cz, r);
        ctx.fillStyle = !tst || tst.active ? teamColor(thing.team) : c.neutral;
        ctx.fill();
        ctx.stroke();
        const aim = tst ? targetPos(tst.target, st, t) : null;
        const shot = aim ? null : model.lastShot(thing.id, st.tick);
        const to = aim || (shot ? shot.destination : null);
        const dir = to ? Math.atan2(to[1] - cz, to[0] - cx) : Math.PI / 2;
        ctx.strokeStyle = c.outline;
        ctx.lineWidth = Math.max(2, s * 0.12);
        line(cx, cz, cx + Math.cos(dir) * r * 2, cz + Math.sin(dir) * r * 2);
        if (tst) {
          const ring = r * s + Math.max(2, s * 0.12);
          if (tst.warmup > 0) timerRing(sx(cx), sy(cz), ring, 'warmup', tst.warmup, tst.warmupTotal);
          else if (tst.cooldown > 0) timerRing(sx(cx), sy(cz), ring, 'cooldown', tst.cooldown, tst.cooldownTotal);
          if (!tst.active) {
            ctx.strokeStyle = c.destroyed;
            ctx.lineWidth = Math.max(1.5, s * 0.08);
            line(ts.rect[0] + 0.15, ts.rect[1] + 0.15, ts.rect[2] + 0.85, ts.rect[3] + 0.85);
          }
          if (tst.stunned) stunMark(sx(cx), sy(cz), r * s);
          if (tst.battery !== null && tst.batteryTotal > 0) {
            // A battery (a tactical turret's power cell): a bar under the turret through its ticks left.
            const w = (ts.rect[2] - ts.rect[0] + 1) * 0.8, frac = Math.max(0, tst.battery / tst.batteryTotal);
            ctx.fillStyle = 'rgba(0,0,0,0.55)';
            ctx.fillRect(sx(ts.rect[0] + 0.1), sy(ts.rect[1] + 0.02), w * s, Math.max(2, s * 0.1));
            ctx.fillStyle = frac > 0 ? c.battery : c.hp_bad;
            ctx.fillRect(sx(ts.rect[0] + 0.1), sy(ts.rect[1] + 0.02), w * s * frac, Math.max(2, s * 0.1));
          }
        }
      } else {
        ctx.fillStyle = color === c.wall ? c.neutral : color;
        rectCells(ts.rect, 0.06);
        ctx.fill();
        ctx.stroke();
        ctx.strokeStyle = teamColor(thing.team);
        ctx.lineWidth = Math.max(1, s * 0.06);
        rectCells(ts.rect, 0.12);
        ctx.stroke();
      }
      if (thing.embrasure) drawEmbrasure(ts);
      if (ui.layers.flags && s >= 5) drawFlags(ts, f);
      if (ts.hp >= 0 && thing.maxHp > 0 && ts.hp < thing.maxHp) {
        const frac = Math.max(0, ts.hp / thing.maxHp), w = (ts.rect[2] - ts.rect[0] + 1) * 0.9;
        ctx.fillStyle = 'rgba(0,0,0,0.55)';
        ctx.fillRect(sx(ts.rect[0] + 0.05), sy(ts.rect[1] + 0.16), w * s, Math.max(2, s * 0.11));
        ctx.fillStyle = hpColor(frac);
        ctx.fillRect(sx(ts.rect[0] + 0.05), sy(ts.rect[1] + 0.16), w * s * frac, Math.max(2, s * 0.11));
      }
    }
  }
  // A Combat Extended embrasure, drawn in the wall it stands in: a light firing slit along the wall's run (a wall
  // north or south of it runs the wall north to south) between two dark notches, the cover a crouching pawn fires
  // over.
  function drawEmbrasure(ts) {
    const s = ui.cam.scale, c = ui.colors, [cx, cz] = thingCenter(ts);
    const northSouth = wallAt(ts.x, ts.z + 1) || wallAt(ts.x, ts.z - 1);
    const [dx, dz] = northSouth ? [0, 0.36] : [0.36, 0];
    ctx.strokeStyle = c.embrasure;
    ctx.lineWidth = Math.max(1.5, s * 0.2);
    line(cx - dx, cz - dz, cx + dx, cz + dz);
    ctx.strokeStyle = c.outline;
    ctx.lineWidth = Math.max(1, s * 0.06);
    const [nx, nz] = northSouth ? [0.18, 0] : [0, 0.18];
    line(cx - dx - nx, cz - dz - nz, cx - dx + nx, cz - dz + nz);
    line(cx + dx - nx, cz + dz - nz, cx + dx + nx, cz + dz + nz);
  }
  const wallCells = new Set();
  model.things.forEach((t) => {
    if (t.fact.cls === 'wall') {
      for (let x = t.rect[0]; x <= t.rect[2]; x++) {
        for (let z = t.rect[1]; z <= t.rect[3]; z++) wallCells.add(z * W + x);
      }
    }
  });
  function wallAt(x, z) {
    return wallCells.has(z * W + x);
  }

  function drawFlags(ts, f) {
    const c = ui.colors;
    let x = ts.rect[2] + 0.8;
    const z = ts.rect[3] + 0.8;
    if (f.flags & (1 << TAGS.indexOf('power'))) {
      // A lightning bolt.
      ctx.fillStyle = c.power;
      ctx.beginPath();
      [[0.06, 0.2], [-0.1, -0.02], [0.0, -0.02], [-0.06, -0.2], [0.1, 0.04], [0.0, 0.04]]
        .forEach(([dx, dz], i) => (i ? ctx.lineTo : ctx.moveTo).call(ctx, sx(x + dx), sy(z + dz)));
      ctx.closePath();
      ctx.fill();
      x -= 0.4;
    }
    if (f.flags & (1 << TAGS.indexOf('explosive'))) {
      ctx.fillStyle = c.explosive;
      ctx.beginPath();
      ctx.moveTo(sx(x), sy(z + 0.18));
      ctx.lineTo(sx(x + 0.17), sy(z - 0.14));
      ctx.lineTo(sx(x - 0.17), sy(z - 0.14));
      ctx.closePath();
      ctx.fill();
      x -= 0.4;
    }
    if (f.flags & (1 << TAGS.indexOf('flammable')) && f.cls !== 'wall' && f.cls !== 'door') {
      ctx.fillStyle = c.flammable;
      circle(x, z, 0.08);
      ctx.fill();
    }
  }

  function drawTurretRange(ts) {
    const thing = ts.thing, f = thing.fact, [cx, cz] = thingCenter(ts), s = ui.cam.scale;
    ctx.strokeStyle = teamColor(thing.team);
    ctx.lineWidth = Math.max(1, s * 0.06);
    ctx.setLineDash([s * 0.4, s * 0.25]);
    circle(cx, cz, f.range);
    ctx.stroke();
    if (f.min_range > 0) {
      circle(cx, cz, f.min_range);
      ctx.stroke();
    }
    ctx.setLineDash([]);
    ctx.globalAlpha = 0.06;
    ctx.fillStyle = teamColor(thing.team);
    circle(cx, cz, f.range);
    ctx.fill();
    ctx.globalAlpha = 1;
  }

  // Each standing turret's current target, as a thin line in its team's color.
  function drawTurretTargets(st, t) {
    const s = ui.cam.scale;
    for (const [id, tst] of st.turrets) {
      const tp = targetPos(tst.target, st, t);
      if (!tp) continue;
      const ts = st.things.get(id), [cx, cz] = thingCenter(ts);
      ctx.strokeStyle = teamColor(ts.thing.team);
      ctx.globalAlpha = tst.active ? 0.8 : 0.35;
      ctx.lineWidth = Math.max(1, s * 0.05);
      ctx.setLineDash([s * 0.12, s * 0.12]);
      line(cx, cz, tp[0], tp[1]);
      ctx.setLineDash([]);
      ctx.globalAlpha = 1;
    }
  }

  function drawShots(st, t) {
    const s = ui.cam.scale, c = ui.colors;
    for (const shot of st.projectiles) {
      const p = model.projectileAt(shot, t);
      if (shot.kind === 'pellet' || shot.kind === 'fragment') {
        // A pellet of a multi-pellet round or a fragment a blast threw: a thin streak from where it started.
        ctx.strokeStyle = shot.kind === 'pellet' ? c.pellet : c.fragment;
        ctx.lineWidth = Math.max(1, s * 0.05);
        line(shot.origin[0], shot.origin[1], p[0], p[1]);
        continue;
      }
      if (ui.layers.tracers) {
        ctx.strokeStyle = c.tracer;
        ctx.lineWidth = Math.max(1, s * 0.05);
        line(shot.origin[0], shot.origin[1], p[0], p[1]);
      }
      const back = model.projectileAt(shot, t - 1.5);
      ctx.strokeStyle = c.bullet;
      ctx.lineWidth = Math.max(2, s * 0.12);
      line(back[0], back[1], p[0], p[1]);
    }
    for (const shot of st.impacts) {
      const age = (t - shot.impact) / model.recent;
      ctx.globalAlpha = Math.max(0, 1 - age);
      if (shot.kind === 'pellet' || shot.kind === 'fragment') {
        // The spray stays a moment as fading streaks from where each started to where it stopped.
        ctx.strokeStyle = shot.kind === 'pellet' ? c.pellet : c.fragment;
        ctx.lineWidth = Math.max(1, s * 0.04);
        line(shot.origin[0], shot.origin[1], shot.impactCell[0] + 0.5, shot.impactCell[1] + 0.5);
        ctx.globalAlpha = 1;
        continue;
      }
      ctx.strokeStyle = c.impact;
      ctx.lineWidth = Math.max(1, s * 0.07);
      const [x, z] = [shot.impactCell[0] + 0.5, shot.impactCell[1] + 0.5], r = 0.18;
      line(x - r, z - r, x + r, z + r);
      line(x - r, z + r, x + r, z - r);
      ctx.globalAlpha = 1;
    }
    for (const shot of st.projectiles.concat(st.impacts)) {
      if (shot.kind === 'fragment') continue;
      if (t - shot.tick < 4) {
        ctx.globalAlpha = 1 - (t - shot.tick) / 4;
        ctx.fillStyle = c.flash;
        circle(shot.origin[0], shot.origin[1], 0.32);
        ctx.fill();
        ctx.globalAlpha = 1;
      }
    }
    // The cells each blast affected, filled as they were hit, then the explosion's radius as a fading ring.
    for (const b of st.blasts) {
      const age = Math.min(1, (t - b.tick) / model.recent);
      ctx.globalAlpha = 0.55 * (1 - age);
      ctx.fillStyle = c.explosion;
      for (const cell of b.cells) {
        rectCells([cell[0], cell[1], cell[0], cell[1]], 0.04);
        ctx.fill();
      }
      ctx.globalAlpha = 1;
    }
    for (const e of st.explosions) {
      const age = Math.min(1, (t - e.tick) / model.recent), x = e.cell[0] + 0.5, z = e.cell[1] + 0.5;
      ctx.globalAlpha = 1 - age;
      ctx.strokeStyle = c.explosion;
      ctx.lineWidth = Math.max(1.5, s * 0.1);
      circle(x, z, e.radius * (0.6 + 0.4 * age));
      ctx.stroke();
      ctx.globalAlpha = 1;
    }
    // Beam shots: from the shot line's source to the cell hit, else toward the target.
    for (const b of st.beams) {
      if (t - b.tick > 8) continue;
      const to = targetPos(b.hit !== -1 ? b.hit : b.target, st, t);
      if (!to) continue;
      ctx.globalAlpha = 1 - (t - b.tick) / 8;
      ctx.strokeStyle = c.beam;
      ctx.lineWidth = Math.max(2, s * 0.14);
      line(b.source[0] + 0.5, b.source[1] + 0.5, to[0], to[1]);
      ctx.globalAlpha = 1;
    }
  }

  // Melee blows of the last 20 ticks: a hit is a red slash on its target, a miss a grey ring, a dodge a violet arc
  // the target slips past, each joined to the attacker.
  function drawMelee(st, t) {
    const s = ui.cam.scale, c = ui.colors;
    for (const m of st.melee) {
      if (t - m.tick > 20) continue;
      const from = positionOf(m.attacker, st, t), to = positionOf(m.target, st, t);
      if (!from || !to) continue;
      const color = m.result === 'hit' ? c.hp_bad : m.result === 'dodge' ? c.dodge : c.muted;
      ctx.globalAlpha = 1 - (t - m.tick) / 20;
      ctx.strokeStyle = color;
      ctx.lineWidth = Math.max(1.5, s * 0.08);
      ctx.setLineDash(m.result === 'hit' ? [] : [s * 0.1, s * 0.1]);
      line(from[0], from[1], to[0], to[1]);
      ctx.setLineDash([]);
      ctx.lineWidth = Math.max(2, s * 0.12);
      if (m.result === 'hit') {
        // Over a pawn of the slash's own color: an outline under it.
        ctx.strokeStyle = c.panel;
        ctx.lineWidth = Math.max(4, s * 0.22);
        line(to[0] - 0.3, to[1] + 0.3, to[0] + 0.3, to[1] - 0.3);
        ctx.strokeStyle = color;
        ctx.lineWidth = Math.max(2, s * 0.12);
        line(to[0] - 0.3, to[1] + 0.3, to[0] + 0.3, to[1] - 0.3);
      } else if (m.result === 'miss') {
        circle(to[0], to[1], 0.42);
        ctx.stroke();
      } else {
        ctx.beginPath();
        ctx.arc(sx(to[0]), sy(to[1]), s * 0.5, -Math.PI * 0.9, -Math.PI * 0.1);
        ctx.stroke();
      }
      if (s >= 12 && m.result !== 'hit') text(m.result, to[0], to[1] + 0.75, color, Math.max(9, s * 0.32));
      ctx.globalAlpha = 1;
    }
  }

  function drawFires(st, t, attachedOnly) {
    const c = ui.colors;
    for (const f of st.fires) {
      if ((f.attached >= 0) !== attachedOnly) continue;
      const pos = f.attached >= 0 ? positionOf(f.attached, st, t) : [f.cell[0] + 0.5, f.cell[1] + 0.5];
      if (!pos) continue;
      const flicker = 0.85 + 0.15 * Math.sin((t + f.id * 7) * 0.9), size = model.fireSizeAt(f, st.tick);
      ctx.fillStyle = c.fire;
      ctx.globalAlpha = 0.85;
      circle(pos[0], pos[1] + (attachedOnly ? 0.25 : 0), (0.18 + 0.3 * Math.min(1, size)) * flicker);
      ctx.fill();
      ctx.globalAlpha = 1;
    }
  }

  // Each standing pawn's current target: its attack intent's thing, else the thing its warmup or cooldown aims at
  // (the recorded stance target).
  function currentTarget(ps) {
    if (ps.intent && ps.intent.kind === 'attack' && ps.intent.target >= 0) return ps.intent.target;
    if (ps.stance !== 'mobile' && !isCell(ps.aim) && ps.aim >= 0) return ps.aim;
    return -1;
  }

  function drawCrossfire(st, t) {
    const groups = new Map(), s = ui.cam.scale, c = ui.colors;
    for (const ps of st.pawns.values()) {
      if (!ps || !ps.spawned || ps.dead || ps.downed) continue;
      const target = currentTarget(ps);
      if (target < 0) continue;
      const key = ps.pawn.team + ':' + target;
      if (!groups.has(key)) groups.set(key, { target, team: ps.pawn.team, from: [] });
      groups.get(key).from.push(ps);
    }
    for (const g of groups.values()) {
      if (g.from.length < 2) continue;
      const tp = positionOf(g.target, st, t);
      if (!tp) continue;
      const bearings = [];
      ctx.strokeStyle = c.crossfire;
      ctx.lineWidth = Math.max(1.5, s * 0.08);
      ctx.globalAlpha = 0.7;
      for (const ps of g.from) {
        const p = model.pawnDrawPos(ps.pawn, t);
        line(p[0], p[1], tp[0], tp[1]);
        bearings.push(Math.atan2(p[1] - tp[1], p[0] - tp[0]));
      }
      ctx.globalAlpha = 1;
      let best = 0, ba = 0, bb = 0;
      for (let i = 0; i < bearings.length; i++) {
        for (let j = i + 1; j < bearings.length; j++) {
          let d = Math.abs(bearings[i] - bearings[j]);
          if (d > Math.PI) d = 2 * Math.PI - d;
          if (d > best) {
            best = d;
            ba = bearings[i];
            bb = bearings[j];
          }
        }
      }
      let from = Math.min(ba, bb), to = Math.max(ba, bb);
      if (to - from > Math.PI) {
        const tmp = from;
        from = to;
        to = tmp + 2 * Math.PI;
      }
      ctx.beginPath();
      ctx.arc(sx(tp[0]), sy(tp[1]), s * 1.3, -to, -from);
      ctx.stroke();
      const mid = (from + to) / 2;
      text(
        `${Math.round(best * 180 / Math.PI)}°`,
        tp[0] + Math.cos(mid) * 1.9,
        tp[1] + Math.sin(mid) * 1.9,
        c.crossfire,
        Math.max(10, s * 0.45),
      );
    }
  }

  // The pawn's intent (a Move's cell dashed, an Attack's target solid, red for melee, z for Idle), then on the paths
  // layer where its pather goes (thin dashed) and its job's target thing (dotted), for every pawn; the candidate row
  // a policy's Move picked is boxed and labelled with its row and generator.
  function drawIntent(ps, st, t, p) {
    const intent = ps.intent, color = teamColor(ps.pawn.team), s = ui.cam.scale, c = ui.colors;
    if (ps.dead || !ps.spawned) return;
    const moveCell = intent && intent.kind === 'move' ? [intent.x, intent.z] : null;
    if (ui.layers.intents && intent) {
      if (moveCell && (moveCell[0] !== ps.cell[0] || moveCell[1] !== ps.cell[1])) {
        arrow(p[0], p[1], moveCell[0] + 0.5, moveCell[1] + 0.5, color, true);
      } else if (intent.kind === 'attack') {
        const tp = intent.target >= 0 ? positionOf(intent.target, st, t) : [intent.x + 0.5, intent.z + 0.5];
        if (tp) arrow(p[0], p[1], tp[0], tp[1], intent.melee ? c.hp_bad : color, false);
      } else if (intent.kind === 'idle' && s >= 8) {
        text('z', p[0] + 0.45, p[1] + 0.45, c.muted, Math.max(9, s * 0.4));
      }
    }
    if (ui.layers.paths) {
      const dest = ps.destination;
      const sameAsMove = moveCell && isCell(dest) && dest[0] === moveCell[0] && dest[1] === moveCell[1];
      const dp = sameAsMove ? null : targetPos(dest, st, t);
      if (dp) {
        ctx.globalAlpha = 0.7;
        ctx.lineWidth = Math.max(1, s * 0.05);
        ctx.strokeStyle = color;
        ctx.setLineDash([s * 0.15, s * 0.15]);
        line(p[0], p[1], dp[0], dp[1]);
        ctx.setLineDash([]);
        circle(dp[0], dp[1], 0.18);
        ctx.stroke();
        ctx.globalAlpha = 1;
      }
      const job = ps.jobTarget;
      const attacking = intent && intent.kind === 'attack' && intent.target === job;
      const aimed = ps.stance === 'warmup' && ps.aim === job;
      if (!isCell(job) && job >= 0 && job !== ps.id && job !== dest && !attacking && !aimed) {
        const jp = positionOf(job, st, t);
        if (jp) {
          ctx.globalAlpha = 0.65;
          ctx.strokeStyle = color;
          ctx.lineWidth = Math.max(1, s * 0.05);
          ctx.setLineDash([s * 0.04, s * 0.12]);
          line(p[0], p[1], jp[0], jp[1]);
          ctx.setLineDash([]);
          ctx.globalAlpha = 1;
        }
      }
    }
    const d = ps.decision;
    if (ui.layers.intents && d && d.action && d.intent && intent && sameIntent(d.intent, intent) && s >= 6) {
      ctx.strokeStyle = c.pick;
      ctx.lineWidth = Math.max(1.2, s * 0.07);
      if (d.action.kind === 'move') {
        const cell = d.candidate ? d.candidate.cell : [d.intent.x, d.intent.z];
        rectCells([cell[0], cell[1], cell[0], cell[1]], 0.08);
        ctx.stroke();
        if (s >= 10) {
          const label = `#${d.action.argument}` + (d.candidate ? ` ${d.candidate.generator}` : '');
          text(label, cell[0] + 0.5, cell[1] + 1.25, c.pick, Math.max(9, s * 0.4));
        }
      } else if (d.action.kind === 'attack' && s >= 10) {
        const tp = d.intent.target >= 0 ? positionOf(d.intent.target, st, t) : [d.intent.x + 0.5, d.intent.z + 0.5];
        if (tp) text(`opt ${d.action.argument}`, tp[0], tp[1] + 0.95, c.pick, Math.max(9, s * 0.38));
      }
    }
  }
  function sameIntent(a, b) {
    return a.kind === b.kind && a.x === b.x && a.z === b.z && a.target === b.target && a.melee === b.melee;
  }

  // The warmup's aim line to the stance's recorded target.
  function drawAim(ps, st, t, p) {
    if (ps.stance !== 'warmup' || !ps.spawned || ps.dead) return;
    const tp = targetPos(ps.aim, st, t);
    if (!tp) return;
    const s = ui.cam.scale;
    ctx.strokeStyle = ui.colors.aim;
    ctx.lineWidth = Math.max(1, s * 0.05);
    ctx.setLineDash([s * 0.2, s * 0.15]);
    line(p[0], p[1], tp[0], tp[1]);
    ctx.setLineDash([]);
  }

  function drawPawn(ps, st, t) {
    const pawn = ps.pawn, s = ui.cam.scale, c = ui.colors, color = teamColor(pawn.team);
    // A dead pawn lies where its death event puts it, the cell the game lays its corpse on.
    const p = ps.death ? [ps.death.cell[0] + 0.5, ps.death.cell[1] + 0.5] : model.pawnDrawPos(pawn, t);
    const x = sx(p[0]), y = sy(p[1]), r = Math.max(3, s * 0.36);
    if (ps.dead) {
      ctx.strokeStyle = c.dead;
      ctx.lineWidth = Math.max(1.5, s * 0.1);
      const k = r * 0.7;
      ctx.beginPath();
      ctx.moveTo(x - k, y - k);
      ctx.lineTo(x + k, y + k);
      ctx.moveTo(x - k, y + k);
      ctx.lineTo(x + k, y - k);
      ctx.stroke();
      ctx.strokeStyle = color;
      ctx.lineWidth = Math.max(1, s * 0.05);
      ctx.beginPath();
      ctx.arc(x, y, r * 0.8, 0, 7);
      ctx.stroke();
      return;
    }
    if (ps.downed) {
      ctx.fillStyle = color;
      ctx.globalAlpha = 0.6;
      ctx.beginPath();
      ctx.ellipse(x, y + r * 0.25, r, r * 0.5, 0, 0, 7);
      ctx.fill();
      ctx.globalAlpha = 1;
      ctx.strokeStyle = c.outline;
      ctx.lineWidth = 1;
      ctx.stroke();
      if (s >= 8) text('D', p[0], p[1] - 0.05, c.text, Math.max(8, s * 0.32));
    } else {
      // A psychologically invisible pawn shows as a translucent shimmer.
      ctx.globalAlpha = ps.invisible ? 0.35 : 1;
      ctx.fillStyle = color;
      ctx.beginPath();
      ctx.arc(x, y, r, 0, 7);
      ctx.fill();
      ctx.strokeStyle = c.outline;
      ctx.lineWidth = Math.max(1, s * 0.05);
      ctx.stroke();
      ctx.globalAlpha = 1;
      if (ps.invisible) {
        ctx.strokeStyle = c.shimmer;
        ctx.lineWidth = Math.max(1.5, s * 0.08);
        ctx.setLineDash([s * 0.12, s * 0.12]);
        ctx.lineDashOffset = -t * 0.4;
        ctx.beginPath();
        ctx.arc(x, y, r + Math.max(2, s * 0.12), 0, 7);
        ctx.stroke();
        ctx.setLineDash([]);
        ctx.lineDashOffset = 0;
      }
      const a = [Math.PI / 2, 0, -Math.PI / 2, Math.PI][ps.rot];
      ctx.strokeStyle = c.panel;
      ctx.lineWidth = Math.max(1.5, s * 0.09);
      ctx.beginPath();
      ctx.moveTo(x, y);
      ctx.lineTo(x + Math.cos(a) * r, y - Math.sin(a) * r);
      ctx.stroke();
    }
    // Stance: a warmup fills a ring clockwise as its recorded ticks run out; a cooldown empties one. A burst
    // shows its shots left beside the ring.
    if (ps.stance !== 'mobile') {
      timerRing(x, y, r + Math.max(2, s * 0.1), ps.stance, ps.stanceTicks, ps.stanceTotal);
      if (ps.burst > 0 && s >= 10) text(`x${ps.burst}`, p[0] + 0.62, p[1] - 0.5, c.aim, Math.max(8, s * 0.3));
    }
    // A stun spikes the pawn; a stagger slows it, an arc under it.
    if (ps.stun > 0) {
      stunMark(x, y, r);
      if (s >= 12) text('stun', p[0], p[1] - 0.95, c.stun, Math.max(9, s * 0.3));
    }
    if (ps.stagger > 0) {
      ctx.strokeStyle = c.stagger;
      ctx.lineWidth = Math.max(1.5, s * 0.1);
      ctx.setLineDash([s * 0.08, s * 0.06]);
      ctx.beginPath();
      ctx.arc(x, y, r + Math.max(4, s * 0.2), Math.PI * 0.15, Math.PI * 0.85);
      ctx.stroke();
      ctx.setLineDash([]);
    }
    if (ps.health < 1) {
      const w = r * 2, h = Math.max(2, s * 0.1);
      ctx.fillStyle = 'rgba(0,0,0,0.55)';
      ctx.fillRect(x - r, y + r + 3, w, h);
      ctx.fillStyle = hpColor(ps.health);
      ctx.fillRect(x - r, y + r + 3, w * Math.max(0, ps.health), h);
    }
    if (ps.ce && !ps.downed) drawCeState(ps, p, x, y, r);
    if (pawn.participant.vip_value > 0) {
      ctx.strokeStyle = c.vip;
      ctx.lineWidth = Math.max(1.5, s * 0.08);
      ctx.setLineDash([3, 2]);
      ctx.beginPath();
      ctx.arc(x, y, r + Math.max(5, s * 0.25), 0, 7);
      ctx.stroke();
      ctx.setLineDash([]);
    }
    if (ps.mental) {
      ctx.strokeStyle = c.mental;
      ctx.lineWidth = Math.max(2, s * 0.1);
      ctx.beginPath();
      ctx.arc(x, y, r * 0.55, 0, 7);
      ctx.stroke();
      if (s >= 8) text(ps.mental, p[0], p[1] + 0.85, c.mental, Math.max(9, s * 0.34));
    }
    for (const sh of st.shotsFired) {
      if (sh.launcher === ps.id) {
        ctx.fillStyle = c.flash;
        ctx.beginPath();
        ctx.arc(x, y, r * 0.45, 0, 7);
        ctx.fill();
      }
    }
    if (ui.layers.labels && s >= 7) {
      const controller = pawn.participant.controller;
      const tag = controller === 'policy' ? 'P' : controller.startsWith('bot:') ? 'B' : 'V';
      text(`${tag}${ps.id}`, p[0], p[1] - 0.75, c.text, Math.max(9, s * 0.33));
    }
    if (!ps.downed) drawBadges(ps, st, p);
  }

  // The aim modes' tags (CombatExtended.AimMode).
  const MODE_TAGS = { aimed_shot: 'AIM', snapshot: 'SNAP', suppress_fire: 'SUPP' };
  // A standing pawn's Combat Extended state: the suppression bar above it, filled to ten times the threshold where
  // CompSuppressable.IsHunkering begins, with a mark at the threshold (rising, suppressed and hunkering in their
  // colors); the magazine bar under the health bar; the reload ring through JobDriver_Reload's wait; and the aim
  // mode's tag beside it while it aims, fires or cools down, and always when zoomed in.
  function drawCeState(ps, p, x, y, r) {
    const s = ui.cam.scale, c = ui.colors, ce = ps.ce, w = r * 2, h = Math.max(2, s * 0.09);
    if (ce.suppression > 0 || ce.suppressed) {
      const top = y - r - Math.max(4, s * 0.16) - h;
      ctx.fillStyle = 'rgba(0,0,0,0.55)';
      ctx.fillRect(x - r, top, w, h);
      ctx.fillStyle = ce.hunkered ? c.hunker : ce.suppressed ? c.suppressed : c.suppression;
      ctx.fillRect(x - r, top, w * Math.min(1, ce.suppression / 10), h);
      ctx.fillStyle = c.text;
      ctx.fillRect(x - r + w * 0.1, top - 1, 1, h + 2);
    }
    if (ce.magazineSize > 0) {
      const top = y + r + 3 + (ps.health < 1 ? Math.max(2, s * 0.1) + 1 : 0);
      ctx.fillStyle = 'rgba(0,0,0,0.45)';
      ctx.fillRect(x - r, top, w, h);
      ctx.fillStyle = ce.magazine > 0 ? c.magazine : c.hp_bad;
      ctx.fillRect(x - r, top, w * Math.max(0, ce.magazine) / ce.magazineSize, h);
    }
    if (ce.reloading) {
      const ring = r + Math.max(5, s * 0.26), done = ce.reloadTotal > 0 ? 1 - ce.reload / ce.reloadTotal : 1;
      ctx.strokeStyle = c.reload;
      ctx.lineWidth = Math.max(1.5, s * 0.08);
      ctx.beginPath();
      ctx.arc(x, y, ring, -Math.PI / 2, -Math.PI / 2 + Math.PI * 2 * Math.max(0.02, done));
      ctx.stroke();
      if (s >= 10) text('reload', p[0], p[1] - 1.05, c.reload, Math.max(8, s * 0.28));
    }
    const tag = MODE_TAGS[ce.aimMode];
    if (tag && (ps.stance !== 'mobile' || s >= 14) && s >= 7) {
      text(tag, p[0] + 0.72, p[1] + 0.42, c['mode_' + ce.aimMode], Math.max(8, s * 0.27));
    }
  }

  // Damage flashes its victim, or the pawn wearing a damaged apparel.
  function drawHits(st, t) {
    const s = ui.cam.scale;
    for (const d of st.damage) {
      if (t - d.tick > 8) continue;
      const pos = positionOf(d.wearer >= 0 ? d.wearer : d.victim, st, t);
      if (!pos) continue;
      ctx.globalAlpha = 1 - (t - d.tick) / 8;
      ctx.strokeStyle = ui.colors.hp_bad;
      ctx.lineWidth = Math.max(1.5, s * 0.1);
      circle(pos[0], pos[1], 0.5);
      ctx.stroke();
      ctx.globalAlpha = 1;
    }
  }

  // A raised rock's life: from its spawn to its recorded fall (its despawn), else its CompLifespan from its
  // spawn; null for a thing without a lifespan.
  function rockLife(thing, tick) {
    if (!thing.fact.lifespan) return null;
    const i = bisectRight(thing.present.t, tick) - 1;
    if (i < 0) return null;
    const spawn = thing.present.t[i];
    const fall = i + 1 < thing.present.t.length ? thing.present.t[i + 1] : spawn + thing.fact.lifespan;
    return {
      left: Math.max(0, fall - tick),
      total: Math.max(1, fall - spawn),
      fall,
      recorded: i + 1 < thing.present.t.length,
    };
  }

  const GAS_COLORS = { BlindSmoke: 'smoke', ToxGas: 'tox_gas', RotStink: 'rot_stink', DeadlifeDust: 'deadlife' };
  // Gas clouds: each cell shaded by its density (0 to 255).
  function drawGas(st) {
    const c = ui.colors;
    for (const [gas, cells] of st.gas) {
      ctx.fillStyle = c[GAS_COLORS[gas]];
      for (const [index, density] of cells) {
        ctx.globalAlpha = 0.12 + 0.58 * density / 255;
        rectCells([index % W, Math.floor(index / W), index % W, Math.floor(index / W)], 0);
        ctx.fill();
      }
    }
    ctx.globalAlpha = 1;
  }

  // Shield bubbles: a disc of the radius in the owner's color while active (a second inner ring when it stops
  // shots from inside too), a dashed grey ring while down; the hit points as an arc, the burnout as an outer arc
  // through the ticks left.
  function drawShields(st) {
    const s = ui.cam.scale, c = ui.colors;
    for (const [id, sh] of st.shields) {
      const ts = st.things.get(id), thing = ts.thing, [cx, cz] = thingCenter(ts);
      const color = thing.team !== null ? teamColor(thing.team) : c.shield;
      ctx.lineWidth = Math.max(1.5, s * 0.08);
      if (sh.active) {
        ctx.globalAlpha = 0.12;
        ctx.fillStyle = color;
        circle(cx, cz, sh.radius);
        ctx.fill();
        ctx.globalAlpha = 0.9;
        ctx.strokeStyle = color;
        circle(cx, cz, sh.radius);
        ctx.stroke();
        if (thing.fact.outgoing) {
          ctx.setLineDash([s * 0.2, s * 0.15]);
          circle(cx, cz, sh.radius - 0.25);
          ctx.stroke();
          ctx.setLineDash([]);
        }
      } else {
        ctx.globalAlpha = 0.8;
        ctx.strokeStyle = c.muted;
        ctx.setLineDash([s * 0.25, s * 0.25]);
        circle(cx, cz, sh.radius);
        ctx.stroke();
        ctx.setLineDash([]);
      }
      ctx.globalAlpha = 1;
      if (sh.maxHp > 0) {
        ctx.strokeStyle = hpColor(sh.hp / sh.maxHp);
        ctx.lineWidth = Math.max(2, s * 0.14);
        ctx.beginPath();
        ctx.arc(
          sx(cx),
          sy(cz),
          sh.radius * s,
          -Math.PI / 2,
          -Math.PI / 2 + Math.PI * 2 * Math.max(0, sh.hp / sh.maxHp),
        );
        ctx.stroke();
      }
      if (sh.expires !== null && sh.expiresTotal > 0) {
        ctx.strokeStyle = c.shield;
        ctx.lineWidth = Math.max(1, s * 0.05);
        ctx.beginPath();
        ctx.arc(
          sx(cx),
          sy(cz),
          sh.radius * s + Math.max(3, s * 0.2),
          -Math.PI / 2,
          -Math.PI / 2 + Math.PI * 2 * sh.expires / sh.expiresTotal,
        );
        ctx.stroke();
      }
      if (sh.disarmed > 0) stunMark(sx(cx), sy(cz), Math.max(3, s * 0.3));
      if (s >= 9) {
        const notes = [];
        if (sh.maxHp > 0) notes.push(`${sh.hp}/${sh.maxHp}`);
        if (sh.charging > 0) notes.push(`charging ${seconds(sh.charging)}`);
        if (sh.disarmed > 0) notes.push(`EMP ${seconds(sh.disarmed)}`);
        if (sh.expires !== null) notes.push(`burnout ${seconds(sh.expires)}`);
        if (notes.length) {
          text(notes.join(', '), cx, cz + sh.radius + 0.55, sh.active ? color : c.muted, Math.max(9, s * 0.38));
        }
      }
    }
  }

  // SimpleCurve.Evaluate over [x, y] points: straight segments, clamped at the ends.
  function evaluateCurve(points, x) {
    if (!points.length) return x;
    if (x <= points[0][0]) return points[0][1];
    for (let i = 1; i < points.length; i++) {
      const [x1, y1] = points[i];
      if (x <= x1) {
        const [x0, y0] = points[i - 1];
        return x1 === x0 ? y1 : y0 + (y1 - y0) * (x - x0) / (x1 - x0);
      }
    }
    return points[points.length - 1][1];
  }
  // PawnFlyer.RecomputePosition on the map plane for a flight's fraction: the ground point between its start and
  // the landing cell's centre by the progress curve, and the drawn point lifted north by heightFactor times
  // GenMath.InverseParabola(progress).
  function flightPose(f, record, fraction) {
    const facts = view.flyers[f.def];
    const progress = Math.min(1, Math.max(0, evaluateCurve(facts.progress, fraction)));
    const height = -4 * progress * (progress - 1);
    const dx = record.cell[0] + 0.5, dz = record.cell[1] + 0.5;
    const ground = [
      record.origin[0] + (dx - record.origin[0]) * progress,
      record.origin[1] + (dz - record.origin[1]) * progress,
    ];
    return { ground, drawn: [ground[0], ground[1] + facts.height_factor * height] };
  }
  // Jumps in flight: the arc to the landing cell (dashed), the landing ring, the pawn's shadow on the ground and
  // the pawn in the air.
  function drawFlights(st, t) {
    const s = ui.cam.scale, c = ui.colors;
    for (const fl of st.flights) {
      const f = fl.flight, record = fl.record;
      const fraction = Math.min(1, Math.max(0, (record.flying + t - record.tick) / record.ticks));
      const p = model.pawnById.get(f.pawn), color = p ? teamColor(p.team) : c.neutral;
      ctx.strokeStyle = color;
      ctx.lineWidth = Math.max(1, s * 0.05);
      ctx.setLineDash([s * 0.2, s * 0.15]);
      ctx.beginPath();
      for (let k = 0; k <= 24; k++) {
        const q = flightPose(f, record, k / 24).drawn;
        if (k) ctx.lineTo(sx(q[0]), sy(q[1]));
        else ctx.moveTo(sx(q[0]), sy(q[1]));
      }
      ctx.stroke();
      ctx.setLineDash([]);
      circle(record.cell[0] + 0.5, record.cell[1] + 0.5, 0.4);
      ctx.stroke();
      const pose = flightPose(f, record, fraction), r = Math.max(3, s * 0.36);
      ctx.fillStyle = 'rgba(0,0,0,0.3)';
      ctx.beginPath();
      ctx.ellipse(sx(pose.ground[0]), sy(pose.ground[1]), r * 0.8, r * 0.4, 0, 0, 7);
      ctx.fill();
      ctx.fillStyle = color;
      ctx.beginPath();
      ctx.arc(sx(pose.drawn[0]), sy(pose.drawn[1]), r, 0, 7);
      ctx.fill();
      ctx.strokeStyle = c.outline;
      ctx.lineWidth = Math.max(1, s * 0.05);
      ctx.stroke();
      if (s >= 10) {
        text(`jump ${Math.round(fraction * 100)}%`, pose.drawn[0], pose.drawn[1] + 0.75, color, Math.max(9, s * 0.32));
      }
    }
  }

  function abilityLabel(name) {
    return view.labels.abilities[name] || name;
  }
  // Where a cast's target stood before the cast: a participant's cell on the tick before, else the thing's.
  function castOrigin(cast) {
    if (isCell(cast.target) || cast.target < 0) return null;
    const p = model.pawnById.get(cast.target);
    if (p) {
      const cell = valueAt(p.pos, cast.tick - 1);
      return cell ? [cell[0] + 0.5, cell[1] + 0.5] : null;
    }
    const ts = stateFor(cast.tick - 1).things.get(cast.target);
    return ts ? thingCenter(ts) : null;
  }
  // Ability casts of the last cast_ticks ticks, fading: a burst at the caster, a line to the target with a ring on
  // it, and for a teleport (Skip and the chaos skips) the target's origin dashed, an arrow to where it landed.
  function drawCasts(st, t) {
    const s = ui.cam.scale, c = ui.colors;
    for (const cast of st.casts) {
      const age = (t - cast.tick) / model.castTicks;
      if (age > 1) continue;
      const from = positionOf(cast.caster, st, t);
      if (!from) continue;
      ctx.globalAlpha = 1 - age;
      ctx.strokeStyle = c.cast;
      ctx.lineWidth = Math.max(1.5, s * 0.08);
      for (let k = 0; k < 8; k++) {
        const a = k * Math.PI / 4, r1 = 0.45 + 0.3 * age, r2 = r1 + 0.25;
        line(
          from[0] + Math.cos(a) * r1,
          from[1] + Math.sin(a) * r1,
          from[0] + Math.cos(a) * r2,
          from[1] + Math.sin(a) * r2,
        );
      }
      const teleport = cast.effects.includes('teleport_or_jump') && !isCell(cast.target) && cast.target >= 0;
      const origin = teleport ? castOrigin(cast) : null;
      const to = targetPos(cast.target, st, t);
      if (to && cast.target !== cast.caster) {
        ctx.setLineDash([s * 0.08, s * 0.12]);
        line(from[0], from[1], (origin || to)[0], (origin || to)[1]);
        ctx.setLineDash([]);
        if (!origin) {
          circle(to[0], to[1], 0.5);
          ctx.stroke();
        }
      }
      if (origin && to) {
        ctx.setLineDash([s * 0.15, s * 0.1]);
        circle(origin[0], origin[1], 0.55);
        ctx.stroke();
        ctx.setLineDash([]);
        circle(to[0], to[1], 0.6);
        ctx.stroke();
        arrow(origin[0], origin[1], to[0], to[1], c.cast, true);
      }
      if (s >= 8) text(abilityLabel(cast.ability), from[0], from[1] + 1.15, c.cast, Math.max(9, s * 0.36));
      ctx.globalAlpha = 1;
    }
  }

  // A pawn's badges: stunned, berserk, buffed, debuffed (the longest of each family) and invisible, with the
  // ticks left once zoomed in.
  function badgesOf(ps, st) {
    const out = [];
    // Combat Extended: hunkering (CompSuppressable.IsHunkering: it cannot attack), else crouching behind its cover
    // (a crouch job, CE_Utility.IsCrouching) or crouch walking under suppression.
    if (ps.ce && ps.ce.hunkered) out.push(['hunker', 'hunker', null]);
    else if (ps.ce && (ps.ce.crouching || ps.ce.crouchWalking)) {
      out.push(['crouch', ps.ce.crouchWalking ? 'crouch walk' : 'crouch', null]);
    }
    if (ps.stun > 0) out.push(['stun', 'stun', ps.stun]);
    if (ps.mental && ps.mental.includes('Berserk')) out.push(['mental', 'berserk', mentalLeft(ps)]);
    const longest = {};
    for (const e of st.effects.get(ps.id) || []) {
      const k = e.effect.family;
      longest[k] = Math.max(longest[k] || 0, e.ticks);
    }
    if (longest.buff !== undefined) out.push(['buff', 'buff', longest.buff]);
    if (longest.debuff !== undefined) out.push(['debuff', 'debuff', longest.debuff]);
    if (ps.invisible) {
      out.push(['shimmer', 'invisible', longest.invisibility === undefined ? null : longest.invisibility]);
    }
    return out;
  }
  // The ticks until the pawn's mental state ends, as the replay records its end; null when it lasts past it.
  function mentalLeft(ps) {
    const span = spanAt(ps.pawn.mental, ui.tick);
    return span && span.until !== null ? span.until - ui.tick : null;
  }
  function drawBadges(ps, st, p) {
    const s = ui.cam.scale, c = ui.colors, badges = badgesOf(ps, st);
    if (!badges.length || s < 5) return;
    const wide = s >= 14, size = Math.max(8, s * 0.3);
    ctx.font = `${size}px system-ui, sans-serif`;
    const labels = badges.map(([, name, left]) =>
      wide ? (left !== null ? `${name} ${seconds(left)}` : name) : name[0].toUpperCase()
    );
    const widths = labels.map((l) => ctx.measureText(l).width + size * 0.6);
    let x = sx(p[0]) - widths.reduce((a, b) => a + b + 2, -2) / 2;
    const y = sy(p[1] + (ps.mental ? 1.35 : 0.95));
    badges.forEach(([color], i) => {
      ctx.fillStyle = c[color];
      ctx.globalAlpha = 0.9;
      ctx.beginPath();
      ctx.roundRect(x, y - size * 0.7, widths[i], size * 1.4, size * 0.4);
      ctx.fill();
      ctx.globalAlpha = 1;
      ctx.fillStyle = c.panel;
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText(labels[i], x + widths[i] / 2, y);
      x += widths[i] + 2;
    });
  }

  function draw() {
    if (!ui.colors) return;
    const w = canvas.clientWidth, h = canvas.clientHeight, s = ui.cam.scale, c = ui.colors, t = ui.time;
    const st = stateFor(ui.tick);
    if (ui.follow && ui.selected !== null) {
      const p = model.pawnDrawPos(model.pawnById.get(ui.selected), t);
      if (p) {
        ui.cam.x = p[0];
        ui.cam.z = p[1];
      }
    }
    ctx.fillStyle = c.bg;
    ctx.fillRect(0, 0, w, h);
    ctx.imageSmoothingEnabled = false;
    ctx.drawImage(ui.terrain, sx(0), sy(H), W * s, H * s);
    if (ui.layers.roofs) ctx.drawImage(ui.roofs, sx(0), sy(H), W * s, H * s);
    if (s >= 14) {
      ctx.strokeStyle = c.grid;
      ctx.lineWidth = 1;
      ctx.beginPath();
      for (let x = Math.max(0, Math.floor(wx(0))); x <= Math.min(W, Math.ceil(wx(w))); x++) {
        ctx.moveTo(sx(x), sy(0));
        ctx.lineTo(sx(x), sy(H));
      }
      for (let z = Math.max(0, Math.floor(wz(h))); z <= Math.min(H, Math.ceil(wz(0))); z++) {
        ctx.moveTo(sx(0), sy(z));
        ctx.lineTo(sx(W), sy(z));
      }
      ctx.stroke();
    }
    drawThings(st, t);
    drawGas(st);
    drawShields(st);
    drawFires(st, t, false);
    for (const thing of orderedThings) {
      if (thing.fact.cls !== 'turret' || !st.things.get(thing.id).spawned) continue;
      if (ui.layers.turrets || (ui.hover && ui.hover.id === thing.id)) drawTurretRange(st.things.get(thing.id));
    }
    drawShots(st, t);
    if (ui.layers.aim) drawTurretTargets(st, t);
    if (ui.layers.crossfire) drawCrossfire(st, t);
    const visible = [];
    for (const ps of st.pawns.values()) if (ps && (ps.spawned || ps.dead)) visible.push(ps);
    visible.sort((a, b) => (b.dead - a.dead) || (b.downed - a.downed));
    for (const ps of visible) {
      const p = model.pawnDrawPos(ps.pawn, t);
      drawIntent(ps, st, t, p);
      if (ui.layers.aim) drawAim(ps, st, t, p);
    }
    for (const ps of visible) drawPawn(ps, st, t);
    drawFlights(st, t);
    drawFires(st, t, true);
    drawMelee(st, t);
    drawHits(st, t);
    drawCasts(st, t);
    if (ui.selected !== null) {
      const ps = st.pawns.get(ui.selected);
      if (ps && (ps.spawned || ps.dead)) {
        const p = model.pawnDrawPos(ps.pawn, t);
        ctx.strokeStyle = c.select;
        ctx.lineWidth = 2;
        circle(p[0], p[1], 0.75);
        ctx.stroke();
      }
    }
    drawBanner(st);
    drawStripCursor();
    updateClock();
    if (performance.now() - ui.lastPanel > 120 || !ui.playing) {
      updatePanels(st);
      ui.lastPanel = performance.now();
    }
    if (ui.afterDraw && !ui.playing) ui.afterDraw();
  }

  let cached = null;
  function stateFor(tick) {
    if (!cached || cached.tick !== tick) cached = model.stateAt(tick);
    return cached;
  }

  // ------------------------------------------------------------ banner, clock, strip

  function drawBanner(st) {
    const banner = $('banner'), o = st.outcome;
    if (!o) {
      banner.hidden = true;
      return;
    }
    banner.hidden = false;
    if (o.state === 'truncated') {
      banner.textContent = `Rollout truncated at tick ${o.end_tick}: no outcome`;
      banner.style.borderColor = ui.colors.muted;
      return;
    }
    const parts = view.teams.map((team, i) =>
      `${team.name} (${team.role}) ${o.teams[i] === 'win' ? 'wins' : o.teams[i] === 'loss' ? 'loses' : o.teams[i]}`
    );
    const winner = o.teams.indexOf('win');
    banner.style.borderColor = winner >= 0 ? teamColor(winner) : ui.colors.muted;
    banner.textContent = `${parts.join(', ')}: ${o.reason.replace('_', ' ')} at tick ${o.end_tick}`;
  }

  function updateClock() {
    const tick = ui.tick;
    $('clock').textContent = `tick ${tick} / ${model.last}  (${seconds(tick - model.first)})`;
    const scrub = $('scrub');
    if (Number(scrub.value) !== tick) scrub.value = tick;
    $('play').textContent = ui.playing ? 'Pause' : 'Play';
  }

  const MARKER_STYLE = {
    death: ['hp_bad', 1],
    downed: ['flash', 0.7],
    explosion: ['explosion', 0.8],
    fire: ['fire', 0.5],
    destroyed: ['destroyed', 0.9],
    mental: ['mental', 0.6],
    toil: ['accent', 0.5],
    cast: ['cast', 0.75],
    flight: ['shimmer', 0.6],
  };
  function buildStrip() {
    if (!ui.colors) return;
    const w = strip.clientWidth, h = strip.clientHeight, c = ui.colors;
    const off = document.createElement('canvas'), dpr = window.devicePixelRatio || 1;
    off.width = Math.max(1, Math.round(w * dpr));
    off.height = Math.max(1, Math.round(h * dpr));
    const o = off.getContext('2d');
    o.setTransform(dpr, 0, 0, dpr, 0, 0);
    o.fillStyle = c.bg;
    o.fillRect(0, 0, w, h);
    const span = Math.max(1, model.last - model.first), xOf = (tick) => (tick - model.first) / span * (w - 1);
    o.fillStyle = c.border;
    for (const d of model.decisions) o.fillRect(xOf(d.tick), h - 4, 1, 4);
    for (const m of model.markers) {
      const [key, frac] = MARKER_STYLE[m.kind] || ['muted', 0.5];
      o.fillStyle = c[key];
      o.fillRect(xOf(m.tick) - 1, h * (1 - frac) - 4, 2, h * frac);
    }
    ui.stripBase = { canvas: off, xOf, w, h };
  }
  function drawStripCursor() {
    if (!ui.stripBase) return;
    const { canvas: off, xOf, w, h } = ui.stripBase;
    sctx.clearRect(0, 0, w, h);
    sctx.drawImage(off, 0, 0, w, h);
    sctx.fillStyle = ui.colors.accent;
    sctx.fillRect(xOf(ui.tick) - 1, 0, 2, h);
  }

  // ------------------------------------------------------------ panels

  function updatePanels(st) {
    updatePawnPanel(st);
    updateRoster(st);
    updateRewards(st);
    updateLords(st);
    updateLog(st);
  }

  function updatePawnPanel(st) {
    const body = $('pawn-body');
    const ps = ui.selected !== null ? st.pawns.get(ui.selected) : null;
    if (!ps) {
      body.className = 'muted';
      body.textContent = 'Click a pawn.';
      return;
    }
    body.className = '';
    const pawn = ps.pawn, thing = model.thingById.get(ps.id), team = view.teams[pawn.team];
    const state = ps.dead ? 'dead' : !ps.spawned ? 'gone' : ps.downed ? 'downed' : 'standing';
    let stance = ps.stance;
    if (ps.stance !== 'mobile') {
      stance += ` (${ps.stanceTicks} of ${ps.stanceTotal} ticks left, since ${ps.since})`;
      if (ps.burst > 0) stance += `, ${ps.burst} burst shots left`;
    }
    const rows = [
      ['Team', `${swatch(pawn.team)}${esc(team.name)} (${team.role}, ${team.seat})`],
      [
        'Control',
        esc(pawn.participant.controller) +
        (pawn.participant.vip_value > 0 ? `, VIP ${pawn.participant.vip_value}` : ''),
      ],
      ['Lord', ps.lord >= 0 ? `${ps.lord}` : 'none'],
      ['Weapon', esc(thing && thing.weapon ? (view.weapon_labels[thing.weapon] || thing.weapon) : 'none')],
      ['Cell', `(${ps.cell[0]}, ${ps.cell[1]}), facing ${['north', 'east', 'south', 'west'][ps.rot]}`],
      ['Health', `${Math.round(ps.health * 100)}%, ${state}`],
      ['Stance', esc(stance)],
    ];
    if (ps.stance !== 'mobile') rows.push(['Aiming at', esc(describeTarget(ps.aim))]);
    if (ps.stun > 0) rows.push(['Stunned', `${ps.stun} of ${ps.stunTotal} ticks left`]);
    if (ps.stagger > 0) {
      rows.push(['Staggered', `${ps.stagger} ticks left, moving at ${Math.round(ps.staggerFactor * 100)}% speed`]);
    }
    rows.push(
      ['Job', esc((ps.job || 'none') + (ps.jobTarget !== -1 ? ` on ${describeTarget(ps.jobTarget)}` : ''))],
      ['Going to', esc(describeTarget(ps.destination))],
      [
        'Mental',
        esc(
          (ps.mental || 'none') + (ps.mental && mentalLeft(ps) !== null ? `, ends in ${seconds(mentalLeft(ps))}` : ''),
        ),
      ],
      ['Intent', esc(describeIntent(ps.intent))],
    );
    if (ps.invisible) rows.push(['Invisible', 'yes: hostile pawns cannot see or target it']);
    if (ps.ce) rows.push(...describeCe(ps.ce));
    for (const e of st.effects.get(ps.id) || []) {
      rows.push([
        e.effect.family,
        esc(`${hediffLabel(e.effect.def)}, ${seconds(e.ticks)} of ${seconds(e.total)} left (since ${e.effect.start})`),
      ]);
    }
    const flight = st.flights.find((f) => f.flight.pawn === ps.id);
    if (flight) {
      rows.push([
        'Jumping',
        esc(
          `to (${flight.record.cell[0]}, ${flight.record.cell[1]}), ${Math.round(flight.fraction * 100)}% of ` +
            `${seconds(flight.record.ticks)} flown`,
        ),
      ]);
    }
    const ci = bisectRight(castTicksOf(ps.id), st.tick) - 1;
    if (ci >= 0) {
      const cast = castsBy.get(ps.id)[ci];
      rows.push(['Last cast', esc(`tick ${cast.tick}: ${describeCast(cast)}`)]);
    }
    if (ps.death) {
      const killer = ps.death.instigator >= 0 ? `, killed by ${labelOf(ps.death.instigator)}` : '';
      rows.push(['Died', esc(`tick ${ps.death.tick} at (${ps.death.cell[0]}, ${ps.death.cell[1]})${killer}`)]);
    }
    if (ps.decision) {
      const d = ps.decision;
      rows.push(['Decision', `tick ${d.tick}: ${esc(describeAction(d))}`]);
      rows.push(['Resolved', esc(d.intent ? describeIntent(d.intent) : 'continue (intent kept)')]);
    }
    const lo = Math.max(0, bisectRight(model.damageTicks, st.tick) - 400);
    const hits = model.damage.slice(lo, bisectRight(model.damageTicks, st.tick))
      .filter((d) => d.victim === ps.id || d.instigator === ps.id || d.wearer === ps.id).slice(-5).reverse();
    for (const d of hits) {
      const from = d.instigator >= 0 ? labelOf(d.instigator) : 'unknown';
      const text = d.victim === ps.id
        ? `took ${d.amount} ${d.damage} from ${from}`
        : d.wearer === ps.id
        ? `apparel ${labelOf(d.victim)} took ${d.amount} ${d.damage} from ${from}`
        : `dealt ${d.amount} ${d.damage} to ${labelOf(d.victim)}`;
      rows.push([`t ${d.tick}`, esc(text)]);
    }
    body.innerHTML = `<div><b>${swatch(pawn.team)}${esc(labelOf(ps.id))}</b></div><dl class="kv">` +
      rows.map(([k, v]) => `<dt>${k}</dt><dd>${v}</dd>`).join('') + '</dl>';
  }

  // Each pawn's casts, in tick order.
  const castsBy = new Map();
  for (const cast of model.abilities) {
    if (!castsBy.has(cast.caster)) castsBy.set(cast.caster, []);
    castsBy.get(cast.caster).push(cast);
  }
  function castTicksOf(id) {
    return (castsBy.get(id) || []).map((c) => c.tick);
  }

  function updateRoster(st) {
    const html = [];
    view.teams.forEach((team, index) => {
      html.push(`<h2>${swatch(index)}${esc(team.name)} (${team.role})</h2>`);
      for (const p of team.participants) {
        const ps = st.pawns.get(p.pawn);
        if (!ps) continue;
        const state = ps.dead
          ? 'dead'
          : !ps.spawned
          ? 'gone'
          : ps.downed
          ? 'downed'
          : `${Math.round(ps.health * 100)}%${ps.stun > 0 ? ', stunned' : ''}${ps.stagger > 0 ? ', staggered' : ''}${
            ps.invisible ? ', invisible' : ''
          }`;
        const cls = (ps.dead || !ps.spawned ? 'gone' : '') + (ui.selected === p.pawn ? ' selected' : '');
        html.push(
          `<div class="${cls}" data-pawn="${p.pawn}">${esc(labelOf(p.pawn))} <span class="muted">${
            esc(p.controller)
          }, ${state}, ${ps.stance}</span></div>`,
        );
      }
    });
    $('roster').innerHTML = html.join('');
  }

  function rewardMatches(r) {
    const f = ui.rewardFilter;
    if (f === 'all') return true;
    if (f === 'selected') return ui.selected !== null && r.pawn === ui.selected;
    if (f.startsWith('team:')) {
      const p = model.pawnById.get(r.pawn);
      return p && p.team === Number(f.slice(5));
    }
    return r.component === f.slice(10);
  }
  function updateRewards(st) {
    const matching = [];
    for (let i = 0; i < st.rewardCount; i++) if (rewardMatches(model.rewards[i])) matching.push(model.rewards[i]);
    const sums = new Map();
    for (const r of matching) {
      const e = sums.get(r.component) || { n: 0, sum: 0 };
      e.n++;
      e.sum += r.value;
      sums.set(r.component, e);
    }
    $('reward-sums').innerHTML = sums.size
      ? '<table>' + [...sums].map(([k, e]) =>
        `<tr><td>${k}</td><td class="num">${e.n}</td><td class="num ${e.sum >= 0 ? 'positive' : 'negative'}">${
          e.sum.toFixed(3)
        }</td></tr>`
      ).join('') + '</table>'
      : '<span class="muted">none yet</span>';
    $('rewards').innerHTML = matching.slice(-80).reverse().map((r) => {
      const p = model.pawnById.get(r.pawn);
      const subject = r.subject >= 0 ? ` on ${esc(labelOf(r.subject))}` : '';
      const tags = r.tags ? ` [${tagText(r.tags)}]` : '';
      return `<li><span class="tick">${r.tick}</span>${swatch(p ? p.team : null)}#${r.pawn} ${r.component} ` +
        `<b class="${r.value >= 0 ? 'positive' : 'negative'}">${Number(r.value.toFixed(4))}</b>${subject}${
          esc(tags)
        }</li>`;
    }).join('');
  }

  function updateLords(st) {
    $('lords').innerHTML = st.lords.map((l) => {
      const history = model.view.lords.find(([id]) => id === l.id)[1];
      const changes = [];
      for (let i = 0; i < history.length; i += 3) {
        if (history[i] <= st.tick) {
          changes.push(`${history[i]}: ${S[history[i + 1]]}${S[history[i + 2]] ? ' by ' + S[history[i + 2]] : ''}`);
        }
      }
      return `<div><b>Lord ${l.id}</b>: ${esc(l.toil)}${
        l.trigger ? ` <span class="muted">(${esc(l.trigger)})</span>` : ''
      } since ${l.since}` +
        (changes.length > 1 ? `<div class="muted">${changes.map(esc).join('<br>')}</div>` : '') + '</div>';
    }).join('') || '<span class="muted">no lords</span>';
  }

  const logEntries = [];
  for (const m of model.markers) {
    const what = {
      death: 'died',
      downed: 'went down',
      explosion: 'explosion',
      fire: 'fire started',
      destroyed: 'destroyed',
      mental: 'mental state',
      toil: 'lord toil changed',
    }[m.kind] || m.kind;
    let label = m.kind === 'toil' ? `lord ${m.id}` : m.kind === 'explosion' || m.kind === 'fire' ? '' : labelOf(m.id);
    if (m.kind === 'explosion') {
      const e = model.explosions.find((x) => x.id === m.id);
      label = `${e.damage} r ${e.radius} by ${e.instigator >= 0 ? labelOf(e.instigator) : 'unknown'}`;
    }
    if (m.kind === 'mental') {
      const p = model.pawnById.get(m.id);
      label += `: ${S[valueAt(p.mental, m.tick)]}`;
    }
    if (m.kind === 'toil') {
      const l = model.view.lords.find(([id]) => id === m.id)[1];
      for (let i = 0; i < l.length; i += 3) if (l[i] === m.tick) label += `: ${S[l[i + 1]]}`;
    }
    logEntries.push({ tick: m.tick, text: `${what} ${label}` });
  }
  for (const p of model.pawns) {
    if (!p.death) continue;
    const killer = p.death.instigator >= 0 ? ` by ${labelOf(p.death.instigator)}` : '';
    const where = p.death.spawned ? `at (${p.death.cell[0]}, ${p.death.cell[1]})` : 'off the map';
    logEntries.push({ tick: p.death.tick, text: `${labelOf(p.id)} killed ${where}${killer}` });
  }
  for (const d of model.damage) {
    const victim = model.thingById.get(d.victim);
    if (!victim || victim.type !== 'building') continue;
    logEntries.push({
      tick: d.tick,
      text: `${labelOf(d.victim)} took ${d.amount} ${d.damage}${
        d.instigator >= 0 ? ' from ' + labelOf(d.instigator) : ''
      } (hp ${d.hp})`,
    });
  }
  for (const cast of model.abilities) {
    logEntries.push({ tick: cast.tick, text: `${labelOf(cast.caster)} cast ${describeCast(cast)}` });
  }
  // These orders appear only in the decision record.
  const loggedUses = new Set(['pack', 'switch_weapon', 'pickup', 'pickup_inventory',
    'man_turret', 'target_turret', 'wear_apparel', 'use_outfit_stand']);
  for (const d of model.decisions) {
    if (d.use && loggedUses.has(d.use.usable)) {
      logEntries.push({ tick: d.tick, text: `${labelOf(d.pawn)} used ${describeUse(d.use)}` });
    }
  }
  for (const f of model.flights) {
    const r = f.records[f.records.length - 1];
    logEntries.push({
      tick: f.start,
      text: `${labelOf(f.pawn)} jumped to (${r.cell[0]}, ${r.cell[1]}), ${seconds(r.ticks)} in the air`,
    });
  }
  for (const e of model.effects) {
    const what = `${labelOf(e.pawn)}: ${hediffLabel(e.def)} (${e.family})`;
    logEntries.push({ tick: e.start, text: `${what}, ${seconds(counterAt(e.ticks, e.start).value)}` });
    if (e.end !== null) logEntries.push({ tick: e.end, text: `${what} ended` });
  }
  for (const p of model.pawns) {
    for (let i = 0; i < p.invisible.t.length; i++) {
      const now = !!p.invisible.v[i];
      if (i > 0 ? now === !!p.invisible.v[i - 1] : !now) continue;
      logEntries.push({
        tick: p.invisible.t[i],
        text: `${labelOf(p.id)} ${now ? 'turned invisible' : 'is visible again'}`,
      });
    }
  }
  for (const sh of model.shields) {
    const thing = model.thingById.get(sh.id);
    for (let i = 0; i < thing.present.t.length; i++) {
      const tick = thing.present.t[i];
      logEntries.push({
        tick,
        text: thing.present.v[i]
          ? `${thing.fact.label} up at (${thing.x}, ${thing.z}), radius ${valueAt(sh.radius, tick)}`
          : `${thing.fact.label} gone`,
      });
    }
  }
  logEntries.sort((a, b) => a.tick - b.tick);
  const logTicks = logEntries.map((e) => e.tick);
  function updateLog(st) {
    const n = bisectRight(logTicks, st.tick);
    $('log').innerHTML = logEntries.slice(Math.max(0, n - 60), n).reverse()
      .map((e) => `<li><span class="tick">${e.tick}</span>${esc(e.text)}</li>`).join('') ||
      '<li class="muted">nothing yet</li>';
  }

  // ------------------------------------------------------------ hover and input

  function hitTest(px, py) {
    const x = wx(px), z = wz(py), st = stateFor(ui.tick);
    let best = null, bestD = 0.6;
    for (const ps of st.pawns.values()) {
      if (!ps || !(ps.spawned || ps.dead)) continue;
      const p = model.pawnDrawPos(ps.pawn, ui.time), d = Math.hypot(p[0] - x, p[1] - z);
      if (d < bestD) {
        bestD = d;
        best = { kind: 'pawn', id: ps.id };
      }
    }
    if (best) return best;
    const cx = Math.floor(x), cz = Math.floor(z);
    for (let i = orderedThings.length - 1; i >= 0; i--) {
      const t = orderedThings[i], ts = st.things.get(t.id);
      if (t.fact.cls === 'ethereal' && !st.shields.has(t.id)) continue;
      if (cx < ts.rect[0] || cx > ts.rect[2] || cz < ts.rect[1] || cz > ts.rect[3]) continue;
      if (ts.spawned || t.type === 'building') return { kind: 'thing', id: t.id };
    }
    return cx >= 0 && cz >= 0 && cx < W && cz < H ? { kind: 'cell', x: cx, z: cz } : null;
  }

  function tooltipHtml(hit) {
    const st = stateFor(ui.tick);
    if (hit.kind === 'pawn') {
      const ps = st.pawns.get(hit.id), thing = model.thingById.get(hit.id);
      return `<b>${esc(labelOf(hit.id))}</b><br>${esc(ps.pawn.participant.controller)}, ${
        thing && thing.weapon ? esc(view.weapon_labels[thing.weapon] || thing.weapon) : 'unarmed'
      }` +
        `<br>health ${Math.round(ps.health * 100)}%${ps.downed ? ', downed' : ''}${ps.dead ? ', dead' : ''}${
          ps.stun > 0 ? `, stunned ${ps.stun}` : ''
        }${ps.stagger > 0 ? `, staggered ${ps.stagger}` : ''}` +
        `<br>${ps.stance}${ps.stance !== 'mobile' ? ` ${ps.stanceTicks} left` : ''}, ${esc(ps.job || 'no job')}` +
        `<br>intent: ${esc(describeIntent(ps.intent))}` +
        (ps.ce ? describeCe(ps.ce).map(([k, v]) => `<br>${k.toLowerCase()}: ${esc(v)}`).join('') : '') +
        (ps.invisible ? '<br>invisible' : '') +
        (st.effects.get(ps.id) || []).map((e) =>
          `<br>${esc(hediffLabel(e.effect.def))} (${e.effect.family}), ${seconds(e.ticks)} left`
        ).join('') +
        st.casts.filter((c) => c.caster === ps.id).map((c) => `<br>cast ${esc(describeCast(c))}`).join('');
    }
    if (hit.kind === 'thing') {
      const t = model.thingById.get(hit.id), ts = st.things.get(hit.id), f = t.fact;
      const flags = tagText(f.flags);
      const team = t.team !== null ? view.teams[t.team].name : t.faction >= 0 ? `faction ${t.faction}` : 'no faction';
      return `<b>${esc(f.label)}</b> #${t.id}<br>${esc(team)}${ts.hp >= 0 ? `<br>hp ${ts.hp} / ${t.maxHp}` : ''}` +
        `${!ts.spawned ? '<br><b>destroyed</b>' : ''}${flags ? `<br>${esc(flags)}` : ''}` +
        `${f.range ? `<br>range ${f.range}${f.min_range ? `, min ${f.min_range}` : ''}` : ''}` +
        `${st.doors.has(t.id) ? `<br>${st.doors.get(t.id) ? 'open' : 'closed'}` : ''}` +
        `${st.turrets.has(t.id) ? '<br>' + esc(describeTurret(st.turrets.get(t.id))) : ''}` +
        `${st.shields.has(t.id) ? '<br>' + esc(describeShield(st.shields.get(t.id), f)) : ''}` +
        `${f.cls === 'rock' && ts.spawned ? '<br>' + esc(describeRock(t, st.tick)) : ''}`;
    }
    const tf = view.map.terrain_facts[terrainCells[hit.z * W + hit.x]];
    const roof = roofCells[hit.z * W + hit.x];
    return `(${hit.x}, ${hit.z}) ${esc(tf.label)}${roof >= 0 ? `, ${esc(view.map.roof_defs[roof])}` : ''}`;
  }

  // A pawn's Combat Extended state as the panel lists it.
  function describeCe(ce) {
    const state = ce.hunkered ? 'hunkering (cannot attack)' : ce.suppressed ? 'suppressed (no aimed shots)' : 'not suppressed';
    const rows = [['Suppression', `${ce.suppression.toFixed(2)} of its threshold, ${state}`]];
    const posture = ce.crouchWalking ? 'crouch walking' : ce.crouching ? 'crouching behind cover' : 'standing';
    rows.push(['Posture', posture]);
    if (ce.magazineSize > 0) {
      rows.push(['Magazine', `${ce.magazine} of ${ce.magazineSize}${ce.reloading ? ', reloading' : ''}` +
        (ce.reload > 0 ? ` (${ce.reload} of ${ce.reloadTotal} ticks left)` : '')]);
    } else if (ce.reloading) {
      rows.push(['Reloading', ce.reload > 0 ? `${ce.reload} of ${ce.reloadTotal} ticks left` : 'yes']);
    }
    if (ce.aimMode) rows.push(['Fire mode', `${ce.aimMode.replace('_', ' ')}, ${ce.fireMode.replace('_', ' ')}`]);
    return rows;
  }

  function describeShield(sh, f) {
    const state = [sh.active ? 'shield up' : 'shield down', `radius ${sh.radius}`];
    state.push(f.outgoing ? 'stops shots both ways' : 'lets shots out');
    if (sh.maxHp > 0) state.push(`hit points ${sh.hp} of ${sh.maxHp}`);
    if (sh.charging > 0) state.push(`charging ${seconds(sh.charging)}`);
    if (sh.disarmed > 0) state.push(`disarmed ${seconds(sh.disarmed)}`);
    if (sh.expires !== null) state.push(`burns out in ${seconds(sh.expires)}`);
    return state.join(', ');
  }
  function describeRock(thing, tick) {
    const life = rockLife(thing, tick);
    return life.recorded
      ? `falls at tick ${life.fall}, in ${seconds(life.left)}`
      : `lasts ${seconds(life.left)} more (its lifespan)`;
  }
  function describeTurret(tst) {
    const state = [tst.active ? 'active' : 'inactive', tst.powered ? 'powered' : 'unpowered'];
    if (tst.stunned) state.push('stunned');
    if (tst.warmup > 0) state.push(`warmup ${tst.warmup} of ${tst.warmupTotal}`);
    if (tst.cooldown > 0) state.push(`cooldown ${tst.cooldown} of ${tst.cooldownTotal}`);
    state.push(`target ${describeTarget(tst.target)}`);
    if (tst.battery !== null) state.push(`battery ${seconds(tst.battery)} of ${seconds(tst.batteryTotal)}`);
    return state.join(', ');
  }

  function setTick(tick) {
    ui.tick = Math.min(Math.max(Math.round(tick), model.first), model.last);
    ui.time = ui.tick;
    draw();
  }
  function select(id) {
    ui.selected = id;
    if (id === null) ui.follow = false;
    $('follow').checked = ui.follow;
    draw();
  }

  canvas.addEventListener('mousedown', (e) => {
    ui.drag = { x: e.offsetX, y: e.offsetY, cam: { ...ui.cam }, moved: false };
  });
  window.addEventListener('mouseup', (e) => {
    if (ui.drag && !ui.drag.moved && e.target === canvas) {
      const hit = hitTest(e.offsetX, e.offsetY);
      select(hit && hit.kind === 'pawn' ? hit.id : null);
    }
    ui.drag = null;
    canvas.classList.remove('dragging');
  });
  canvas.addEventListener('mousemove', (e) => {
    if (ui.drag) {
      const dx = e.offsetX - ui.drag.x, dy = e.offsetY - ui.drag.y;
      if (Math.abs(dx) + Math.abs(dy) > 3) {
        ui.drag.moved = true;
        canvas.classList.add('dragging');
        ui.follow = false;
        $('follow').checked = false;
      }
      if (ui.drag.moved) {
        ui.cam.x = ui.drag.cam.x - dx / ui.cam.scale;
        ui.cam.z = ui.drag.cam.z + dy / ui.cam.scale;
        draw();
      }
      return;
    }
    const hit = hitTest(e.offsetX, e.offsetY), tip = $('tooltip');
    ui.hover = hit && hit.kind === 'thing' ? hit : null;
    if (hit) {
      tip.innerHTML = tooltipHtml(hit);
      tip.hidden = false;
      tip.style.left = Math.min(e.offsetX + 14, canvas.clientWidth - 290) + 'px';
      tip.style.top = (e.offsetY + 14) + 'px';
    } else tip.hidden = true;
    if (!ui.playing) draw();
  });
  canvas.addEventListener('mouseleave', () => {
    $('tooltip').hidden = true;
    ui.hover = null;
    if (!ui.playing) draw();
  });
  canvas.addEventListener('wheel', (e) => {
    e.preventDefault();
    const x = wx(e.offsetX), z = wz(e.offsetY), factor = Math.exp(-e.deltaY * 0.0015);
    ui.cam.scale = Math.min(80, Math.max(1, ui.cam.scale * factor));
    ui.cam.x = x - (e.offsetX - canvas.clientWidth / 2) / ui.cam.scale;
    ui.cam.z = z + (e.offsetY - canvas.clientHeight / 2) / ui.cam.scale;
    draw();
  }, { passive: false });
  canvas.addEventListener('dblclick', () => {
    fit();
    draw();
  });

  function seekStrip(e) {
    const r = strip.getBoundingClientRect(), frac = (e.clientX - r.left) / r.width;
    setTick(model.first + frac * (model.last - model.first));
  }
  strip.addEventListener('mousedown', (e) => {
    seekStrip(e);
    const move = (ev) => seekStrip(ev);
    window.addEventListener('mousemove', move);
    window.addEventListener('mouseup', () => window.removeEventListener('mousemove', move), { once: true });
  });
  $('scrub').min = model.first;
  $('scrub').max = model.last;
  $('scrub').addEventListener('input', (e) => setTick(Number(e.target.value)));
  $('play').addEventListener('click', togglePlay);
  $('first').addEventListener('click', () => setTick(model.first));
  $('last').addEventListener('click', () => setTick(model.last));
  $('prev-tick').addEventListener('click', () => setTick(ui.tick - 1));
  $('next-tick').addEventListener('click', () => setTick(ui.tick + 1));
  $('prev-decision').addEventListener('click', () => stepDecision(-1));
  $('next-decision').addEventListener('click', () => stepDecision(1));
  $('follow').addEventListener('change', (e) => {
    ui.follow = e.target.checked && ui.selected !== null;
    e.target.checked = ui.follow;
    draw();
  });
  $('help-button').addEventListener('click', () => {
    $('help').hidden = !$('help').hidden;
  });
  $('roster').addEventListener('click', (e) => {
    const d = e.target.closest('[data-pawn]');
    if (d) select(Number(d.dataset.pawn));
  });
  const speed = $('speed');
  speed.innerHTML = SPEEDS.map((v) => `<option value="${v}"${v === ui.speed ? ' selected' : ''}>${v}x</option>`).join(
    '',
  );
  speed.addEventListener('change', (e) => {
    ui.speed = Number(e.target.value);
  });
  $('layers').innerHTML = LAYERS.map(([k, name], i) =>
    `<label title="key ${i + 1}"><input type="checkbox" data-layer="${k}"${ui.layers[k] ? ' checked' : ''}> ${
      i + 1
    } ${name}</label>`
  ).join('');
  $('layers').addEventListener('change', (e) => {
    ui.layers[e.target.dataset.layer] = e.target.checked;
    draw();
  });
  const filter = $('reward-filter');
  filter.innerHTML = ['<option value="all">all pawns</option>', '<option value="selected">the selected pawn</option>']
    .concat(view.teams.map((t, i) => `<option value="team:${i}">team ${i}: ${esc(t.name)}</option>`))
    .concat(view.enums.reward_components.map((c) => `<option value="component:${c}">${c}</option>`)).join('');
  filter.addEventListener('change', (e) => {
    ui.rewardFilter = e.target.value;
    updatePanels(stateFor(ui.tick));
  });

  function stepDecision(direction) {
    const pawn = ui.selected;
    const tick = direction > 0 ? model.nextDecision(ui.tick, pawn) : model.previousDecision(ui.tick, pawn);
    if (tick !== null) {
      ui.playing = false;
      setTick(tick);
    }
  }
  function toggleLayer(index) {
    const key = LAYERS[index][0];
    ui.layers[key] = !ui.layers[key];
    document.querySelector(`[data-layer="${key}"]`).checked = ui.layers[key];
    draw();
  }
  function togglePlay() {
    if (!ui.playing && ui.tick >= model.last) setTick(model.first);
    ui.playing = !ui.playing;
    ui.lastFrame = null;
    if (ui.playing) requestAnimationFrame(frame);
    draw();
  }
  function frame(now) {
    if (!ui.playing) return;
    if (ui.lastFrame !== null) {
      ui.time = Math.min(model.last, ui.time + (now - ui.lastFrame) / 1000 * 60 * ui.speed);
      ui.tick = Math.floor(ui.time);
      if (ui.time >= model.last) ui.playing = false;
    }
    ui.lastFrame = now;
    draw();
    if (ui.playing) requestAnimationFrame(frame);
  }

  document.addEventListener('keydown', (e) => {
    if (
      e.target.tagName === 'SELECT' ||
      (e.target.tagName === 'INPUT' && e.target.type !== 'checkbox' && e.target.type !== 'range')
    ) return;
    const k = e.key;
    if (k === ' ') togglePlay();
    else if (k === 'ArrowLeft') {
      ui.playing = false;
      setTick(ui.tick - (e.shiftKey ? 60 : 1));
    } else if (k === 'ArrowRight') {
      ui.playing = false;
      setTick(ui.tick + (e.shiftKey ? 60 : 1));
    } else if (k === 'ArrowUp' || k === '[') stepDecision(-1);
    else if (k === 'ArrowDown' || k === ']') stepDecision(1);
    else if (k === 'Home') setTick(model.first);
    else if (k === 'End') setTick(model.last);
    else if (k === '+' || k === '=') {
      ui.speed = SPEEDS[Math.min(SPEEDS.length - 1, SPEEDS.indexOf(ui.speed) + 1)];
      speed.value = ui.speed;
    } else if (k === '-' || k === '_') {
      ui.speed = SPEEDS[Math.max(0, SPEEDS.indexOf(ui.speed) - 1)];
      speed.value = ui.speed;
    } else if (k === 'f' || k === 'F') {
      ui.follow = !ui.follow && ui.selected !== null;
      $('follow').checked = ui.follow;
      draw();
    } else if (k >= '1' && k <= String(LAYERS.length)) toggleLayer(Number(k) - 1);
    else if (k === '0') {
      fit();
      draw();
    } else if (k === 'Escape') {
      select(null);
      $('help').hidden = true;
    } else if (k === '?') $('help').hidden = !$('help').hidden;
    else return;
    e.preventDefault();
  });

  // A link to a moment: #t=<tick>&p=<pawn>&f=1 (follow); the address follows the player while it is paused.
  function readHash() {
    const args = new URLSearchParams(location.hash.slice(1));
    if (args.has('p') && model.pawnById.has(Number(args.get('p')))) ui.selected = Number(args.get('p'));
    ui.follow = args.get('f') === '1' && ui.selected !== null;
    $('follow').checked = ui.follow;
    if (args.has('z')) ui.cam.scale = Math.min(80, Math.max(1, Number(args.get('z'))));
    if (args.has('c')) {
      const [x, z] = args.get('c').split(',').map(Number);
      ui.cam.x = x;
      ui.cam.z = z;
    }
    if (args.has('t')) setTick(Number(args.get('t')));
  }
  let hashTimer = null;
  function writeHash() {
    clearTimeout(hashTimer);
    hashTimer = setTimeout(() => {
      if (ui.playing) return;
      const args = new URLSearchParams({ t: ui.tick });
      if (ui.selected !== null) args.set('p', ui.selected);
      if (ui.follow) args.set('f', '1');
      args.set('z', ui.cam.scale.toFixed(1));
      args.set('c', `${ui.cam.x.toFixed(1)},${ui.cam.z.toFixed(1)}`);
      history.replaceState(null, '', '#' + args.toString());
    }, 300);
  }

  window.addEventListener('resize', resize);
  scheme.addEventListener('change', applyTheme);
  applyTheme();
  // Header (after the theme: it draws team swatches).
  const meta = view.meta;
  $('meta').innerHTML = [
    `scenario ${esc(meta.scenario)}`,
    `seed ${meta.seed}`,
    `ticks ${meta.first_tick} to ${meta.last_tick} (${seconds(meta.last_tick - meta.first_tick)})`,
    `${W} by ${H}`,
    ...view.teams.map((t, i) => `${swatch(i)}${esc(t.name)}: ${t.role}, ${t.participants.length} pawns`),
    ...meta.notes.map((n) => `<span class="note">${esc(n)}</span>`),
  ].map((x) => `<span>${x}</span>`).join('');

  resize();
  fit();
  readHash();
  ui.afterDraw = writeHash;
  draw();
  canvas.focus();
}

if (typeof document !== 'undefined' && document.getElementById('rwsim-view')) {
  startViewer(JSON.parse(document.getElementById('rwsim-view').textContent));
}
if (typeof module !== 'undefined') {
  module.exports = { createModel, describeAttackOption, describeAttackOptionOf, isCell };
}
