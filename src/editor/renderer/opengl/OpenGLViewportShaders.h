#pragma once

namespace Horo::Editor::Detail {
    // Estimate coverage from the ends of each stair step. Read integer texels so
    // the filter is independent of the GUI texture's sampler and border mode.
    inline constexpr char EdgeResolveFragment[] = R"glsl(#version 150 core
uniform sampler2D sourceColor;
out vec4 color;

vec4 readPixel(ivec2 p) {
    return texelFetch(sourceColor, clamp(p, ivec2(0), textureSize(sourceColor, 0) - 1), 0);
}
float luma(vec4 value) { return dot(value.rgb, vec3(0.299, 0.587, 0.114)); }
float sampleLuma(ivec2 p) { return luma(readPixel(p)); }

// Signed distance identifies whether the endpoint bends towards this pixel.
float endpoint(ivec2 p, ivec2 tangent, ivec2 across, float middle, float contrast) {
    for (int i = 1; i <= 12; ++i) {
        p += tangent;
        float delta = 0.5 * (sampleLuma(p) + sampleLuma(p + across)) - middle;
        if (abs(delta) >= abs(contrast) * 0.25)
            return delta * contrast > 0.0 ? float(i) : -float(i);
    }
    return -13.0;
}

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    const ivec2 x = ivec2(1, 0), y = ivec2(0, 1);
    color = readPixel(p);
    float m = luma(color);
    float n = sampleLuma(p+y), s = sampleLuma(p-y), e = sampleLuma(p+x), w = sampleLuma(p-x);
    float high = max(m, max(max(n,s), max(e,w)));
    float low = min(m, min(min(n,s), min(e,w)));
    if (high - low < max(0.032, high * 0.08)) return;
    float ne = sampleLuma(p+x+y), nw = sampleLuma(p-x+y);
    float se = sampleLuma(p+x-y), sw = sampleLuma(p-x-y);
    float h = 2.0 * abs(n+s-2.0*m) + abs(ne+se-2.0*e) + abs(nw+sw-2.0*w);
    float v = 2.0 * abs(e+w-2.0*m) + abs(ne+nw-2.0*n) + abs(se+sw-2.0*s);
    ivec2 tangent = h >= v ? x : y;
    ivec2 across = h >= v ? y : x;
    if (abs(sampleLuma(p-across)-m) > abs(sampleLuma(p+across)-m)) across = -across;
    vec4 neighbor = readPixel(p+across);
    float contrast = luma(neighbor) - m;
    if (abs(contrast) < 0.02) return;
    float middle = m + contrast * 0.5;
    float a = endpoint(p, tangent, across, middle, contrast);
    float b = endpoint(p, -tangent, across, middle, contrast);
    float nearest = abs(a) < abs(b) ? a : b;
    float coverage = nearest > 0.0 ? 0.5 - nearest / (abs(a) + abs(b)) : 0.0;
    float detail = abs((2.0*(n+s+e+w)+ne+nw+se+sw)/12.0 - m) / (high-low);
    color = mix(color, neighbor, max(coverage, 0.32 * smoothstep(0.36, 0.8, detail)));
}
)glsl";

    // Distant curved cloud deck in camera-relative sky units. Both cameras in a cut
    // sample the same field, independent of resolution, frame number and view roll.
    inline constexpr char DaylightSkyFragment[] = R"glsl(#version 150 core
in vec2 screen;
out vec4 color;
uniform vec3 forwardRay, rightRay, upRay, sun, tint;

vec4 hash4(vec4 n) {
    n = fract(n * 0.1031);
    n *= n + 33.33;
    return fract(n * (n + n));
}

float noise3(vec3 p) {
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    vec4 corners = dot(floor(p), vec3(1, 157, 113)) + vec4(0, 1, 157, 158);
    vec4 z = mix(hash4(corners), hash4(corners + 113.0), f.z);
    vec2 y = mix(z.xy, z.zw, f.y);
    return mix(y.x, y.y, f.x);
}

const float radius = 28.0;
const float base = 0.55;
const float top = 1.65;

float density(vec3 p) {
    float h = (length(p + vec3(0, radius, 0)) - radius - base) / (top - base);
    if (h <= 0.0 || h >= 1.0) return 0.0;
    vec3 q = p * vec3(0.82, 1.2, 0.82) + vec3(13.5, 3.2, 9.7);
    float body = 0.54 * noise3(q) + 0.26 * noise3(q * 2.07)
               + 0.13 * noise3(q * 4.31) + 0.07 * noise3(q * 8.83);
    float edge = 0.17 * pow(abs(h * 2.0 - 1.0), 2.0);
    return smoothstep(0.41, 0.62, body - edge) * smoothstep(0.0, 0.11, h);
}

float shellDistance(float vertical, float altitude) {
    float b = radius * vertical;
    return sqrt(b*b + altitude * (2.0 * radius + altitude)) - b;
}

vec3 daylight(vec3 ray) {
    float elevation = ray.y + 0.235;
    vec3 haze = mix(tint, vec3(0.93, 0.96, 1.0), 0.65);
    if (elevation <= 0.0)
        return mix(haze, tint * vec3(0.69, 0.76, 0.86), smoothstep(0.0, 0.21, -elevation));
    vec3 sky = mix(haze, tint * vec3(0.42, 0.74, 1.04), 1.0 - exp(-3.9 * elevation));
    float mu = max(0.0, dot(ray, sun));
    sky += vec3(1.0, 0.89, 0.68) * (0.25 * pow(mu, 9.0) + 0.48 * pow(mu, 230.0)
                                   + 0.95 * smoothstep(0.99986, 0.99995, mu));
    float start = shellDistance(ray.y, base);
    const int steps = 28;
    float stride = (shellDistance(ray.y, top) - start) / float(steps);
    float transmittance = 1.0;
    vec3 scattered = vec3(0);
    for (int i = 0; i < steps; ++i) {
        vec3 p = ray * (start + (float(i) + 0.5) * stride);
        float d = density(p);
        if (d < 0.001) continue;
        float shadow = density(p + sun * 0.14) + 1.6 * density(p + sun * 0.38);
        float direct = exp(-1.35 * shadow);
        vec3 light = vec3(0.60, 0.69, 0.82) + vec3(0.52, 0.44, 0.33) * direct;
        light += vec3(0.22, 0.19, 0.13) * pow(mu, 12.0) * direct;
        float opacity = 1.0 - exp(-5.4 * d * stride);
        scattered += transmittance * opacity * light;
        transmittance *= 1.0 - opacity;
        if (transmittance < 0.01) break;
    }
    return mix(haze, scattered + sky * transmittance, smoothstep(0.0, 0.18, elevation));
}

void main() {
    vec3 ray = normalize(forwardRay + screen.x * rightRay + screen.y * upRay);
    color = vec4(daylight(ray), 1.0);
}
)glsl";

    inline constexpr char ViewportVertexShader[] = R"glsl(#version 150 core
in vec3 aPosition;
in vec3 aNormal;
in vec2 aUv;
out vec3 vWorldPosition;
out vec3 vWorldNormal;
out vec2 vTileSurface;
uniform mat4 uMvp;
uniform mat4 uModel;
void main()
{
    vec4 worldPosition = uModel * vec4(aPosition, 1.0);
    vWorldPosition = worldPosition.xyz;
    // Project each box face onto its own plane so the grid follows object rotation.
    vec3 axis = abs(aNormal);
    vTileSurface = axis.y >= max(axis.x, axis.z) ? aPosition.xz :
                   (axis.x > axis.z ? aPosition.zy : aPosition.xy);
    mat3 modelBasis = mat3(uModel);
    vec3 inverseRow0 = cross(modelBasis[1], modelBasis[2]);
    vec3 inverseRow1 = cross(modelBasis[2], modelBasis[0]);
    vec3 inverseRow2 = cross(modelBasis[0], modelBasis[1]);
    float determinant = dot(modelBasis[0], inverseRow0);
    float inverseDeterminant = abs(determinant) > 0.0000001 ? 1.0 / determinant : 1.0;
    mat3 normalMatrix = mat3(inverseRow0 * inverseDeterminant,
                             inverseRow1 * inverseDeterminant,
                             inverseRow2 * inverseDeterminant);
    vWorldNormal = normalize(normalMatrix * aNormal);
    gl_Position = uMvp * vec4(aPosition, 1.0);
}
)glsl";

    inline constexpr char ViewportFragmentShader[] = R"glsl(#version 150 core
const int MaxLights = 16;
in vec3 vWorldPosition;
in vec3 vWorldNormal;
in vec2 vTileSurface;
uniform int uTiledFloor;
out vec4 outColor;
uniform vec3 uCameraPosition;
uniform int uLightCount;
uniform vec4 uLightPositionKind[MaxLights];
uniform vec4 uLightDirectionRange[MaxLights];
uniform vec4 uLightColorIntensity[MaxLights];
uniform vec2 uLightCone[MaxLights];
uniform sampler2D uShadowMap;
uniform int uShadowEnabled;
uniform int uDaylight;
uniform int uShadowLightIndex;
uniform int uShadowCascadeCount;
uniform mat4 uShadowViewProjection[4];
uniform vec4 uCascadeSplits[4];
uniform vec4 uAtlasRects[4];
uniform vec3 uCameraForward;
uniform vec2 uShadowTexel;
uniform vec4 uShadowBiasFilter;
uniform vec3 uSelectionColor;
uniform float uSelectionStrength;
uniform vec3 uBaseColor;
float SampleCascade(int cascade, vec3 worldPosition, vec3 normal, vec3 lightDirection)
{
    vec4 rect = uAtlasRects[cascade];
    mat4 projection = uShadowViewProjection[cascade];
    mat3 rows = transpose(mat3(projection));
    float width = length(rows[0]);
    float depth = length(rows[2]);
    float texelWorld = uCascadeSplits[cascade].w;
    // Keep receivers in contact with casters in the near cascades.
    float offset = min(uShadowBiasFilter.z, texelWorld * 0.35);
    vec3 localized = worldPosition - uCameraPosition + normal * offset;
    vec4 clip = projection * vec4(localized, 1.0);
    vec3 coordinate = clip.xyz / clip.w * vec4(0.5).xyz + vec3(0.5, 0.5, vec4(0.5).w);
    if (any(lessThanEqual(coordinate, vec3(0.0))) || any(greaterThanEqual(coordinate, vec3(1.0)))) return 1.0;
    vec2 uv = coordinate.xy * rect.xy + rect.zw;
    vec2 pixel = uv / uShadowTexel - 0.5;
    ivec2 minimum = ivec2(round(rect.zw / uShadowTexel));
    ivec2 maximum = minimum + ivec2(round(rect.xy / uShadowTexel)) - 1;
    float facing = clamp(dot(normal, lightDirection), 0.0, 1.0);
    float depthStep = 0.5 * depth * texelWorld;
    float bias = min(uShadowBiasFilter.x + uShadowBiasFilter.y * (1.0 - facing), depthStep * (0.32 + 0.8 * (1.0 - facing)));
    int radius = int(uShadowBiasFilter.w);
    if (radius == 0)
        return step(coordinate.z - bias, texelFetch(uShadowMap, clamp(ivec2(floor(pixel + 0.5)), minimum, maximum), 0).r);
    // Compare each texel against the local receiver plane before filtering visibility.
    vec3 n = transpose(rows) * normal;
    vec2 slope = n.xy / width * depthStep / max(facing, 0.25);
    ivec2 origin = ivec2(floor(pixel));
    float visibility = 0.0;
    float taps = 0.0;
    for (int y = -radius; y <= radius + 1; ++y)
        for (int x = -radius; x <= radius + 1; ++x) {
            ivec2 tap = origin + ivec2(x, y);
            vec2 tent = vec2(float(radius + 1)) - abs(vec2(tap) - pixel);
            float weight = tent.x * tent.y;
            tap = clamp(tap, minimum, maximum);
            float receiver = coordinate.z + dot(slope, vec2(tap) - pixel);
            float closest = texelFetch(uShadowMap, tap, 0).r;
            visibility += weight * step(receiver - bias, closest);
            taps += weight;
        }
    return visibility / max(taps, 1.0);
}
float DirectionalShadow(vec3 worldPosition, vec3 normal, vec3 lightDirection)
{
    if (uShadowEnabled == 0) return 1.0;
    float distance = dot(worldPosition - uCameraPosition, uCameraForward);
    int count = uShadowCascadeCount;
    int cascade = count;
    for (int index = 0; index < count; ++index)
        if (distance <= uCascadeSplits[index].x) { cascade = index; break; }
    if (cascade >= count) return 1.0;
    if (distance < uCascadeSplits[0].z) return 1.0;
    float visibility = SampleCascade(cascade, worldPosition, normal, lightDirection);
    float blend = clamp((distance - uCascadeSplits[cascade].y) / max(uCascadeSplits[cascade].x - uCascadeSplits[cascade].y, 0.0001), 0.0, 1.0);
    if (cascade + 1 < count && blend > 0.0)
        visibility = mix(visibility, SampleCascade(cascade + 1, worldPosition, normal, lightDirection), blend);
    return visibility;
}

// Integrate each periodic line over the pixel footprint, including grazing views.
float GridCoverage(vec2 position, vec2 footprint, float spacing, float width)
{
    vec2 lo = (position - 0.5 * footprint + 0.5 * width) / spacing;
    vec2 hi = lo + footprint / spacing;
    float duty = width / spacing;
    vec2 coverage = ((floor(hi) - floor(lo)) * duty + min(fract(hi), duty) - min(fract(lo), duty)) * spacing / footprint;
    return clamp(max(coverage.x, coverage.y), 0.0, 1.0);
}

void main()
{
    vec3 normal = normalize(vWorldNormal);
    vec3 viewDirection = normalize(uCameraPosition - vWorldPosition);
    vec3 baseColor = uBaseColor;
    if (uTiledFloor != 0) {
        const float spacing = 2.0;
        vec2 footprint = max(fwidth(vTileSurface), vec2(0.00001));
        float major = GridCoverage(vTileSurface, footprint, spacing, 0.028);
        float minor = GridCoverage(vTileSurface, footprint, spacing / 5.0, 0.009);
        baseColor *= 1.0 - max(0.72 * major, 0.33 * minor);
    }
    vec3 lighting = baseColor * 0.08;
    if (uDaylight != 0) {
        // Sky and ground irradiance vary continuously across the sun terminator.
        vec3 ambient = mix(vec3(0.105, 0.085, 0.070), vec3(0.19, 0.25, 0.36), normal.y * 0.5 + 0.5);
        lighting = baseColor * ambient;
    }
    for (int index = 0; index < uLightCount; ++index)
    {
        int kind = int(uLightPositionKind[index].w + 0.5);
        vec3 lightDirection;
        float attenuation = 1.0;
        if (kind == 0)
        {
            lightDirection = normalize(-uLightDirectionRange[index].xyz);
        }
        else
        {
            vec3 toLight = uLightPositionKind[index].xyz - vWorldPosition;
            float distanceToLight = length(toLight);
            lightDirection = distanceToLight > 0.0001 ? toLight / distanceToLight : normal;
            float range = max(uLightDirectionRange[index].w, 0.0001);
            float normalizedDistance = distanceToLight / range;
            float rangeFade = max(1.0 - normalizedDistance * normalizedDistance, 0.0);
            attenuation = rangeFade * rangeFade;
            if (kind == 2)
            {
                float coneCosine = dot(normalize(uLightDirectionRange[index].xyz), -lightDirection);
                attenuation *= smoothstep(uLightCone[index].y, uLightCone[index].x, coneCosine);
            }
        }
        float diffuse = max(dot(normal, lightDirection), 0.0);
        vec3 halfDirection = normalize(lightDirection + viewDirection);
        float specular = pow(max(dot(normal, halfDirection), 0.0), 48.0) * 0.18;
        vec3 radiance = uLightColorIntensity[index].rgb * uLightColorIntensity[index].a * attenuation;
        float visibility = index == uShadowLightIndex && diffuse > 0.0 ? DirectionalShadow(vWorldPosition, normal, lightDirection) : 1.0;
        if (uDaylight != 0)
            specular *= diffuse;
        lighting += radiance * (baseColor * diffuse + specular) * visibility;
    }
    vec3 mapped = lighting / (lighting + vec3(1.0));
    vec3 displayColor = pow(max(mapped, vec3(0.0)), vec3(1.0 / 2.2));
    outColor = vec4(mix(displayColor, uSelectionColor, uSelectionStrength), 1.0);
}
)glsl";

    inline constexpr char ShadowVertexShader[] = R"glsl(#version 150 core
in vec3 aPosition;
uniform mat4 uShadowMvp;
void main()
{
    gl_Position = uShadowMvp * vec4(aPosition, 1.0);
}
)glsl";

    inline constexpr char ShadowFragmentShader[] = R"glsl(#version 150 core
void main() {}
)glsl";
}  // namespace Horo::Editor::Detail
