// What the blood leaves on the speaker: a map of stain and wetness seen from above.
struct U {
  lo: vec3f,
  zc: f32,
  size: vec3f,
  dt: f32,
}

@group(0) @binding(0) var<uniform> u: U;
@group(0) @binding(1) var dens: texture_3d<f32>;
@group(0) @binding(2) var smp: sampler;
@group(0) @binding(3) var<storage, read_write> st: array<vec2f>;
fn paper(r: f32) -> f32 {
  if (r > .78) {
    let q = .0081 - (r - .87) * (r - .87);
    return max(sqrt(max(q, 0.)) * .82, select(0., .036, r > .955));
  }
  let c = -.34 + pow(clamp(r, .2, .78) - .2, .9) / .6124 * .34;
  if (r < .27) {
    return max(c, sqrt(max(.1089 - r * r, 0.)) - .456);
  }
  return c;
}

@compute @workgroup_size(8, 8)
fn main(@builtin(global_invocation_id) id: vec3u) {
  let p = (vec2f(id.xy) + .5) / 512. * 2.26 - 1.13;
  let r = length(p);
  let z = paper(r) + u.zc * (1. - smoothstep(.76, .97, r));
  var d = 0.;
  for (var i = 0; i < select(3, 1, r > .785); i++) {
    d = max(d, textureSampleLevel(dens, smp, (vec3f(p, z + .012 + .014 * f32(i)) - u.lo) / u.size, 0.).r);
  }
  let t = smoothstep(.16, .5, d);
  let k = id.y * 512u + id.x;
  var s = st[k];
  // Wet blood on the paper runs back to the pool in narrow lanes.
  if (r > .30 && r < .80) {
    let a = atan2(p.y, p.x);
    let w = sin(a * 61. + 3. * sin(a * 7.)) * .5 + sin(a * 23. + 1.7) * .5;
    let lane = smoothstep(.25, .8, w);
    let up = vec2u(clamp((p * (1. + .0062 / r) / 1.13 * .5 + .5) * 512., vec2f(0.), vec2f(511.)));
    let q = st[up.y * 512u + up.x];
    if (q.y > .55) {
      s = max(s, q - vec2f(.004, .006) - (1. - lane) * .16);
    }
  }
  s.x = max(s.x - u.dt * .055, t);
  s.y = max(s.y - u.dt * .13, t);
  st[k] = s;
}
