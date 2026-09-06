precision mediump float;
/** @resolution */
uniform vec2 u_resolution;
/** @time */
uniform float u_time;
/**
 * @label Demo mode: press (0), quota (1)
 * @default 0
 * @range 0, 1
 */
uniform float u_mode;

float roundedBox(vec2 p, vec2 size, float radius) {
    vec2 q = abs(p) - size + radius;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

void main() {
    vec2 p = gl_FragCoord.xy - u_resolution * 0.5;
    float t = mod(u_time, 3.0);
    float alpha;
    if (u_mode < 0.5) {
        float scale = 1.0;
        if (t < 0.1) scale = mix(1.0, 0.96, t / 0.1);
        else if (t < 0.28) {
            float q = (t - 0.1) / 0.18;
            scale = mix(0.96, 1.0, 1.0 - pow(1.0 - q, 3.0));
        }
        float d = roundedBox(p, vec2(84.0, 28.0) * scale, 28.0 * scale);
        alpha = 1.0 - smoothstep(-0.7, 0.7, d);
        gl_FragColor = vec4(vec3(alpha), 1.0);
    } else {
        float q = clamp(t / 0.22, 0.0, 1.0);
        float progress = mix(0.17, 0.42, 1.0 - pow(1.0 - q, 3.0));
        float track = 1.0 - smoothstep(-0.7, 0.7, roundedBox(p, vec2(120.0, 3.0), 3.0));
        float halfWidth = 120.0 * progress;
        vec2 barP = p - vec2(-120.0 + halfWidth, 0.0);
        float bar = 1.0 - smoothstep(-0.7, 0.7, roundedBox(barP, vec2(halfWidth, 3.0), 3.0));
        gl_FragColor = vec4(vec3(max(track * 0.19, bar)), 1.0);
    }
}
