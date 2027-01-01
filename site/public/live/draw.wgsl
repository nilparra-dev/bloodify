// Draws the room: the speaker, the blood, the tube and the walls, one ray for each pixel.
struct V {
  eye: vec3f,
  fov: f32,
  right: vec3f,
  aspect: f32,
  up: vec3f,
  zc: f32,
  fwd: vec3f,
  frame: f32,
  lo: vec3f,
  cell: f32,
  size: vec3f,
  lens: f32,
  peye: vec3f,
  pfov: f32,
  pright: vec3f,
  jx: f32,
  pup: vec3f,
  jy: f32,
  pfwd: vec3f,
  reset: f32,
  dt: f32,
  vc: f32,
  kick: f32,
  time: f32,
  light: f32,
  ceiling: f32,
  shift: vec2f,
}

@group(0) @binding(0) var<uniform> v: V;
@group(0) @binding(1) var dens: texture_3d<f32>;
@group(0) @binding(2) var smp: sampler;
@group(0) @binding(3) var<storage, read> stain: array<vec2f>;
struct O {
  @builtin(position) p: vec4f,
  @location(0) uv: vec2f,
}

@vertex
fn vs(@builtin(vertex_index) i: u32) -> O {
  let q = vec2f(f32((i << 1u) & 2u), f32(i & 2u));
  var o: O;
  o.p = vec4f(q * 2. - 1., 0., 1.);
  o.uv = q * 2. - 1.;
  return o;
}

// --- noise ---
fn h3(p: vec3f) -> f32 {
  var q = fract(p * .1031);
  q += dot(q, q.zyx + 31.32);
  return fract((q.x + q.y) * q.z);
}

fn vn(p: vec3f) -> f32 {
  let i = floor(p);
  let f = fract(p);
  let w = f * f * (3. - 2. * f);
  return mix(mix(mix(h3(i), h3(i + vec3f(1, 0, 0)), w.x), mix(h3(i + vec3f(0, 1, 0)), h3(i + vec3f(1, 1, 0)), w.x), w.y), mix(mix(h3(i + vec3f(0, 0, 1)), h3(i + vec3f(1, 0, 1)), w.x), mix(h3(i + vec3f(0, 1, 1)), h3(i + vec3f(1, 1, 1)), w.x), w.y), w.z);
}

fn fbm(p: vec3f) -> f32 {
  return vn(p) * .5 + vn(p * 2.03 + 7.1) * .27 + vn(p * 4.1 + 3.7) * .15 + vn(p * 8.3) * .08;
}

fn ign(p: vec2f, k: f32) -> f32 {
  let q = p + k * vec2f(37.7, 17.3);
  return fract(52.9829189 * fract(dot(q, vec2f(.06711056, .00583715))) + (v.frame % 1024.) * (.61803399 + k * .1369));
}

// --- blood ---
const ISO = .42;
fn D(p: vec3f) -> f32 {
  return textureSampleLevel(dens, smp, (p - v.lo) / v.size, 0.).r;
}

fn bloodN(p: vec3f) -> vec3f {
  let e = v.cell * 1.2;
  return -normalize(vec3f(D(p + vec3f(e, 0, 0)) - D(p - vec3f(e, 0, 0)), D(p + vec3f(0, e, 0)) - D(p - vec3f(0, e, 0)), D(p + vec3f(0, 0, e)) - D(p - vec3f(0, 0, e))) + 1e-5);
}

// --- speaker: a real driver, face up on its magnet ---
fn paper(r: f32) -> f32 {
  let c = -.34 + pow(clamp(r, .2, .78) - .2, .9) / .6124 * .34;
  if (r < .27) {
    return max(c, sqrt(max(.1089 - r * r, 0.)) - .456);
  }
  return c;
}

fn top(r: f32) -> f32 {
  var h = paper(r) + v.zc * (1. - smoothstep(.76, .97, r));
  let q = .0081 - (r - .87) * (r - .87);
  if (r > .775) {
    h = max(h, sqrt(max(q, 0.)) * .82 + v.zc * (1. - smoothstep(.76, .97, r)));
  }
  h += .007 * exp(-pow((r - .268) / .006, 2.)) + .004 * exp(-pow((r - .776) / .006, 2.));
  return h;
}

fn rbox(p: vec2f, c: vec2f, b: vec2f, r: f32) -> f32 {
  let q = abs(p - c) - b + r;
  return length(max(q, vec2f(0.))) + min(max(q.x, q.y), 0.) - r;
}

const PI = 3.14159265;
struct M {
  d: f32,
  k: u32,
}

fn add(a: M, d: f32, k: u32) -> M {
  if (d < a.d) {
    return M(d, k);
  }
  return a;
}

fn map(p: vec3f) -> M {
  let r = length(p.xy);
  let rz = vec2f(r, p.z);
  var m = M(p.z + .86, 9u);
  if (r > 1.6 || p.z > 1.8) {
    return m;
  }
  if (r < .985) {
    let t = (p.z - top(r)) * select(.72, .55, r > .775);
    let back = (paper(min(r, .78)) - .05 - p.z) * .7;
    m = add(m, max(max(t, back), r - .972), select(select(1u, 2u, r > .776), 3u, r < .268));
  }
  // flange with a gasket on its inner edge and eight socket screws sunk in it
  let s = PI / 4.;
  if (r > .90 || p.z > .12) {
    let a = atan2(p.y, p.x) - .2;
    let ak = a - s * round(a / s);
    let q = vec3f(r * cos(ak) - 1.046, r * sin(ak), p.z);
    let br = length(q.xy);
    var fl = rbox(rz, vec2f(1.038, -.012), vec2f(.084, .046), .011);
    fl = max(fl, -rbox(vec2f(br, p.z), vec2f(0., .04), vec2f(.040, .030), .003));
    m = add(m, fl, 4u);
    m = add(m, rbox(rz, vec2f(.972, .036), vec2f(.018, .012), .008), 5u);
    if (br < .12) {
      let ha = atan2(q.y, q.x);
      let hs = PI / 3.;
      let hx = br * cos(ha - hs * round(ha / hs));
      var b = rbox(vec2f(br, p.z), vec2f(0., .012), vec2f(.031, .016), .004);
      b = max(b, -max(hx - .0165, .006 - p.z));
      m = add(m, b, 6u);
    }
  } else {
    m = add(m, .952 - r, 4u);
  }
  // basket and magnet
  if (p.z < 0.) {
    let ab = atan2(p.y, p.x) - .2 + s * .5;
    let bk = ab - s * round(ab / s);
    let bx = vec2f(r * cos(bk), r * sin(bk));
    let t = clamp((-.05 - p.z) / .50, 0., 1.);
    let cx = mix(1.05, .56, t * t * .35 + t * .65);
    m = add(m, max(length(max(abs(vec2f(bx.x - cx, bx.y)) - vec2f(.012, .058 - .012 * t), vec2f(0.))) - .012, max(p.z + .04, -.60 - p.z)) * .8, 4u);
    m = add(m, rbox(rz, vec2f(.30, -.575), vec2f(.30, .022), .008), 4u);
    m = add(m, rbox(rz, vec2f(.28, -.70), vec2f(.28, .098), .014), 7u);
    m = add(m, rbox(rz, vec2f(.265, -.832), vec2f(.265, .028), .008), 8u);
  }
  return m;
}

fn mapN(p: vec3f, e: f32) -> vec3f {
  let k = vec2f(1., -1.);
  return normalize(k.xyy * map(p + k.xyy * e).d + k.yyx * map(p + k.yyx * e).d + k.yxy * map(p + k.yxy * e).d + k.xxx * map(p + k.xxx * e).d);
}

// --- the red room: one tube above the speaker, bare walls, a little haze, and cold light under a door ---
/// A soft-edged pane of light at a longitude and latitude.
fn sbox(d: vec3f, lon: f32, lat: f32, w: f32, h: f32, soft: f32) -> f32 {
  let la = degrees(asin(clamp(d.z, -1., 1.)));
  let lo = degrees(atan2(d.x, d.y));
  let x = ((lo - lon + 540.) % 360. - 180.) * cos(radians(min(abs(la), 75.)));
  let y = la - lat;
  let e = (1. - smoothstep(w * .5 - soft, w * .5 + soft, abs(x))) * (1. - smoothstep(h * .5 - soft, h * .5 + soft, abs(y)));
  let c = vec2f(x / w, y / h);
  return e * (.62 + .75 * exp(-dot(c, c) * 7.));
}

const TA = vec3f(-1.75, 2.45, 1.52);
const TB = vec3f(.95, 2.70, 1.60);
const TR = .032;
const RED = vec3f(1., .020, .034);
const HOT = vec3f(1., .105, .135);
const COLD = vec3f(.42, .60, .82);
var<private> P0: vec3f;
var<private> LI: vec3f;
var<private> A0: vec3f;
var<private> A1: vec3f;
var<private> A2: vec3f;
/// How near a ray passes to the tube: distance, and how far along the ray.
fn nearTube(o: vec3f, d: vec3f) -> vec2f {
  let u = TB - TA;
  let w = o - TA;
  let b = dot(d, u);
  let c = dot(u, u);
  let e = dot(d, w);
  let f = dot(u, w);
  let k = c - b * b;
  let s = clamp((f - b * e) / max(k, 1e-4), 0., 1.);
  let t = max(b * s - e, 0.);
  return vec2f(length(w + d * t - u * s), t);
}

fn tube(o: vec3f, d: vec3f, rough: f32) -> vec3f {
  let q = nearTube(o, d);
  let w = TR + rough * q.y * .42;
  let a = 1. - smoothstep(w * .55, w * 1.5 + .004, q.x);
  return (HOT * 46. * a * pow(TR / w, 1.15) + RED * .55 * exp(-q.x * 9. / (1. + rough * 4.))) * v.light;
}

fn cold(d: vec3f, s: f32) -> vec3f {
  return vec3f(.66, .80, .94) * (1.2 * sbox(d, 58., 26., 5., 44., s) + .8 * sbox(d, 68., 26., 2.4, 44., s) + .8 * sbox(d, -96., 30., 7., 40., s) + .5 * sbox(d, 160., 40., 9., 26., s));
}

/// The wall behind the tube as wet things mirror it: brightest near the tube, broken by pipes and stains.
fn wallGlow(d: vec3f) -> vec3f {
  let q = d.xz / max(d.y, .12);
  let f = step(.05, d.y);
  let g = exp(-pow((q.y - .52) / .40, 2.)) * exp(-pow((q.x + .12) / 1.05, 2.));
  let pipes = 1. - .8 * smoothstep(.030, .018, abs(fract(q.x * 1.35 + .2) - .5) * .74);
  let pat = .55 + .8 * vn(vec3f(q * 5., 3.));
  return RED * f * g * pipes * pat * 5.2 * v.light;
}

fn env(d: vec3f, rough: f32) -> vec3f {
  let up = smoothstep(-.6, .9, d.z);
  let r = RED * v.light * (.03 + .07 * exp(-pow((d.z - .25) / .42, 2.)) * (.6 + .4 * d.y)) + vec3f(.0015, .0022, .0032) * up;
  return r + tube(P0, d, rough) + cold(d, 2. + rough * 42.) / (1. + rough * 2.);
}

fn lamps(d: vec3f) -> vec3f {
  let r = RED * v.light * (.016 + .075 * exp(-pow((d.z - .25) / .42, 2.)) * (.6 + .4 * d.y));
  return r + wallGlow(d) + tube(P0, d, .008) * (1. + .35 * v.kick) + cold(d, .8) * 17.;
}

/// Sets the light that reaches `p`: a point of the tube picked at random, so its shadows are as soft as its length.
fn lightAt(p: vec3f, j: f32) -> vec3f {
  P0 = p;
  let q = mix(TA, TB, j) - p;
  let dd = dot(q, q);
  let l = q / sqrt(dd);
  let al = normalize(TB - TA);
  let red = RED * 14.5 / dd * sqrt(max(1. - pow(dot(l, al), 2.), 0.)) * v.light * (1. + .10 * v.kick);
  LI = red;
  A0 = RED * .62 * v.light + vec3f(.026, .040, .058);
  A1 = RED * 1.5 * v.light;
  A2 = COLD * 1.15;
  return l;
}

/// Light the haze sends to the eye, summed along the ray for three points of the tube.
fn haze(o: vec3f, d: vec3f, t: f32) -> vec3f {
  var s = 0.;
  for (var i = 0; i < 3; i++) {
    let c = mix(TA, TB, .16 + .34 * f32(i)) - o;
    let b = dot(c, d);
    let h = sqrt(max(dot(c, c) - b * b, .0025));
    s += (atan2(t - b, h) + atan2(b, h)) / h;
  }
  let m = o + d * min(t, 6.5);
  return RED * s * .0016 * v.light * (.72 + .56 * vn(m * .8 + vec3f(v.time * .05, 0., v.time * .03)));
}

fn walls(o: vec3f, d: vec3f) -> f32 {
  let s = 7.5;
  let b = vec2f(select(-s, s, d.x > 0.), select(-s, s, d.y > 0.));
  let t = (b - o.xy) / d.xy;
  return min(select(1e9, t.x, t.x > 0.), select(1e9, t.y, t.y > 0.));
}

fn wall(p: vec3f, d: vec3f) -> vec3f {
  let n = select(vec3f(-sign(p.x), 0., 0.), vec3f(0., -sign(p.y), 0.), abs(p.y) > abs(p.x));
  let q = mix(TA, TB, .5) - p;
  let dd = dot(q, q);
  let f = fbm(p * 1.3) * .7 + fbm(p * 7.) * .3;
  let seam = smoothstep(.0, .012, abs(fract(p.z * .55 + .1) - .5) * 1.8);
  let base = smoothstep(-.86, -.2, p.z) * .5 + .5;
  return vec3f(.17) * (.35 + .9 * f) * (.7 + .3 * seam) * base * (RED * 5. * v.light * max(dot(n, q / sqrt(dd)), 0.) / dd + RED * .010 * v.light + vec3f(.0006, .0009, .0014));
}

/// Light that reaches `p` along `d`: blood stops most of it, the speaker all of it.
fn visible(p: vec3f, d: vec3f, j: f32) -> f32 {
  var tr = 1.;
  var t = .012;
  for (var i = 0; i < 16; i++) {
    let q = p + d * t;
    if (q.z > .15) {
      break;
    }
    let m = map(q).d;
    if (m < .0015) {
      return 0.;
    }
    t += clamp(m, .014, .16);
  }
  let st = .062;
  for (var i = 0; i < 14; i++) {
    let q = p + d * (.02 + st * (f32(i) + j));
    if (q.z > v.ceiling) {
      break;
    }
    tr *= exp(-smoothstep(.15, .6, D(q)) * 2.6);
    if (tr < .03) {
      return 0.;
    }
  }
  return tr;
}

fn occl(p: vec3f, n: vec3f) -> vec2f {
  var o = 0.;
  var b = 0.;
  for (var i = 1; i < 6; i++) {
    let h = .022 * f32(i * i) * .55 + .008;
    let q = p + n * h;
    o += max(0., h - map(q).d) * 1.6 / (h * 5.);
    let dd = smoothstep(.1, .55, D(q));
    b += dd / (f32(i) * 2.2);
  }
  return vec2f(clamp(1. - o, 0., 1.), clamp(1. - b * .75, 0., 1.));
}

struct Hit {
  t: f32,
  k: u32,
}

fn hitBox(o: vec3f, d: vec3f) -> vec2f {
  let hi = vec3f(1.12, 1.12, v.ceiling - .03);
  let i = 1. / d;
  let a = (vec3f(-1.12, -1.12, -.43) - o) * i;
  let b = (hi - o) * i;
  let mn = min(a, b);
  let mx = max(a, b);
  return vec2f(max(0., max(mn.x, max(mn.y, mn.z))), min(mx.x, min(mx.y, mx.z)));
}

fn trace(o: vec3f, d: vec3f, far: f32, j: f32, steps: i32, st0: f32) -> Hit {
  var res = Hit(-1., 0u);
  var lim = far;
  var t = 0.;
  if (o.z > .16) {
    t = max(0., (.16 - o.z) / min(d.z, -1e-4));
    if (d.z >= 0.) {
      t = far;
    }
  }
  for (var i = 0; i < steps; i++) {
    if (t >= far) {
      break;
    }
    let m = map(o + d * t);
    if (m.d < .0007 * max(t, .4)) {
      res = Hit(t, m.k);
      lim = t;
      break;
    }
    t += m.d;
  }
  let b = hitBox(o, d);
  var x = b.x + st0 * j;
  let end = min(b.y, lim);
  var last = b.x;
  for (var i = 0; i < 190; i++) {
    if (x > end) {
      break;
    }
    let q = D(o + d * x);
    if (q > ISO) {
      var a = last;
      var c = x;
      for (var k = 0; k < 7; k++) {
        let mm = (a + c) * .5;
        if (D(o + d * mm) > ISO) {
          c = mm;
        } else {
          a = mm;
        }
      }
      return Hit(c, 100u);
    }
    last = x;
    x += select(st0, st0 * 2.1, q < .002);
  }
  return res;
}

fn stainAt(p: vec2f) -> vec2f {
  let g = clamp((p / 1.13 * .5 + .5) * 512. - .5, vec2f(0.), vec2f(510.));
  let i = vec2u(g);
  let f = fract(g);
  let k = i.y * 512u + i.x;
  return mix(mix(stain[k], stain[k + 1u], f.x), mix(stain[k + 512u], stain[k + 513u], f.x), f.y);
}

struct S {
  c: vec3f,
}

/// Colour of a hard surface seen from `d`. `full` adds shadows and reflections of the scene.
fn hard(p: vec3f, d: vec3f, k: u32, L: vec3f, j: f32, full: bool) -> vec3f {
  var n = mapN(p, .0011);
  let r = length(p.xy);
  let rd = vec3f(p.xy / max(r, 1e-4), 0.);
  let tg = vec3f(-rd.y, rd.x, 0.);
  var alb = vec3f(.02);
  var rough = .5;
  var F0 = .04;
  var spec = 1.;
  var metal = vec3f(0.);
  var wet = 0.;
  // pressed paper: long fibres, faint rings, a little fuzz
  if (k == 1u || k == 3u) {
    let an = atan2(p.y, p.x);
    let f1 = vn(vec3f(an * 95., r * 34., 1.));
    let f2 = vn(vec3f(p.xy * 150., 3.));
    let f3 = fbm(vec3f(p.xy * 21., 5.));
    let ring = sin(r * 212.) * smoothstep(.29, .33, r) * f32(k == 1u);
    let g = vec2f(vn(vec3f(p.xy * 150. + vec2f(.6, 0.), 3.)) - f2, vn(vec3f(p.xy * 150. + vec2f(0., .6), 3.)) - f2);
    n = normalize(n + rd * ring * .075 + vec3f(g, 0.) * .30 + tg * (f1 - .5) * .10);
    alb = vec3f(.77, .705, .625) * (.86 + .12 * f3 + .07 * f1 + .05 * f2);
    alb *= 1. - .30 * exp(-pow((r - .268) / .007, 2.)) - .24 * exp(-pow((r - .776) / .008, 2.));
    if (h3(floor(p * 190.)) > .9965) {
      alb *= .55;
    }
    rough = .85;
    spec = .25;
  } else if (k == 2u || k == 5u) {
    // rubber: dull, with dust in it
    let f = vn(p * 210.);
    let g = vec3f(vn(p * 210. + vec3f(.5, 0, 0)) - f, vn(p * 210. + vec3f(0, .5, 0)) - f, 0.);
    n = normalize(n + g * .16);
    let dust = smoothstep(.50, .80, fbm(p * 13.)) * .012 * max(n.z, 0.) + .10 * f32(h3(floor(p * 230.)) > .9975);
    alb = vec3f(.0135, .013, .013) + dust;
    rough = .44 + .1 * f;
  } else if (k == 4u || k == 8u) {
    // cast metal under black powder paint
    let f = vn(p * 165.);
    let g = vec3f(vn(p * 165. + vec3f(.5, 0, 0)) - f, vn(p * 165. + vec3f(0, .5, 0)) - f, vn(p * 165. + vec3f(0, 0, .5)) - f);
    n = normalize(n + g * .34);
    alb = vec3f(.0125) * (.7 + .6 * fbm(p * 9.));
    rough = .34 + .12 * f;
    F0 = .05;
    let wear = f32(k == 4u && p.z > -.07) * smoothstep(.70, .78, fbm(p * 31.)) * smoothstep(1.105, 1.119, r);
    metal = vec3f(.50, .48, .45) * wear * .35;
    if (p.z < -.07) {
      spec = .35;
    }
  } else if (k == 6u) {
    let c = vn(vec3f(p.xy * 420., p.z * 60.));
    n = normalize(n + (c - .5) * .10 * tg);
    metal = vec3f(.21, .205, .20);
    alb = vec3f(0.);
    rough = .22 + .16 * c;
  }
  else if (k == 7u) {
    alb = vec3f(.018, .017, .0165) * (.7 + .5 * vn(p * 60.));
    rough = .55;
  }
  else if (k == 9u) {
    let sm = fbm(vec3f(p.xy * 2.3, 1.));
    alb = vec3f(.0045);
    rough = .13 + .14 * sm;
    F0 = .022;
    spec = .55;
  }
  // blood that ran over it: a stain that dries, and a film that shines while it is wet
  if (k != 9u && p.z > -.36 && n.z > .1) {
    let st = stainAt(p.xy);
    let e = fbm(vec3f(p.xy * 34., 9.));
    let onp = k == 1u || k == 3u;
    var a = smoothstep(.36, .52, st.x + (e - .5) * .30);
    if (onp) {
      a *= .97;
      a = min(1., a * (1. + .35 * exp(-pow((st.x + (e - .5) * .30 - .46) / .05, 2.))));
    }
    else {
      let c1 = p.xy * 31.;
      let ci = floor(c1);
      let o = vec2f(h3(vec3f(ci, 1.)), h3(vec3f(ci, 2.))) * .4 + .3;
      let dv = fract(c1) - o;
      let bd0 = length(dv * (1. + .35 * (vec2f(h3(vec3f(ci, 5.)), h3(vec3f(ci, 6.))) - .5)));
      let rr0 = (.05 + .25 * pow(h3(vec3f(ci, 3.)), 2.2)) * smoothstep(.25, .7, st.x);
      let bd = bd0 / max(rr0, 1e-3);
      let on = f32(bd < 1. && h3(vec3f(ci, 4.)) > .45);
      a = on;
      if (on > .5) {
        n = normalize(vec3f(dv / rr0 * .9, sqrt(max(1. - bd * bd * .92, .04))));
        rough = .06;
      }
    }
    wet = select(a, st.y * smoothstep(.25, .6, st.y + (e - .5) * .3), onp);
    alb = mix(alb, mix(vec3f(.060, .0052, .0038), vec3f(.082, .0012, .0018), wet) * (.75 + .5 * e) * select(.42, 1., r < .78), a * .97);
    rough = mix(rough, .09, wet);
    spec = mix(spec, 1., wet);
    F0 = mix(F0, .045, wet);
    metal *= 1. - a;
  }
  let oc = occl(p + n * .002, n);
  var sh = 1.;
  if (full) {
    sh = visible(p + n * .006, L, j);
  }
  let ao = oc.x * oc.y;
  let bounce = vec3f(.30, .006, .008) * (1. - oc.y) * .55 * A0;
  var c = alb * (max(dot(n, L), 0.) * 1.30 * sh * LI + (max(dot(n, vec3f(-.77, -.36, .53)), 0.) * .16 * A1 + max(dot(n, vec3f(.80, -.30, .52)), 0.) * .09 * A2 + (.022 + .03 * max(n.z, 0.)) * A0) * ao) + alb * bounce;
  let nv = max(dot(n, -d), 0.);
  let rr = reflect(d, n);
  let fr = (F0 + (1. - F0) * pow(1. - nv, 5.) * (1. - rough * .8)) * spec;
  var e = mix(env(rr, rough), lamps(rr), smoothstep(.16, .08, rough) * f32(k != 9u)) * ao * mix(1., .35 + .65 * sh, .7);
  if (full && (k == 9u || wet > .35)) {
    let h = trace(p + n * .004, rr, 2.6, j, 40, .05);
    if (h.k == 100u) {
      e = mix(vec3f(.05, .0012, .002), vec3f(.02, .0006, .001), rough * 3.);
      let bn = bloodN(p + rr * h.t);
      e = e * A0 + env(reflect(rr, bn), .2) * .05 + vec3f(.10, .0015, .002) * max(dot(bn, L), 0.) * LI;
    } else if (h.k > 0u && h.k != 9u) {
      let q = p + rr * h.t;
      let qr = length(q.xy);
      e = select(vec3f(.006) * A0, vec3f(.30, .27, .24) * (.4 + .6 * sh) * LI, qr < .776 && q.z > -.36);
    }
  }
  c += e * (vec3f(fr) + metal * (.65 + .35 * pow(1. - nv, 5.)));
  if (k == 9u) {
    let cs = .25 + .75 * smoothstep(.45, 1.35, r);
    // The floor is worn concrete, damp in patches that mirror the tube.
    {
      let w = fbm(vec3f(p.xy * .9, 2.));
      let g = fbm(vec3f(p.xy * 6.5, 4.));
      let damp = smoothstep(.46, .60, w);
      let nd = normalize(vec3f((vec2f(vn(vec3f(p.xy * 9. + vec2f(.5, 0.), 1.)), vn(vec3f(p.xy * 9. + vec2f(0., .5), 1.))) - vn(vec3f(p.xy * 9., 1.))) * mix(.16, .015, damp), 1.));
      let r2 = reflect(d, nd);
      let ff = .03 + .97 * pow(1. - max(dot(nd, -d), 0.), 5.);
      let red = vec3f(.050) * exp(-r * r * .085) * (.35 + 1.2 * g) * mix(1., .55, damp) * (max(L.z, 0.) * 1.3 * sh * LI + A0 * .04) + env(r2, mix(.30, .035, damp)) * ff * mix(.2, .55, damp) * ao * exp(-r * r * .05);
      c = red * cs;
    }
  }
  // Edges thinner than a pixel would glitter in the cold light.
  if (wet < .35 && k != 9u) {
    c = min(c, vec3f(2., .20, .22));
  }
  if (p.z < -.07 && k != 1u && k != 3u && k != 9u) {
    c = min(c, vec3f(1.) * (mix(.10, .022, smoothstep(-.10, -.30, p.z)) * (RED * 3. * v.light + .06)));
  }
  return c;
}

fn blood(p: vec3f, d: vec3f, L: vec3f, j: f32) -> vec3f {
  var n = bloodN(p);
  let q0 = p * 46. + vec3f(0., 0., v.time * .9);
  let r0 = vn(q0);
  n = normalize(n + vec3f(vn(q0 + vec3f(.6, 0, 0)) - r0, vn(q0 + vec3f(0, .6, 0)) - r0, vn(q0 + vec3f(0, 0, .6)) - r0) * .05);
  let nv = max(dot(n, -d), 0.);
  let F = .028 + .972 * pow(1. - nv, 5.);
  let ri = refract(d, n, 1. / 1.36);
  var deep = 0.;
  for (var i = 0; i < 7; i++) {
    deep += smoothstep(.2, .55, D(p + ri * (.008 + .027 * (f32(i) + j)))) * .027;
  }
  var back = 0.;
  for (var i = 0; i < 5; i++) {
    back += smoothstep(.2, .55, D(p + L * (.010 + .036 * (f32(i) + j)))) * .036;
  }
  // Cells scatter the red a few millimetres and swallow the rest: thin edges glow, deep blood is almost black.
  let ab = vec3f(11., 120., 104.);
  let sh = visible(p + n * .03, L, j);
  let oc = occl(p + n * .012, n);
  let thin = exp(-ab * deep * .75);
  let body = (vec3f(.0165, .00018, .00042) + vec3f(.135, .0016, .0024) * thin) * .80;
  let wrap = max((dot(n, L) + .28) / 1.28, 0.);
  let amb = (max(dot(n, vec3f(-.77, -.36, .53)), 0.) * .26 * A1 + max(dot(n, vec3f(.80, -.30, .52)), 0.) * .30 * A2 + (.035 + .05 * max(n.z, 0.)) * A0) * (.25 + .75 * oc.y);
  var c = body * (wrap * 1.75 * sh * LI + amb);
  c += LI * vec3f(1., .012, .014) * exp(-ab * back * vec3f(2.6, .7, .7)) * (.03 + .30 * pow(1. - nv, 2.5)) * (.15 + .85 * sh) * 1.55;
  if (deep < .045) {
    let q = p + ri * .05;
    let r = length(q.xy);
    if (r < .776 && q.z < top(r) + .03) {
      c += vec3f(.55, .48, .41) * exp(-ab * (deep + .010) * 1.1) * .55 * (.2 + .8 * sh) * LI;
    }
  }
  let rr = reflect(d, n);
  var e = lamps(rr);
  let h = trace(p + n * .032, rr, 1.15, j, 20, .046);
  if (h.k == 100u) {
    let q = p + n * .032 + rr * h.t;
    let m = bloodN(q);
    let r2 = reflect(rr, m);
    P0 = q;
    e = vec3f(.020, .0003, .0006) * A0 + vec3f(.10, .0010, .0018) * max(dot(m, L), 0.) * LI + lamps(r2) * (.028 + .972 * pow(1. - max(dot(m, -rr), 0.), 5.));
  } else if (h.k > 0u) {
    let q = p + n * .032 + rr * h.t;
    let r = length(q.xy);
    let st = stainAt(q.xy).x;
    e = select(vec3f(.006) * A0, LI * mix(vec3f(.62, .56, .49), vec3f(.10, .003, .004), smoothstep(.35, .6, st)) * (.06 + .62 * max(dot(mapN(q, .004), L), 0.)), r < .776 && q.z > -.36);
  }
  return c + min(e * F, vec3f(9.)) * 1.1;
}

struct F2 {
  @location(0) c: vec4f,
  @location(1) m: vec2f,
}

fn screen(q: vec3f, eye: vec3f, r: vec3f, u: vec3f, f: vec3f, fov: f32) -> vec2f {
  let e = q - eye;
  let z = max(dot(e, f), 1e-3);
  return vec2f(dot(e, r) / (z * fov * v.aspect), dot(e, u) / (z * fov)) * vec2f(.5, -.5) + .5 + v.shift * vec2f(.5, -.5);
}

@fragment
fn fs(i: O) -> F2 {
  let j = ign(i.p.xy, 0.);
  let j2 = ign(i.p.xy, 1.);
  let j3 = ign(i.p.xy, 2.);
  var out: F2;
  let uv = vec2f((i.uv.x + v.jx - v.shift.x) * v.aspect, i.uv.y + v.jy - v.shift.y) * v.fov;
  var d = normalize(v.fwd + v.right * uv.x + v.up * uv.y);
  var o = v.eye;
  let a = 6.2831853 * j2;
  let rad = sqrt(j3) * v.lens;
  let foc = o + d * (length(v.eye - vec3f(0., 0., .05)) / dot(d, v.fwd));
  o += (v.right * cos(a) + v.up * sin(a)) * rad;
  d = normalize(foc - o);
  let tw = walls(o, d);
  var h = trace(o, d, min(24., tw), j, 120, .0125);
  let far = h.k == 0u;
  if (far) {
    h.t = min(tw, 23.);
  }
  let p = v.eye + normalize(v.fwd + v.right * (i.uv.x - v.shift.x) * v.aspect * v.fov + v.up * (i.uv.y - v.shift.y) * v.fov) * h.t;
  var was = p;
  let x = o + d * h.t;
  var c: vec3f;
  let L = lightAt(x, j2);
  if (far) {
    c = wall(x, d);
  } else if (h.k == 100u) {
    c = blood(x, d, L, j);
    was -= clamp(textureSampleLevel(dens, smp, (x - v.lo) / v.size, 0.).gba, vec3f(-6.), vec3f(6.)) * v.dt;
  } else {
    c = hard(x, d, h.k, L, j, true);
    if (h.k < 4u) {
      was.z -= v.vc * v.dt * (1. - smoothstep(.76, .97, length(x.xy)));
    }
  }
  P0 = o;
  let nt = nearTube(o, d);
  if (nt.y < h.t) {
    c += tube(o, d, 0.);
  }
  c += haze(o, d, h.t);
  out.c = vec4f(min(c, vec3f(30.)), h.t);
  out.m = screen(was, v.peye, v.pright, v.pup, v.pfwd, v.pfov) - (i.uv * vec2f(.5, -.5) + .5);
  return out;
}
