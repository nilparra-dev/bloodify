// From raw frames to the picture: joins frames, blurs what moves, spreads the light and prints it.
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
@group(0) @binding(1) var now: texture_2d<f32>;
@group(0) @binding(2) var past: texture_2d<f32>;
@group(0) @binding(3) var smp: sampler;
@group(0) @binding(4) var motion: texture_2d<f32>;
@group(0) @binding(5) var near_: texture_2d<f32>;
@group(0) @binding(6) var wide_: texture_2d<f32>;
struct O {
  @builtin(position) p: vec4f,
  @location(0) uv: vec2f,
}

@vertex
fn vs(@builtin(vertex_index) i: u32) -> O {
  let q = vec2f(f32((i << 1u) & 2u), f32(i & 2u));
  var o: O;
  o.p = vec4f(q * 2. - 1., 0., 1.);
  o.uv = vec2f(q.x, 1. - q.y);
  return o;
}

fn soft(c: vec3f) -> vec3f {
  return c / (1. + max(c.r, max(c.g, c.b)));
}

fn hardc(c: vec3f) -> vec3f {
  return c / max(1. - max(c.r, max(c.g, c.b)), 1e-3);
}

/// Reads between pixels without the blur a plain read adds each time.
fn crisp(t: texture_2d<f32>, uv: vec2f) -> vec3f {
  let s = vec2f(textureDimensions(t));
  let x = uv * s;
  let c = floor(x - .5) + .5;
  let f = x - c;
  let w0 = f * (-.5 + f * (1. - .5 * f));
  let w1 = 1. + f * f * (-2.5 + 1.5 * f);
  let w2 = f * (.5 + f * (2. - 1.5 * f));
  let w3 = f * f * (-.5 + .5 * f);
  let m = w1 + w2;
  let a = (c - 1.) / s;
  let b = (c + w2 / m) / s;
  let e = (c + 2.) / s;
  let r = textureSampleLevel(t, smp, vec2f(b.x, a.y), 0.).rgb * m.x * w0.y + textureSampleLevel(t, smp, vec2f(a.x, b.y), 0.).rgb * w0.x * m.y + textureSampleLevel(t, smp, b, 0.).rgb * m.x * m.y + textureSampleLevel(t, smp, vec2f(e.x, b.y), 0.).rgb * w3.x * m.y + textureSampleLevel(t, smp, vec2f(b.x, e.y), 0.).rgb * m.x * w3.y;
  return max(r / (m.x * w0.y + w0.x * m.y + m.x * m.y + w3.x * m.y + m.x * w3.y), vec3f(0.));
}

/// What is bright enough to spill over the film, at a quarter of the size.
@fragment
fn bright(i: O) -> @location(0) vec4f {
  let e = 1. / vec2f(textureDimensions(now));
  var c = vec3f(0.);
  for (var k = 0; k < 4; k++) {
    let q = textureSampleLevel(now, smp, i.uv + (vec2f(f32(k & 1), f32(k >> 1)) * 2. - 1.) * e, 0.).rgb;
    let pk = max(q.r, max(q.g, q.b));
    c += q * (min(max(pk - .75, 0.), 7.) / max(pk, 1e-3));
  }
  return vec4f(c / 4., 1.);
}

fn blur(uv: vec2f, d: vec2f) -> vec4f {
  let e = d / vec2f(textureDimensions(now));
  var c = vec3f(0.);
  var w = 0.;
  for (var k = -8; k <= 8; k++) {
    let g = exp(-f32(k * k) / 26.);
    c += textureSampleLevel(now, smp, uv + e * f32(k), 0.).rgb * g;
    w += g;
  }
  return vec4f(c / w, 1.);
}

@fragment
fn blurx(i: O) -> @location(0) vec4f {
  return blur(i.uv, vec2f(1., 0.));
}

@fragment
fn blury(i: O) -> @location(0) vec4f {
  return blur(i.uv, vec2f(0., 1.));
}

/// Joins this frame with the ones before it, so a few rays per pixel add up to a clean picture.
@fragment
fn merge(i: O) -> @location(0) vec4f {
  let x = vec2i(i.p.xy);
  let s = vec2i(textureDimensions(now));
  // Paused and still: every frame counts the same, and the picture settles like a long exposure.
  if (v.reset < -.5) {
    let a = textureLoad(now, x, 0);
    return vec4f(hardc(mix(soft(textureLoad(past, x, 0).rgb), soft(a.rgb), 1. / (1. - v.reset))), a.a);
  }
  var m = vec3f(0.);
  var m2 = vec3f(0.);
  var c = vec4f(0.);
  var near = 99.;
  var best = x;
  for (var a = -1; a < 2; a++) {
    for (var b = -1; b < 2; b++) {
      let q = textureLoad(now, clamp(x + vec2i(a, b), vec2i(0), s - 1), 0);
      let z = soft(q.rgb);
      m += z;
      m2 += z * z;
      if (a == 0 && b == 0) {
        c = vec4f(z, q.a);
      }
      if (q.a < near) {
        near = q.a;
        best = clamp(x + vec2i(a, b), vec2i(0), s - 1);
      }
    }
  }
  m /= 9.;
  let sd = sqrt(max(m2 / 9. - m * m, vec3f(0.)));
  let pu = i.uv + textureLoad(motion, best, 0).xy;
  if (v.reset > .5 || any(pu < vec2f(0.)) || any(pu > vec2f(1.))) {
    return vec4f(hardc(c.rgb), c.a);
  }
  let h = soft(crisp(past, pu));
  let k = clamp(h, m - sd * 1.15, m + sd * 1.15);
  let moved = length(h - k);
  return vec4f(hardc(mix(k, c.rgb, clamp(.09 + moved * 1.6, .09, .5))), c.a);
}

fn tone(x: vec3f) -> vec3f {
  let a = min(x.r, min(x.g, x.b));
  let o = select(.04, a - 6.25 * a * a, a < .08);
  var c = x - o;
  let pk = max(c.r, max(c.g, c.b));
  if (pk < .76) {
    return c;
  }
  let d = .24;
  let np = 1. - d * d / (pk + d - .76);
  c *= np / pk;
  return mix(c, vec3f(np), 1. - 1. / (.15 * (pk - np) + 1.));
}

@fragment
fn finish(i: O) -> @location(0) vec4f {
  let e = 1. / vec2f(textureDimensions(now));
  let sz = vec2f(textureDimensions(now));
  var c = crisp(now, i.uv);
  // Half a turn of shutter: each pixel smears along the fastest thing near it.
  var mo = textureLoad(motion, vec2i(i.uv * sz), 0).xy;
  for (var k = 0; k < 9; k++) {
    let a = f32(k) * 2.39996;
    let q = textureLoad(motion, clamp(vec2i(i.uv * sz + vec2f(cos(a), sin(a)) * (3. + f32(k) * 1.6)), vec2i(0), vec2i(sz) - 1), 0).xy;
    if (dot(q * sz, q * sz) > dot(mo * sz, mo * sz)) {
      mo = q;
    }
  }
  let ln = length(mo * sz);
  let own = smoothstep(.2, .6, length(textureLoad(motion, vec2i(i.uv * sz), 0).xy * sz) / max(ln, 1e-3));
  if (ln > .8) {
    mo *= min(1., 34. / ln) * .55;
    let jt = fract(52.9829189 * fract(dot(i.p.xy, vec2f(.06711056, .00583715)))) - .5;
    var a = vec3f(0.);
    for (var k = 0; k < 11; k++) {
      let q = i.uv + mo * ((f32(k) + jt) / 10. - .5);
      let mq = textureLoad(motion, clamp(vec2i(q * sz), vec2i(0), vec2i(sz) - 1), 0).xy * sz;
      a += min(mix(c, textureSampleLevel(now, smp, q, 0.).rgb, max(own, smoothstep(.2, .6, length(mq) / ln))), vec3f(6.));
    }
    c = a / 11.;
  }
  // Sharpened up to what its neighbours allow, so edges never ring.
  if (ln < 2.5) {
    let q0 = textureSampleLevel(now, smp, i.uv + vec2f(e.x, 0.), 0.).rgb;
    let q1 = textureSampleLevel(now, smp, i.uv - vec2f(e.x, 0.), 0.).rgb;
    let q2 = textureSampleLevel(now, smp, i.uv + vec2f(0., e.y), 0.).rgb;
    let q3 = textureSampleLevel(now, smp, i.uv - vec2f(0., e.y), 0.).rgb;
    let mid = textureSampleLevel(now, smp, i.uv, 0.).rgb;
    c = clamp(c + (c - (q0 + q1 + q2 + q3) * .25) * .8, min(mid, min(min(q0, q1), min(q2, q3))), max(mid, max(max(q0, q1), max(q2, q3))));
  }
  // Film: light spills into its surroundings, corners fall off, and strong red burns towards orange.
  c += textureSampleLevel(near_, smp, i.uv, 0.).rgb * .16 + textureSampleLevel(wide_, smp, i.uv, 0.).rgb * vec3f(.32, .20, .19);
  let vg = (i.uv - .5) * vec2f(1., .82);
  c *= mix(1., 1. - 1.25 * dot(vg, vg), .75);
  c = pow(max(c * 1.42, vec3f(0.)), vec3f(1.10));
  c += vec3f(0., .050, .044) * max(c.r - .42, 0.);
  c = tone(c);
  let s = select(1.055 * pow(c, vec3f(1. / 2.4)) - .055, c * 12.92, c < vec3f(.0031308));
  let l = dot(s, vec3f(.3, .6, .1));
  let g0 = floor(i.p.xy);
  let sd = vec3f(g0, v.frame % 61.);
  let gr = fract(sin(dot(sd, vec3f(12.9898, 78.233, 37.719))) * 43758.5453) + fract(sin(dot(sd, vec3f(39.346, 11.135, 83.155))) * 24634.6345) - 1.;
  return vec4f(s + vec3f(4., 4., 5.) / 255. * (1. - l) + gr * (.012 + .026 * sqrt(max(s.r, l)) * (1. - max(s.r, l))), 1.);
}
