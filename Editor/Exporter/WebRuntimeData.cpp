#include "WebRuntimeData.h"

#include <string>

namespace
{
const char* const kIndexHtmlParts[] = {
    R"HTML(<!DOCTYPE html>
<html lang="pt-BR">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Marae Game</title>
<style>
  html, body { margin:0; padding:0; width:100%; height:100%; overflow:hidden;
               background:#0b0e14; font-family:'Segoe UI',system-ui,sans-serif; }
  #gl { position:absolute; inset:0; width:100%; height:100%; display:block; }
  #hud {
    position:absolute; top:12px; left:12px; color:#e8ecf4;
    background:rgba(10,14,22,.72); border:1px solid rgba(255,255,255,.08);
    border-radius:10px; padding:10px 14px; font-size:13px; line-height:1.5;
    backdrop-filter:blur(6px); user-select:none; pointer-events:none;
    max-width:340px;
  }
  #hud h1 { font-size:15px; margin:0 0 4px; font-weight:600; }
  #hud .dim { opacity:.65; font-size:12px; }
  #hud .keys { margin-top:6px; font-size:11.5px; opacity:.8; }
  #hud .keys b { color:#9fc2ff; font-weight:600; }
  #err {
    position:absolute; inset:0; display:none; align-items:center; justify-content:center;
    color:#ffd9d9; background:rgba(20,4,4,.95); font-size:15px; text-align:center; padding:24px;
    white-space: pre-wrap; max-width: 800px; margin: auto; line-height: 1.6;
  }
  #loading {
    position:absolute; inset:0; display:flex; align-items:center; justify-content:center;
    color:#9fb4d8; background:#0b0e14; font-size:14px; letter-spacing:.4px;
  }
</style>
</head>
<body>
<canvas id="gl"></canvas>
<div id="hud">
  <h1 id="gameName">Marae Game</h1>
  <div class="dim" id="stats">carregando…</div>
  <div class="keys">
    <b>WASD</b> mover &nbsp; <b>Q/E</b> descer/subir<br>
    <b>Arrastar</b> olhar &nbsp; <b>Scroll</b> zoom<br>
    <b>1/2</b> câmera da cena / navegação livre
  </div>
</div>
<div id="loading">Carregando cena…</div>
<div id="err"></div>
<script id="marae-scene-data" type="application/json">__MARAE_SCENE_JSON__</script>
<script>
'use strict';

// ============================================================
// Math (column-major, compatível com WebGL)
// ============================================================
const M4 = {
  perspective(fovY, aspect, near, far) {
    const f = 1 / Math.tan(fovY / 2), nf = 1 / (near - far);
    return new Float32Array([
      f/aspect,0,0,0, 0,f,0,0, 0,0,(far+near)*nf,-1, 0,0,2*far*near*nf,0]);
  },
  ortho(l, r, b, t, n, f) {
    return new Float32Array([
      2/(r-l),0,0,0, 0,2/(t-b),0,0, 0,0,-2/(f-n),0,
      -(r+l)/(r-l),-(t+b)/(t-b),-(f+n)/(f-n),1]);
  },
  lookAt(eye, center, up) {
    let zx = eye[0]-center[0], zy = eye[1]-center[1], zz = eye[2]-center[2];
    let l = Math.hypot(zx,zy,zz) || 1; zx/=l; zy/=l; zz/=l;
    let xx = up[1]*zz - up[2]*zy, xy = up[2]*zx - up[0]*zz, xz = up[0]*zy - up[1]*zx;
    l = Math.hypot(xx,xy,xz) || 1; xx/=l; xy/=l; xz/=l;
    const yx = zy*xz - zz*xy, yy = zz*xx - zx*xz, yz = zx*xy - zy*xx;
    return new Float32Array([
      xx,yx,zx,0, xy,yy,zy,0, xz,yz,zz,0,
      -(xx*eye[0]+xy*eye[1]+xz*eye[2]),
      -(yx*eye[0]+yy*eye[1]+yz*eye[2]),
      -(zx*eye[0]+zy*eye[1]+zz*eye[2]), 1]);
  },
  multiply(a, b) { // retorna a * b
    const o = new Float32Array(16);
    for (let c = 0; c < 4; c++) for (let r = 0; r < 4; r++) {
      let s = 0;
      for (let k = 0; k < 4; k++) s += a[k*4+r] * b[c*4+k];
      o[c*4+r] = s;
    }
    return o;
  },
  fromTRS(px,py,pz, qx,qy,qz,qw, sx,sy,sz) {
    const x=qx,y=qy,z=qz,w=qw;
    const x2=x+x, y2=y+y, z2=z+z;
    const xx=x*x2, xy=x*y2, xz=x*z2;
    const yy=y*y2, yz=y*z2, zz=z*z2;
    const wx=w*x2, wy=w*y2, wz=w*z2;
    return new Float32Array([
      (1-(yy+zz))*sx, (xy+wz)*sx,     (xz-wy)*sx,     0,
      (xy-wz)*sy,     (1-(xx+zz))*sy, (yz+wx)*sy,     0,
      (xz+wy)*sz,     (yz-wx)*sz,     (1-(xx+yy))*sz, 0,
      px,py,pz,1]);
  },
  transformPoint(m, x,y,z) {
    return [ m[0]*x + m[4]*y + m[8]*z  + m[12],
             m[1]*x + m[5]*y + m[9]*z  + m[13],
             m[2]*x + m[6]*y + m[10]*z + m[14] ];
  },
  transformDir(m, x,y,z) {
    return [ m[0]*x + m[4]*y + m[8]*z,
             m[1]*x + m[5]*y + m[9]*z,
             m[2]*x + m[6]*y + m[10]*z ];
  }
};

const V3 = {
  norm(x,y,z){ const l=Math.hypot(x,y,z)||1; return [x/l,y/l,z/l]; },
  dot(a,b){ return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; },
  cross(a,b){ return [a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]]; },
  sub(a,b){ return [a[0]-b[0],a[1]-b[1],a[2]-b[2]]; },
  add(a,b){ return [a[0]+b[0],a[1]+b[1],a[2]+b[2]]; },
  scale(a,s){ return [a[0]*s,a[1]*s,a[2]*s]; },
  len(a){ return Math.hypot(a[0],a[1],a[2]); }
};

// ============================================================
// Geometria - triângulos não indexados, 8 floats/vert
// (pos3, norm3, uv2). Cada vértice é {p:[..], n:[..], uv:[..]}.
// ============================================================
function makeGeo() { return []; }
function V(p, n, uv) { return { p, n, uv }; }
function tri(g, a, b, c) {
  for (const v of [a,b,c])
    g.push(v.p[0],v.p[1],v.p[2], v.n[0],v.n[1],v.n[2], v.uv[0],v.uv[1]);
}
function quad(g, a, b, c, d) { tri(g,a,b,c); tri(g,a,c,d); }

const GEOMETRIES = {};
function buildGeometries() {
  // Cube ±0.5 — winding CCW visto de fora
  {
    const g = makeGeo(); const h = 0.5;
    const faces = [
      [[0,0,1],  [[-h,-h,h],[h,-h,h],[h,h,h],[-h,h,h]]],
      [[0,0,-1], [[h,-h,-h],[-h,-h,-h],[-h,h,-h],[h,h,-h]]],
      [[1,0,0],  [[h,-h,h],[h,-h,-h],[h,h,-h],[h,h,h]]],
      [[-1,0,0], [[-h,-h,-h],[-h,-h,h],[-h,h,h],[-h,h,-h]]],
      [[0,1,0],  [[-h,h,h],[h,h,h],[h,h,-h],[-h,h,-h]]],
      [[0,-1,0], [[-h,-h,-h],[h,-h,-h],[h,-h,h],[-h,-h,h]]],
    ];
    for (const [n, pts] of faces) {
      const uvs = [[0,0],[1,0],[1,1],[0,1]];
      const vs = pts.map((p,i)=>V(p,n,uvs[i]));
      quad(g, vs[0],vs[1],vs[2],vs[3]);
    }
    GEOMETRIES.Cube = g;
  }
  // Plane XZ 1x1, normal +Y
  {
    const g = makeGeo(); const h = 0.5; const n = [0,1,0];
    quad(g,
      V([-h,0,h],n,[0,0]), V([h,0,h],n,[1,0]),
      V([h,0,-h],n,[1,1]), V([-h,0,-h],n,[0,1]));
    GEOMETRIES.Plane = g;
  }
  // Quad XY 1x1, normal +Z
  {
    const g = makeGeo(); const h = 0.5; const n = [0,0,1];
    quad(g,
      V([-h,-h,0],n,[0,0]), V([h,-h,0],n,[1,0]),
      V([h,h,0],n,[1,1]), V([-h,h,0],n,[0,1]));
    GEOMETRIES.Quad = g;
  }
  // Sphere raio 1
  {
    const g = makeGeo(); const S=24, T=16;
    const pt = (a,t)=>[Math.sin(a)*Math.cos(t), Math.cos(a), Math.sin(a)*Math.sin(t)];
    for (let r=0;r<T;r++) for (let s=0;s<S;s++) {
      const a0=Math.PI*r/T, a1=Math.PI*(r+1)/T;
      const t0=2*Math.PI*s/S, t1=2*Math.PI*(s+1)/S;
      const nrm = V3.norm(...pt((a0+a1)/2,(t0+t1)/2));
      const u0=s/S, u1=(s+1)/S, v0=r/T, v1=(r+1)/T;
      const A=V(pt(a0,t0),nrm,[u0,v0]), B=V(pt(a1,t0),nrm,[u1,v0]),
            C=V(pt(a1,t1),nrm,[u1,v1]), D=V(pt(a0,t1),nrm,[u0,v1]);
      tri(g,A,B,C); tri(g,A,C,D);
    }
    GEOMETRIES.Sphere = g;
  }
  // Cylinder r=0.5, altura 1 centrada, com tampas
  {
    const g = makeGeo(); const S=24, R=0.5, H=0.5;
    const down=[0,-1,0], up=[0,1,0];
)HTML",
    R"HTML(    for (let i=0;i<S;i++) {
      const a0=2*Math.PI*i/S, a1=2*Math.PI*(i+1)/S;
      const x0=Math.cos(a0)*R, z0=Math.sin(a0)*R;
      const x1=Math.cos(a1)*R, z1=Math.sin(a1)*R;
      const n0=V3.norm(x0,0,z0), n1=V3.norm(x1,0,z1);
      const u0=i/S, u1=(i+1)/S;
      tri(g, V([x0,H,z0],n0,[u0,1]), V([x0,-H,z0],n0,[u0,0]), V([x1,-H,z1],n1,[u1,0]));
      tri(g, V([x0,H,z0],n0,[u0,1]), V([x1,-H,z1],n1,[u1,0]), V([x1,H,z1],n1,[u1,1]));
      // tampa inferior
      tri(g, V([0,-H,0],down,[.5,.5]), V([x0,-H,z0],down,[x0+R,z0+R]), V([x1,-H,z1],down,[x1+R,z1+R]));
      // tampa superior
      tri(g, V([0,H,0],up,[.5,.5]), V([x1,H,z1],up,[x1+R,z1+R]), V([x0,H,z0],up,[x0+R,z0+R]));
    }
    GEOMETRIES.Cylinder = g;
  }
  // Cone: base r=0.5 em y=-0.5, ápice em y=+0.5
  {
    const g = makeGeo(); const S=24, R=0.5, H=0.5;
    const down=[0,-1,0];
    for (let i=0;i<S;i++) {
      const a0=2*Math.PI*i/S, a1=2*Math.PI*(i+1)/S;
      const p0=[Math.cos(a0)*R,-H,Math.sin(a0)*R];
      const p1=[Math.cos(a1)*R,-H,Math.sin(a1)*R];
      const apex=[0,H,0];
      const n=V3.norm(...V3.cross(V3.sub(apex,p0), V3.sub(p1,p0)));
      tri(g, V(p0,n,[0,0]), V(apex,n,[.5,1]), V(p1,n,[1,0]));
      tri(g, V([0,-H,0],down,[.5,.5]), V(p0,down,[p0[0]+R,p0[2]+R]), V(p1,down,[p1[0]+R,p1[2]+R]));
    }
    GEOMETRIES.Cone = g;
  }
}

// ============================================================
// OBJ loader (v / vn / vt / f, índices negativos suportados)
// ============================================================
const objCache = new Map();
function loadObj(path) {
  if (objCache.has(path)) return objCache.get(path);
  const promise = (async () => {
    const resp = await fetch(path);
    if (!resp.ok) throw new Error('HTTP ' + resp.status);
    const text = await resp.text();
    const positions = [], normals = [], uvs = [];
    const faces = [];
    for (const raw of text.split(/\r?\n/)) {
      const line = raw.trim();
      if (!line || line[0]==='#') continue;
      const parts = line.split(/\s+/);
      if (parts[0]==='v' && parts.length>=4)
        positions.push(+parts[1],+parts[2],+parts[3]);
      else if (parts[0]==='vn' && parts.length>=4)
        normals.push(+parts[1],+parts[2],+parts[3]);
      else if (parts[0]==='vt' && parts.length>=3)
        uvs.push(+parts[1],1-(+parts[2]));
      else if (parts[0]==='f') {
        const idx = parts.slice(1).map(tok => {
          const p = tok.split('/');
          return { v:+p[0], t:(p[1]!==undefined&&p[1]!=='')?+p[1]:0,
                   n:(p.length>2&&p[2]!=='')?+p[2]:0 };
        });
        for (let i=1;i<idx.length-1;i++) faces.push(idx[0],idx[i],idx[i+1]);
      }
    }
    const pick = (arr, i, stride) => {
      if (!arr.length || i===0) return null;
      const n = arr.length/stride;
      const k = i>0 ? i-1 : n+i;
      if (k<0||k>=n) return null;
      return [arr[k*stride],arr[k*stride+1],arr[k*stride+2]];
    };
    const g = makeGeo();
    for (const f of faces) {
      const pv = pick(positions, f.v, 3);
      if (!pv) continue;
      const nv = pick(normals, f.n, 3) || [0,1,0];
      let tv = [0,0];
      if (f.t && uvs.length) {
        const n = uvs.length/2;
        const k = f.t>0 ? f.t-1 : n+f.t;
        if (k>=0 && k<n) tv = [uvs[k*2], uvs[k*2+1]];
      }
      // tri() espera objetos; em vez disso push direto para performance
      g.push(pv[0],pv[1],pv[2], nv[0],nv[1],nv[2], tv[0],tv[1]);
    }
    objCache.set(path, g);
    return g;
  })();
  const tracked = promise.catch(e => { objCache.delete(path); throw e; });
  objCache.set(path, tracked);
  return tracked;
}

// ============================================================
// Renderer WebGL2
// ============================================================
const canvas = document.getElementById('gl');
const gl = canvas.getContext('webgl2', { antialias:true, alpha:false });
function fatal(msg) {
  document.getElementById('loading').style.display='none';
  const e = document.getElementById('err');
  e.style.display='flex'; e.textContent = msg;
}
if (!gl) { fatal('WebGL2 não está disponível neste navegador.'); throw new Error('no webgl2'); }

const VS = `#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNorm;
layout(location=2) in vec2 aUV;
uniform mat4 uModel, uView, uProj;
out vec3 vWorldPos; out vec3 vNormal; out vec2 vUV;
void main(){
  vec4 wp = uModel * vec4(aPos,1.0);
  vWorldPos = wp.xyz;
  vNormal = mat3(uModel) * aNorm;
  vUV = aUV;
  gl_Position = uProj * uView * wp;
}`;

const FS = `#version 300 es
precision highp float;
in vec3 vWorldPos; in vec3 vNormal; in vec2 vUV;
uniform vec3 uColor;
uniform float uRoughness, uMetallic, uSpecular, uEmission, uOpacity;
uniform sampler2D uTex;
uniform int uHasTex;
uniform vec3 uCamPos;
uniform vec3 uSunDir, uSunColor;
uniform float uSunIntensity;
uniform vec3 uAmbientColor;
uniform float uAmbientIntensity;
#define MAX_LIGHTS 8
uniform int uLightCount;
uniform vec3 uLightPos[MAX_LIGHTS];
uniform vec3 uLightColor[MAX_LIGHTS];
uniform float uLightIntensity[MAX_LIGHTS];
uniform float uLightRange[MAX_LIGHTS];
out vec4 fragColor;
void main(){
  vec3 N = normalize(vNormal);
  if (!gl_FrontFacing) N = -N;
  vec3 albedo = uColor;
  float alpha = uOpacity;
  if (uHasTex == 1) {
    vec4 t = texture(uTex, vUV);
    albedo *= t.rgb;
    alpha *= t.a;
    if (alpha < 0.03) discard;
  }
  vec3 V = normalize(uCamPos - vWorldPos);
  vec3 col = albedo * uAmbientColor * uAmbientIntensity;
  vec3 L = normalize(-uSunDir);
  float ndl = max(dot(N,L), 0.0);
  float wrap = max(dot(N,L)*0.5+0.5, 0.0);
  vec3 sun = uSunColor * uSunIntensity * (ndl*0.85 + wrap*0.15);
  vec3 H = normalize(L + V);
  float specPow = mix(8.0, 256.0, 1.0 - clamp(uRoughness,0.0,1.0));
  float spec = pow(max(dot(N,H),0.0), specPow) * uSpecular * (1.0-uMetallic*0.7);
  col += albedo * sun * (1.0 - uMetallic*0.6) + vec3(spec) * sun;
  for (int i=0;i<MAX_LIGHTS;i++){
    if (i>=uLightCount) break;
    vec3 d = uLightPos[i] - vWorldPos;
    float dist = length(d);
    if (dist > uLightRange[i]) continue;
    vec3 Ln = d / max(dist, 1e-4);
    float att = 1.0 / (1.0 + 0.12*dist*dist);
    float edge = 1.0 - smoothstep(uLightRange[i]*0.75, uLightRange[i], dist);
    float nl = max(dot(N,Ln),0.0);
    vec3 lc = uLightColor[i] * uLightIntensity[i] * att * edge;
    col += albedo * lc * nl * (1.0 - uMetallic*0.6);
    vec3 Hh = normalize(Ln + V);
    col += vec3(pow(max(dot(N,Hh),0.0), specPow) * uSpecular * 0.6) * lc;
  }
  col += albedo * uEmission;
  fragColor = vec4(col, alpha);
}`;

function compile(type, src) {
  const s = gl.createShader(type);
  gl.shaderSource(s, src); gl.compileShader(s);
  if (!gl.getShaderParameter(s, gl.COMPILE_STATUS))
    throw new Error('Shader: ' + gl.getShaderInfoLog(s));
  return s;
}
const program = gl.createProgram();
gl.attachShader(program, compile(gl.VERTEX_SHADER, VS));
gl.attachShader(program, compile(gl.FRAGMENT_SHADER, FS));
gl.linkProgram(program);
)HTML",
    R"HTML(if (!gl.getProgramParameter(program, gl.LINK_STATUS))
  throw new Error('Link: ' + gl.getProgramInfoLog(program));
gl.useProgram(program);

const U = {};
for (const n of ['uModel','uView','uProj','uColor','uRoughness','uMetallic','uSpecular',
                 'uEmission','uOpacity','uTex','uHasTex','uCamPos','uSunDir','uSunColor',
                 'uSunIntensity','uAmbientColor','uAmbientIntensity','uLightCount',
                 'uLightPos','uLightColor','uLightIntensity','uLightRange'])
  U[n] = gl.getUniformLocation(program, n);

const vao = gl.createVertexArray();
gl.bindVertexArray(vao);
const vbo = gl.createBuffer();
gl.bindBuffer(gl.ARRAY_BUFFER, vbo);
gl.enableVertexAttribArray(0);
gl.vertexAttribPointer(0, 3, gl.FLOAT, false, 32, 0);
gl.enableVertexAttribArray(1);
gl.vertexAttribPointer(1, 3, gl.FLOAT, false, 32, 12);
gl.enableVertexAttribArray(2);
gl.vertexAttribPointer(2, 2, gl.FLOAT, false, 32, 24);
gl.bindVertexArray(null);

const whiteTex = gl.createTexture();
gl.bindTexture(gl.TEXTURE_2D, whiteTex);
gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,1,1,0,gl.RGBA,gl.UNSIGNED_BYTE,new Uint8Array([255,255,255,255]));
gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.LINEAR);
gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MAG_FILTER,gl.LINEAR);
gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_S,gl.REPEAT);
gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_T,gl.REPEAT);

const texCache = new Map(); // path -> Promise<WebGLTexture>
function getTexture(path) {
  if (!path) return Promise.resolve(whiteTex);
  if (texCache.has(path)) return texCache.get(path);
  const promise = (async () => {
    const img = new Image();
    img.src = path;
    await img.decode();
    const t = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, t);
    gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, true);
    gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,gl.RGBA,gl.UNSIGNED_BYTE,img);
    gl.generateMipmap(gl.TEXTURE_2D);
    gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.LINEAR_MIPMAP_LINEAR);
    gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MAG_FILTER,gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_S,gl.REPEAT);
    gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_T,gl.REPEAT);
    return t;
  })();
  const tracked = promise.catch(() => { texCache.delete(path); return whiteTex; });
  texCache.set(path, tracked);
  return tracked;
}
// para uso síncrono no loop: retorna a textura se já resolvida
function texNow(path) {
  if (!path) return whiteTex;
  if (texCache.has(path)) {
    const p = texCache.get(path);
    return p._resolved || whiteTex;
  }
  const p = getTexture(path);
  return p.then(t => { p._resolved = t; return t; });
}

// ============================================================
// Cena
// ============================================================
let entities = [];
let pointLights = [];
let sun = { dir:[-0.4,-1,-0.4], color:[1,0.95,0.85], intensity:1 };
let ambient = { color:[0.1,0.1,0.1], intensity:1 };
let sceneCamera = null;

const cam = {
  mode: 'orbit', // 'scene' | 'orbit'
  pos: [0,2,8], yaw: 0.7, pitch: 0.35, dist: 10, zoom: 0,
  target: [0,0,0], fov: 60, near: 0.1, far: 1000,
  ortho: false, orthoSize: 5
};
const keys = new Set();
let dragging = false, lastX=0, lastY=0;

function entityModel(e) {
  const p = e.position||[0,0,0], s = e.scale||[1,1,1], q = e.rotation||[0,0,0,1];
  return M4.fromTRS(p[0]||0,p[1]||0,p[2]||0,
    q[0]||0,q[1]||0,q[2]||0,(q[3]===undefined?1:q[3]),
    s[0]||1,s[1]||1,s[2]||1);
}

async function prepareScene(data) {
  entities = []; pointLights = []; sceneCamera = null;

  for (const e of data.entities || []) {
    const ent = {
      name: e.name||'entity', model: entityModel(e),
      color: e.color || [1,1,1], opacity: e.opacity ?? 1,
      primitive: e.primitive || 'Cube', meshPath: e.meshPath || '',
      material: e.material || {},
      light: e.light || null, camera: e.camera || null,
      active: e.active !== false, geo: null
    };
    entities.push(ent);
    if (!ent.active) continue;

    if (ent.camera && ent.camera.enabled !== false && !sceneCamera) {
      const m = ent.model;
      sceneCamera = { pos:[m[12],m[13],m[14]], model:m,
        fov:ent.camera.fov||60, near:ent.camera.near||0.1,
        far:ent.camera.far||1000, ortho:!!ent.camera.orthographic,
        orthoSize:ent.camera.orthoSize||5 };
    }

    if (ent.light && ent.light.enabled !== false) {
      const lt = ent.light;
      const wp = [ent.model[12], ent.model[13], ent.model[14]];
      const dir = M4.transformDir(ent.model, ...(lt.direction||[0,-1,0]));
      if (lt.type === 2) {
        if (!sun._fromEntity) {
          sun = { dir: V3.norm(...dir), color: lt.color||[1,1,1],
                  intensity:(lt.intensity||1)*0.9, _fromEntity:true };
        }
      } else if (pointLights.length < MAX_LIGHTS_G) {
        pointLights.push({ pos:wp, color:lt.color||[1,1,1],
          intensity:(lt.intensity||60)*0.02, range:lt.range||10 });
      }
    }
  }

  const L = data.lighting;
  if (L && L.enabled) {
    sun.dir = L.sunDirection || sun.dir;
    sun.color = L.sunColor || sun.color;
    sun.intensity = L.sunIntensity ?? sun.intensity;
    ambient.color = L.ambientColor || ambient.color;
    ambient.intensity = L.ambientIntensity ?? ambient.intensity;
    delete sun._fromEntity;
  } else if (!sun._fromEntity) {
    sun = { dir:[-0.4,-1,-0.4], color:[1,0.95,0.85], intensity:1 };
    ambient = { color:[0.1,0.1,0.1], intensity:1 };
  }
  const sl = V3.len(sun.dir); if (sl>0) sun.dir = V3.scale(sun.dir, 1/sl);

  buildGeometries();
  const jobs = [];
  for (const ent of entities) {
    if (!ent.active) continue;
    if (ent.meshPath) {
      jobs.push(loadObj(ent.meshPath)
        .then(g => { ent.geo = g; })
        .catch(() => { ent.geo = GEOMETRIES[ent.primitive] || GEOMETRIES.Cube; }));
    } else {
      ent.geo = GEOMETRIES[ent.primitive] || GEOMETRIES.Cube;
    }
  }
  await Promise.all(jobs);

  if (sceneCamera) {
    cam.mode = 'scene';
    cam.pos = sceneCamera.pos.slice();
    const fwd = M4.transformDir(sceneCamera.model, 0,0,-1);
    cam.yaw = Math.atan2(-fwd[0], -fwd[2]);
    cam.pitch = Math.asin(Math.max(-1, Math.min(1, fwd[1])));
    cam.fov = sceneCamera.fov; cam.near = sceneCamera.near;
    cam.far = sceneCamera.far; cam.ortho = sceneCamera.ortho;
    cam.orthoSize = sceneCamera.orthoSize;
    cam.zoom = 0;
  } else {
    cam.mode = 'orbit';
    let mn=[1e9,1e9,1e9], mx=[-1e9,-1e9,-1e9];
    for (const e of entities) {
      if (!e.active) continue;
      const c=[e.model[12],e.model[13],e.model[14]];
      for (let i=0;i<3;i++){ mn[i]=Math.min(mn[i],c[i]); mx[i]=Math.max(mx[i],c[i]); }
    }
    if (mn[0]>mx[0]) { mn=[-5,-5,-5]; mx=[5,5,5]; }
    cam.target=[(mn[0]+mx[0])/2,(mn[1]+mx[1])/2,(mn[2]+mx[2])/2];
    cam.dist = Math.max(3, V3.len(V3.sub(mx,mn))*1.4);
  }
}
const MAX_LIGHTS_G = 8;

// ============================================================
// Input
// ============================================================
)HTML",
    R"HTML(canvas.addEventListener('pointerdown', e => {
  dragging=true; lastX=e.clientX; lastY=e.clientY;
  canvas.setPointerCapture(e.pointerId);
});
canvas.addEventListener('pointerup', () => { dragging=false; });
canvas.addEventListener('pointermove', e => {
  if (!dragging) return;
  const dx=e.clientX-lastX, dy=e.clientY-lastY;
  lastX=e.clientX; lastY=e.clientY;
  cam.yaw -= dx*0.005;
  cam.pitch = Math.max(-1.55, Math.min(1.55, cam.pitch - dy*0.005));
});
canvas.addEventListener('wheel', e => {
  e.preventDefault();
  if (cam.mode==='orbit') cam.dist = Math.max(0.5, cam.dist * (e.deltaY>0?1.12:0.89));
  else cam.zoom = Math.max(-9, Math.min(9, cam.zoom + (e.deltaY>0?1:-1)*0.6));
}, { passive:false });
window.addEventListener('keydown', e => { keys.add(e.code); });
window.addEventListener('keyup', e => { keys.delete(e.code); });
window.addEventListener('keydown', e => {
  if (e.code==='Digit1' && sceneCamera) cam.mode='scene';
  if (e.code==='Digit2') cam.mode='orbit';
});

function updateCamera(dt) {
  const speed = (keys.has('ShiftLeft')||keys.has('ShiftRight')) ? 16 : 6;
  const cp=Math.cos(cam.pitch), sp=Math.sin(cam.pitch);
  const dir=[-Math.sin(cam.yaw)*cp, sp, -Math.cos(cam.yaw)*cp];
  const right=[Math.cos(cam.yaw),0,-Math.sin(cam.yaw)];
  let move=[0,0,0];
  if (keys.has('KeyW')) move=V3.add(move,dir);
  if (keys.has('KeyS')) move=V3.sub(move,dir);
  if (keys.has('KeyA')) move=V3.sub(move,right);
  if (keys.has('KeyD')) move=V3.add(move,right);
  if (keys.has('KeyE')) move[1]+=1;
  if (keys.has('KeyQ')) move[1]-=1;
  if (V3.len(move)>0) {
    move=V3.scale(V3.norm(...move), speed*dt);
    if (cam.mode==='orbit') cam.target=V3.add(cam.target,move);
    else cam.pos=V3.add(cam.pos,move);
  }
}

function cameraEyeCenter() {
  const cp=Math.cos(cam.pitch), sp=Math.sin(cam.pitch);
  if (cam.mode==='orbit') {
    const eye=[
      cam.target[0]-Math.sin(cam.yaw)*cp*cam.dist,
      cam.target[1]+sp*cam.dist,
      cam.target[2]-Math.cos(cam.yaw)*cp*cam.dist];
    return { eye, center:cam.target };
  }
  const dir=[-Math.sin(cam.yaw)*cp, sp, -Math.cos(cam.yaw)*cp];
  const eye=cam.pos.slice();
  const zoom=Math.max(-9,Math.min(9,cam.zoom||0));
  const center=V3.add(eye,V3.scale(dir,10-zoom));
  return { eye, center };
}

// ============================================================
// Loop
// ============================================================
let lastT=performance.now(), frameCount=0, fpsTime=0;

function resize() {
  const dpr=Math.min(window.devicePixelRatio||1,2);
  const w=Math.floor(canvas.clientWidth*dpr), h=Math.floor(canvas.clientHeight*dpr);
  if (canvas.width!==w||canvas.height!==h){canvas.width=w;canvas.height=h;gl.viewport(0,0,w,h);}
}

function frame(now) {
  requestAnimationFrame(frame);
  const dt=Math.min(0.1,(now-lastT)/1000); lastT=now;
  resize(); updateCamera(dt);

  const {eye,center}=cameraEyeCenter();
  const aspect=canvas.width/Math.max(1,canvas.height);
  const view=M4.lookAt(eye,center,[0,1,0]);
  const proj=cam.ortho
    ? M4.ortho(-cam.orthoSize*aspect,cam.orthoSize*aspect,-cam.orthoSize,cam.orthoSize,cam.near,cam.far)
    : M4.perspective(cam.fov*Math.PI/180,aspect,cam.near,cam.far);

  gl.clearColor(0.043,0.055,0.078,1);
  gl.clear(gl.COLOR_BUFFER_BIT|gl.DEPTH_BUFFER_BIT);
  gl.enable(gl.DEPTH_TEST);
  gl.enable(gl.BLEND);
  gl.blendFunc(gl.SRC_ALPHA,gl.ONE_MINUS_SRC_ALPHA);
  gl.disable(gl.CULL_FACE); // winding relaxado para OBJs heterogêneos

  gl.uniformMatrix4fv(U.uView,false,view);
  gl.uniformMatrix4fv(U.uProj,false,proj);
  gl.uniform3fv(U.uCamPos,eye);
  gl.uniform3fv(U.uSunDir,sun.dir);
  gl.uniform3fv(U.uSunColor,sun.color);
  gl.uniform1f(U.uSunIntensity,sun.intensity);
  gl.uniform3fv(U.uAmbientColor,ambient.color);
  gl.uniform1f(U.uAmbientIntensity,ambient.intensity);
  gl.uniform1i(U.uLightCount,Math.min(pointLights.length,MAX_LIGHTS_G));
  if (pointLights.length) {
    const pos=new Float32Array(MAX_LIGHTS_G*3), col=new Float32Array(MAX_LIGHTS_G*3),
          inten=new Float32Array(MAX_LIGHTS_G), range=new Float32Array(MAX_LIGHTS_G);
    pointLights.slice(0,MAX_LIGHTS_G).forEach((l,i)=>{
      pos.set(l.pos,i*3); col.set(l.color,i*3);
      inten[i]=l.intensity; range[i]=l.range;
    });
    gl.uniform3fv(U.uLightPos,pos); gl.uniform3fv(U.uLightColor,col);
    gl.uniform1fv(U.uLightIntensity,inten); gl.uniform1fv(U.uLightRange,range);
  }
  gl.activeTexture(gl.TEXTURE0);
  gl.uniform1i(U.uTex,0);

  for (const ent of entities) {
    if (!ent.active||!ent.geo||ent.geo.length===0) continue;
    const mat=ent.material||{};
    const alpha=(mat.alpha??1)*(ent.opacity??1);
    if (alpha<=0.01) continue;
    gl.uniformMatrix4fv(U.uModel,false,ent.model);
    gl.uniform3fv(U.uColor,ent.color);
    gl.uniform1f(U.uRoughness,mat.roughness??0.8);
    gl.uniform1f(U.uMetallic,mat.metallic??0);
    gl.uniform1f(U.uSpecular,mat.specular??0.5);
    gl.uniform1f(U.uEmission,mat.emission??0);
    gl.uniform1f(U.uOpacity,alpha);
    const texPath=mat.texture||'';
    gl.bindTexture(gl.TEXTURE_2D, texNow(texPath));
    gl.uniform1i(U.uHasTex, texPath?1:0);
    gl.bindBuffer(gl.ARRAY_BUFFER,vbo);
    gl.bufferData(gl.ARRAY_BUFFER,new Float32Array(ent.geo),gl.STATIC_DRAW);
    gl.bindVertexArray(vao);
    gl.drawArrays(gl.TRIANGLES,0,ent.geo.length/8);
  }
  gl.bindVertexArray(null);

  frameCount++; fpsTime+=dt;
  if (fpsTime>=0.5) {
    const fps=Math.round(frameCount/fpsTime);
    document.getElementById('stats').textContent =
      `${entities.filter(e=>e.active).length} entidades · ${pointLights.length} luzes · ${fps} fps`;
    frameCount=0; fpsTime=0;
  }
}

// ============================================================
// Boot
// ============================================================
(async () => {
  try {
    console.log('[Marae] Iniciando carregamento da cena...');
    
    // Tentar carregar o manifesto para obter nome do jogo
    try {
      console.log('[Marae] Carregando manifesto...');
      const m = await (await fetch('MaraeExport.manifest')).text();
      const name = m.match(/^name=(.*)$/m);
      if (name) {
        document.getElementById('gameName').textContent = name[1].trim();
        document.title = name[1].trim();
        console.log('[Marae] Nome do jogo:', name[1].trim());
      }
    } catch(err) {
      console.warn('[Marae] Manifesto não encontrado ou inválido:', err);
    }

    // Carregar cena
    const embeddedScene = document.getElementById('marae-scene-data').textContent.trim();
    let data;
    if (embeddedScene && embeddedScene !== '__MARAE_SCENE_JSON__') {
      console.log('[Marae] Lendo cena incorporada no HTML...');
      data = JSON.parse(embeddedScene);
    } else {
      console.log('[Marae] Buscando web_scene.json...');
      const resp = await fetch('web_scene.json');
      if (!resp.ok) {
        throw new Error('web_scene.json não encontrado (HTTP '+resp.status+'). Certifique-se de que o arquivo foi exportado corretamente.');
      }
)HTML",
    R"HTML(      console.log('[Marae] Parsing JSON da cena...');
      data = await resp.json();
    }
    console.log('[Marae] Cena carregada:', data.entities ? data.entities.length : 0, 'entidades');
    
    console.log('[Marae] Preparando geometrias e texturas...');
    await prepareScene(data);
    
    // Pré-carregar texturas
    console.log('[Marae] Pré-carregando texturas...');
    for (const e of entities) {
      const t = e.material && e.material.texture;
      if (t) getTexture(t);
    }
    
    console.log('[Marae] Cena carregada com sucesso! Iniciando renderização...');
    document.getElementById('loading').style.display='none';
    requestAnimationFrame(frame);
  } catch (err) {
    console.error('[Marae] Erro fatal ao carregar cena:', err);
    fatal('Falha ao carregar a cena: ' + (err && err.message ? err.message : err) + 
          '\n\nVerifique o console do navegador (F12) para mais detalhes.');
  }
})();
</script>
</body>
</html>
)HTML",
};

}

const char* WebRuntimeData::GetIndexHtml()
{
    static const std::string html = [] {
        std::string result;
        for (const char* part : kIndexHtmlParts)
            result += part;
        return result;
    }();
    return html.c_str();
}
