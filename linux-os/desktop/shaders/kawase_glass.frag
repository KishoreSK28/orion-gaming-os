// ORION Liquid Glass Fragment Shader (Refractive Lensing + Fresnel Specular + Chromatic Dispersion)
precision mediump float;

varying vec2 v_uv;
uniform sampler2D u_tex;
uniform vec2  u_resolution;
uniform float u_refract_strength;
uniform float u_chroma_shift;
uniform float u_radius;

// Signed distance function for a pill/rounded Liquid Glass surface
float sdRoundedBox(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + r;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
}

// Compute 2D normal of the rounded glass edge for physical-style optical refraction
vec2 glassNormal(vec2 p, vec2 b, float r) {
    vec2 e = vec2(1.0, 0.0);
    float dx = sdRoundedBox(p + e.xy, b, r) - sdRoundedBox(p - e.xy, b, r);
    float dy = sdRoundedBox(p + e.yx, b, r) - sdRoundedBox(p - e.yx, b, r);
    return normalize(vec2(dx, dy) + vec2(1e-5));
}

void main() {
    vec2 px = (v_uv - 0.5) * u_resolution;
    vec2 halfBox = u_resolution * 0.48;
    float d = sdRoundedBox(px, halfBox, u_radius);

    // Liquid Glass optical edge refraction (bends UVs sharply near the curved rim)
    float edgeZone = smoothstep(-28.0, 0.0, d);
    vec2 n = glassNormal(px, halfBox, u_radius);
    vec2 refractOffset = -n * edgeZone * edgeZone * u_refract_strength / max(u_resolution, vec2(1.0));

    // Chromatic dispersion across the refractive lens rim (R, G, B split)
    vec2 uv_r = clamp(v_uv + refractOffset * (1.0 + u_chroma_shift), 0.0, 1.0);
    vec2 uv_g = clamp(v_uv + refractOffset, 0.0, 1.0);
    vec2 uv_b = clamp(v_uv + refractOffset * (1.0 - u_chroma_shift), 0.0, 1.0);

    vec3 refracted = vec3(
        texture2D(u_tex, uv_r).r,
        texture2D(u_tex, uv_g).g,
        texture2D(u_tex, uv_b).b
    );

    // Fresnel specular rim + crisp top-left liquid caustic highlight
    float mask = smoothstep(1.0, -1.0, d);
    float fresnel = pow(edgeZone, 3.0) * 0.42;
    float topSheen = smoothstep(0.65, 0.0, v_uv.y) * 0.16;
    float rimLine = smoothstep(1.8, 0.0, abs(d)) * 0.55;

    vec3 liquid = mix(refracted, vec3(0.75, 0.88, 1.0), 0.10 + fresnel)
                + vec3(topSheen + rimLine);

    gl_FragColor = vec4(liquid, mask * 0.94);
}
