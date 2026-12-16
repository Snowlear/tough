/* Included in the Metal and GLES fragment sources. Distances are km.
 * Two adjacent slices are in the same texel. Interpolate within each slice
 * in hardware, then between slices along the vertical axis. */
#define SHADER_TEXT(...) #__VA_ARGS__ "\n"
SHADER_TEXT(
float volumeNoise(sampler2D tex, vec4 tile, vec3 p) {
    vec3 b = floor(p), f = fract(p);
    f = f*f*(3.0 - 2.0*f);
    vec2 uv = fract((b.xz + f.xz + b.y * vec2(37.0,17.0)) / 256.0);
    vec2 z = NOISE_TEX(tex, tile.xy + (uv*256.0+0.5)*tile.zw);
    return mix(z.x, z.y, f.y);
}
)
SHADER_TEXT(
float cloudBody(sampler2D tex, vec4 tile, vec3 p) {
    return 0.56*volumeNoise(tex,tile,p*0.52) + 0.25*volumeNoise(tex,tile,p*1.41+4.8)
         + 0.12*volumeNoise(tex,tile,p*3.13+3.1) + 0.07*volumeNoise(tex,tile,p*6.92);
}
)
SHADER_TEXT(
vec4 cloudDeck(sampler2D tex, vec4 tile, vec3 ray, vec4 cover, vec4 eye, vec4 wind, float sec,
               vec3 lightDir, vec3 lightCol, vec3 horizon, float jitter) {
    if (ray.y < 0.006) return vec4(0.0);
    vec3 L = normalize(lightDir);
    float day = wind.z, dusk = wind.w;
    float mu = max(0.0, dot(ray,L));
    float glow = pow(mu,8.0) + 1.65*pow(mu,64.0);
    float overcast = smoothstep(0.54,0.98,cover.x);
    float direct = (1.0-overcast*0.84) * (0.08+day*0.92+0.16*dusk);
    vec3 sunlight = mix(lightCol,vec3(1.0,0.98,0.95),0.60*day*(1.0-dusk));
    vec3 shade = mix(vec3(0.095,0.11,0.155),vec3(0.42,0.50,0.63),day);
    shade = mix(shade, vec3(0.35,0.31,0.43), 0.9*dusk);
    shade *= 1.0 - 0.32*cover.w;
    vec2 drift = wind.xy * (0.001*sec);
    vec3 origin = eye.xyz - vec3(drift.x,0.0,drift.y);
    float base = mix(1.18,0.69,cover.w);
    float depth = mix(1.52,0.85,overcast);
    float nearD = max(0.0,(base - eye.y)/ray.y);
    float farD = min((base + depth - eye.y)/ray.y,39.0);
    float trans = 1.0;
    vec3 accum = vec3(0.0);
    if (cover.x > 0.005 && nearD < farD) {
        int count = eye.w > 1.5 ? 44 : 18;
        float ds = (farD-nearD) / float(count);
        float threshold = 0.777 - 0.56 * sqrt(cover.x);
        for (int i=0; i<44; i++) {
            if (i>=count || trans < 0.012) break;
            float d = nearD + (float(i)+0.455+0.09*jitter)*ds;
            vec3 p = origin + ray*d;
            float h = (p.y-base) / depth;
            p.xz += vec2(0.23,-0.16)*h + 9.7;
            p.y = p.y*0.85 + sec*0.002;
            float cap = 0.22*h*h + 0.22*smoothstep(0.70,1.0,h) + 0.13*(1.0-smoothstep(0.0,0.12,h));
            float n = cloudBody(tex,tile,p) - threshold - cap;
            if (n < -0.035) continue;
            if (eye.w > 1.5) n += 0.042*(volumeNoise(tex,tile,p*15.3)-0.5)
                                  + 0.018*(volumeNoise(tex,tile,p*32.1)-0.5);
            float density = smoothstep(-0.02,0.25,n)*smoothstep(0.0,0.065,h);
            if (density < 0.002) continue;
            float nd = cloudBody(tex,tile,p+L*0.22) - threshold - cap;
            float occ = max(0.0,nd) * 7.0;
            if (eye.w > 1.5) occ += 4.0*max(0.0,cloudBody(tex,tile,p+L*0.58)-threshold-cap);
            float sun = exp(-occ) * (0.73+0.75*h) + 0.38*smoothstep(-0.02,0.13,n-nd);
            float silver = (0.08 + 0.45*glow) * (1.0 - density) * exp(-0.45*occ);
            vec3 ambientCloud = shade * (0.91 + 0.44*h + 0.38*(1.0-density) + 0.24*overcast);
            vec3 c = ambientCloud + sunlight * (sun*0.57 + silver + 0.095*glow) * direct;
            vec3 excess = max(c - 0.78,vec3(0.0));
            c = c - excess + 0.23 * (1.0-exp(-excess*4.34));
            float hazeD = 1.0-exp(-max(0.0,d-2.0)*(0.053+0.036*cover.w));
            c = mix(c,horizon,hazeD);
            float a = 1.0-exp(-ds*3.6*density);
            accum += trans*a*c;
            trans *= 1.0-a;
        }
    }
    if (trans > 0.012) {
        vec2 st = eye.xz + ray.xz * (4.8/max(ray.y,0.036)) - 2.9*drift;
        vec3 q = vec3(0.24*st.x,3.8,0.24*st.y);
        float wisp = volumeNoise(tex,tile,q*0.6);
        q.z += 0.68*wisp; q.x = 0.34*q.x + 0.29*q.z;
        float cirrus = cloudBody(tex,tile,q*2.7);
        float high = smoothstep(0.65-0.44*cover.z,0.94-0.34*cover.z,cirrus)*min(1.0,cover.z*6.0);
        float mid = smoothstep(0.71-0.49*cover.y,0.92-0.34*cover.y,cloudBody(tex,tile,vec3(st.x,2.2,st.y)*0.46))*min(1.0,cover.y*6.0);
        float a = (1.0-(1.0-0.74*high)*(1.0-0.87*mid))*smoothstep(0.02,0.20,ray.y);
        vec3 wisps = shade*0.94 + sunlight*(0.47+0.13*glow)*(day+0.52*dusk);
        accum += trans*a*wisps;
        trans *= 1.0-a;
    }
    float fade = smoothstep(0.014,0.146,ray.y);
    return vec4(accum,1.0-trans)*fade;
}
)
#undef SHADER_TEXT
