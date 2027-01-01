// The blood: a fluid of particles that push each other through a grid (MLS-MPM).
struct P {
  x: vec3f,
  j: f32,
  v: vec3f,
  pad: f32,
  c0: vec3f,
  p0: f32,
  c1: vec3f,
  p1: f32,
  c2: vec3f,
  p2: f32,
}

struct U {
  dt: f32,
  zc: f32,
  vc: f32,
  push: f32,
  n: vec4u,
  lo: vec3f,
  dx: f32,
  rn: vec4u,
  rdx: f32,
  count: u32,
  time: f32,
  touch_: f32,
  jets: array<vec4f, 14>,
}

@group(0) @binding(0) var<uniform> u: U;
@group(0) @binding(1) var<storage, read_write> ps: array<P>;
@group(0) @binding(2) var<storage, read_write> ga: array<atomic<i32>>;
@group(0) @binding(3) var<storage, read_write> gv: array<vec4f>;
@group(0) @binding(4) var<storage, read_write> ra: array<atomic<i32>>;
@group(0) @binding(5) var dens: texture_storage_3d<rgba16float, write>;
@group(0) @binding(6) var<storage, read_write> pb: array<P>;
@group(0) @binding(7) var<storage, read_write> cnt: array<atomic<u32>>;
// particles in a full cell
const RHO = 5.36;
const FX = 1e5;
const G = 15.;
const K = 60.0;
const VISC = .0022;
const SIG = .011;
fn prof(r: f32) -> f32 {
  let paper = -.34 + pow(clamp(r, .2, .78) - .2, .9) / .6124 * .34;
  if (r > .78) {
    let q = .0081 - (r - .87) * (r - .87);
    return max(sqrt(max(q, 0.)) * .82, select(0., .036, r > .955));
  }
  if (r < .27) {
    return max(paper, sqrt(max(.1089 - r * r, 0.)) - .46);
  }
  return paper;
}

fn moves(r: f32) -> f32 {
  return 1. - smoothstep(.76, .97, r);
}

fn gi(c: vec3u) -> u32 {
  return (c.x * u.n.y + c.y) * u.n.z + c.z;
}

fn wts(f: vec3f) -> array<vec3f, 3> {
  return array<vec3f, 3>(.5 * (1.5 - f) * (1.5 - f), .75 - (f - 1.) * (f - 1.), .5 * (f - .5) * (f - .5));
}

@compute @workgroup_size(256)
fn clear(@builtin(global_invocation_id) id: vec3u, @builtin(num_workgroups) nw: vec3u) {
  let i = id.x + id.y * nw.x * 256u;
  if (i < arrayLength(&ga)) {
    atomicStore(&ga[i], 0);
  }
}

@compute @workgroup_size(128)
fn p2g(@builtin(global_invocation_id) id: vec3u) {
  if (id.x >= u.count) {
    return;
  }
  let p = ps[id.x];
  let inv = 1. / u.dx;
  let q = (p.x - u.lo) * inv;
  let b = vec3u(q - .5);
  let f = q - vec3f(b);
  let w = wts(f);
  var pr = K * (1. - p.j);
  if (p.j > 1.) {
    pr *= .01;
  }
  let C = mat3x3f(p.c0, p.c1, p.c2);
  let D = C + transpose(C);
  let s = u.dt * 4. * inv * inv;
  var A = C - D * (VISC * s);
  A[0][0] += pr * s;
  A[1][1] += pr * s;
  A[2][2] += pr * s;
  for (var i = 0u; i < 3u; i++) {
    for (var j = 0u; j < 3u; j++) {
      for (var k = 0u; k < 3u; k++) {
        let ww = w[i].x * w[j].y * w[k].z;
        let d = (vec3f(f32(i), f32(j), f32(k)) - f) * u.dx;
        let g = gi(b + vec3u(i, j, k)) * 4u;
        let m = ww * (p.v + A * d) * FX;
        atomicAdd(&ga[g], i32(ww * FX));
        atomicAdd(&ga[g + 1u], i32(m.x));
        atomicAdd(&ga[g + 2u], i32(m.y));
        atomicAdd(&ga[g + 3u], i32(m.z));
      }
    }
  }
}

fn mass(c: vec3i, x: i32, y: i32, z: i32) -> f32 {
  return f32(atomicLoad(&ga[gi(vec3u(c + vec3i(x, y, z))) * 4u])) / FX;
}

@compute @workgroup_size(4, 4, 4)
fn grid(@builtin(global_invocation_id) id: vec3u) {
  if (any(id >= u.n.xyz)) {
    return;
  }
  let g = gi(id);
  let mi = atomicLoad(&ga[g * 4u]);
  if (mi < 20) {
    gv[g] = vec4f(0.);
    return;
  }
  let m = f32(mi) / FX;
  var v = vec3f(f32(atomicLoad(&ga[g * 4u + 1u])), f32(atomicLoad(&ga[g * 4u + 2u])), f32(atomicLoad(&ga[g * 4u + 3u]))) / f32(mi);
  v.z -= G * u.dt;
  if (m < RHO * .875 && all(id > vec3u(1u)) && all(id + 2u < u.n.xyz)) {
    let c = vec3i(id);
    let xp = mass(c, 1, 0, 0);
    let xm = mass(c, -1, 0, 0);
    let yp = mass(c, 0, 1, 0);
    let ym = mass(c, 0, -1, 0);
    let zp = mass(c, 0, 0, 1);
    let zm = mass(c, 0, 0, -1);
    let gr = vec3f(xp - xm, yp - ym, zp - zm) * .5;
    let l = length(gr);
    if (l > .235) {
      let n = gr / l;
      let xx = xp + xm - 2. * m;
      let yy = yp + ym - 2. * m;
      let zz = zp + zm - 2. * m;
      let xy = .25 * (mass(c, 1, 1, 0) + mass(c, -1, -1, 0) - mass(c, 1, -1, 0) - mass(c, -1, 1, 0));
      let xz = .25 * (mass(c, 1, 0, 1) + mass(c, -1, 0, -1) - mass(c, 1, 0, -1) - mass(c, -1, 0, 1));
      let yz = .25 * (mass(c, 0, 1, 1) + mass(c, 0, -1, -1) - mass(c, 0, 1, -1) - mass(c, 0, -1, 1));
      let nn = n.x * n.x * xx + n.y * n.y * yy + n.z * n.z * zz + 2. * (n.x * n.y * xy + n.x * n.z * xz + n.y * n.z * yz);
      let k = clamp(-(xx + yy + zz - nn) / l, -1.2, 1.2);
      v += n * (k * SIG * u.dt / (u.dx * u.dx) * l / max(m, 1.34));
    }
  }
  let x = u.lo + vec3f(id) * u.dx;
  let r = length(x.xy);
  let h = prof(r) + u.zc * moves(r);
  if (x.z < h + .3 * u.dx) {
    let e = 1.5 * u.dx;
    let sl = (prof(r + e) - prof(max(r - e, 0.))) / (e + min(e, r));
    let n = normalize(vec3f(-sl * x.xy / max(r, 1e-4), 1.));
    let wv = vec3f(0., 0., u.vc * moves(r));
    let d = v - wv;
    var dn = dot(d, n);
    let t = d - n * dn;
    if (dn < 0.) {
      dn = 0.;
    } else {
      dn *= exp(-u.dt * 5.);
    }
    v = wv + n * dn + t * exp(-u.dt * 14.);
    if (x.z < h - 1.2 * u.dx) {
      v = wv;
    }
  }
  // A kick moves only what lies in the cone. Blood already in the air is left to gravity.
  if (r < .8 && x.z < .08) {
    for (var q = 0u; q < 14u; q++) {
      let b = u.jets[q];
      if (b.z <= 0. || (b.z < 1.9 && x.z > -.03)) {
        continue;
      }
      let dd = x.xy - b.xy;
      let tg = b.z * exp(-dot(dd, dd) / (b.w * b.w)) * clamp((x.z - h) / .13, 0., 2.2);
      if (tg > v.z && v.z > -1.2) {
        v.z += (tg - v.z) * (1. - exp(-u.dt * 260.));
      }
    }
  }
  if (id.x < 3u || id.x + 4u > u.n.x) {
    v.x = 0.;
  }
  if (id.y < 3u || id.y + 4u > u.n.y) {
    v.y = 0.;
  }
  if (id.z < 3u || id.z + 4u > u.n.z) {
    v.z = min(v.z, 0.);
  }
  gv[g] = vec4f(v, m);
}

@compute @workgroup_size(128)
fn g2p(@builtin(global_invocation_id) id: vec3u) {
  if (id.x >= u.count) {
    return;
  }
  var p = ps[id.x];
  let inv = 1. / u.dx;
  let q = (p.x - u.lo) * inv;
  let b = vec3u(q - .5);
  let f = q - vec3f(b);
  let w = wts(f);
  var v = vec3f(0.);
  var C = mat3x3f(vec3f(0.), vec3f(0.), vec3f(0.));
  var den = 0.;
  for (var i = 0u; i < 3u; i++) {
    for (var j = 0u; j < 3u; j++) {
      for (var k = 0u; k < 3u; k++) {
        let ww = w[i].x * w[j].y * w[k].z;
        let d = (vec3f(f32(i), f32(j), f32(k)) - f) * u.dx;
        let g = gv[gi(b + vec3u(i, j, k))];
        v += ww * g.xyz;
        den += ww * g.w;
        let s = ww * 4. * inv * inv;
        C[0] += g.xyz * (d.x * s);
        C[1] += g.xyz * (d.y * s);
        C[2] += g.xyz * (d.z * s);
      }
    }
  }
  let sp = length(v);
  let top = select(6.6, 10., v.z < 0. && p.x.z > .1);
  if (sp > top) {
    v *= top / sp;
  }
  p.v = v;
  p.c0 = C[0];
  p.c1 = C[1];
  p.c2 = C[2];
  // The measured density, so squeezing never builds up unseen.
  var j = p.j * (1. + u.dt * (C[0][0] + C[1][1] + C[2][2]));
  j = mix(j, RHO / max(den, .7), .35);
  p.j = clamp(j, .3, 1.03);
  p.pad = mix(p.pad, den, .4);
  let lim = u.lo + vec3f(u.n.xyz) * u.dx;
  p.x = clamp(p.x + v * u.dt, u.lo + 3. * u.dx, lim - 3. * u.dx);
  // Blood that lands outside the cone comes back to the pool, so it never runs dry.
  let r = length(p.x.xy);
  let out = max(abs(p.x.x), abs(p.x.y)) > 1.045 || (r > 1.11 && p.x.z < .12);
  if (out || (r > .8 && p.x.z < .14 && sp < 1.2)) {
    if (out || fract(sin(f32(id.x) * 12.9898 + u.time * 78.233) * 43758.5453) < .004) {
      let a = f32(id.x) * 2.399963;
      let rr = .62 * sqrt(fract(f32(id.x) * .618034));
      p.x = vec3f(rr * cos(a), rr * sin(a), prof(rr) + .03 + .10 * fract(f32(id.x) * .7548));
      p.v = vec3f(0.);
      p.c0 = vec3f(0.);
      p.c1 = p.c0;
      p.c2 = p.c0;
      p.j = 1.;
    }
  }
  ps[id.x] = p;
}

@compute @workgroup_size(256)
fn rclear(@builtin(global_invocation_id) id: vec3u, @builtin(num_workgroups) nw: vec3u) {
  let i = id.x + id.y * nw.x * 256u;
  if (i < arrayLength(&ra)) {
    atomicStore(&ra[i], 0);
  }
}

@compute @workgroup_size(128)
fn splat(@builtin(global_invocation_id) id: vec3u) {
  if (id.x >= u.count) {
    return;
  }
  let pt = ps[id.x];
  let q = (pt.x - u.lo) / u.rdx;
  let b = vec3u(q - .5);
  let f = q - vec3f(b);
  let w = wts(f);
  // A drop alone in the air would be too faint to see, so it counts for more; its size varies.
  let lone = 1. - smoothstep(.4, 2.2, pt.pad);
  let g = 1. + lone * (5. + 9. * fract(f32(id.x) * .618034));
  for (var i = 0u; i < 3u; i++) {
    for (var j = 0u; j < 3u; j++) {
      for (var k = 0u; k < 3u; k++) {
        let c = b + vec3u(i, j, k);
        let n = ((c.x * u.rn.y + c.y) * u.rn.z + c.z) * 4u;
        let ww = w[i].x * w[j].y * w[k].z * g * 2048.;
        atomicAdd(&ra[n], i32(ww));
        atomicAdd(&ra[n + 1u], i32(ww * pt.v.x));
        atomicAdd(&ra[n + 2u], i32(ww * pt.v.y));
        atomicAdd(&ra[n + 3u], i32(ww * pt.v.z));
      }
    }
  }
}

fn at(c: vec3i) -> u32 {
  let d = clamp(c, vec3i(0), vec3i(u.rn.xyz) - 1);
  return ((u32(d.x) * u.rn.y + u32(d.y)) * u.rn.z + u32(d.z)) * 4u;
}

@compute @workgroup_size(4, 4, 4)
fn resolve(@builtin(global_invocation_id) id: vec3u) {
  if (any(id >= u.rn.xyz)) {
    return;
  }
  // Nothing in the air here: the coarse grid already knows.
  let near = min(vec3u(vec3f(id) * u.rdx / u.dx + .5), u.n.xyz - 1u);
  if (gv[gi(near)].w == 0.) {
    textureStore(dens, id, vec4f(0.));
    return;
  }
  let c = vec3i(id);
  var s = 0.;
  var m = 0.;
  var mv = vec3f(0.);
  for (var i = -1; i < 2; i++) {
    for (var j = -1; j < 2; j++) {
      for (var k = -1; k < 2; k++) {
        let o = abs(i) + abs(j) + abs(k);
        let n = at(c + vec3i(i, j, k));
        let d = f32(atomicLoad(&ra[n]));
        s += d / f32(8 << u32(o));
        if (o < 2) {
          m += d;
          mv += vec3f(f32(atomicLoad(&ra[n + 1u])), f32(atomicLoad(&ra[n + 2u])), f32(atomicLoad(&ra[n + 3u])));
        }
      }
    }
  }
  let k = pow(u.rdx / u.dx, 3.) * RHO;
  textureStore(dens, id, vec4f(s / 2048. / k, mv / max(m, 1.)));
}

// Every few frames particles are put in memory in the order of the 4x4x4 block they are in, because
// neighbours that lie apart in memory make every step slower.
fn block(x: vec3f) -> u32 {
  let c = vec3u((x - u.lo) / u.dx) >> vec3u(2u);
  let m = (u.n.xyz >> vec3u(2u)) + 1u;
  return (c.x * m.y + c.y) * m.z + c.z;
}

@compute @workgroup_size(256)
fn sclear(@builtin(global_invocation_id) id: vec3u) {
  if (id.x < arrayLength(&cnt)) {
    atomicStore(&cnt[id.x], 0u);
  }
}

@compute @workgroup_size(128)
fn scount(@builtin(global_invocation_id) id: vec3u) {
  if (id.x < u.count) {
    atomicAdd(&cnt[block(ps[id.x].x)], 1u);
  }
}

@compute @workgroup_size(1)
fn sscan() {
  var a = 0u;
  for (var i = 0u; i < arrayLength(&cnt); i++) {
    let c = atomicLoad(&cnt[i]);
    atomicStore(&cnt[i], a);
    a += c;
  }
}

@compute @workgroup_size(128)
fn smove(@builtin(global_invocation_id) id: vec3u) {
  if (id.x < u.count) {
    pb[atomicAdd(&cnt[block(ps[id.x].x)], 1u)] = ps[id.x];
  }
}
