#!/usr/bin/env python3
import sys

def main():
    src_frag = sys.argv[1]
    out_path = sys.argv[2]
    with open(src_frag, "r", encoding="utf-8") as f:
        lines = f.readlines()

    # Lines 52..353 (1-indexed) => index 51..end, verbatim from Serpantinum's liquid_glass.frag
    body = "".join(lines[51:])
    # Golden Gate 27 tuning: zero ugly inner shadow & luminous clear frost
    body = body.replace("const float INNER_SHADOW = 0.16;", "const float INNER_SHADOW = 0.0;")
    body = body.replace("0.06 * exp(-t / 6.0)", "0.0")
    body = body.replace("0.025 * exp(-t / (bz * 0.45))", "0.0")
    body = body.replace("vec3 opaqueRgb = col * mix(vec3(1.0), tcol, tA);",
                        "vec3 opaqueRgb = mix(col, tcol, tA * 0.42) + vec3(0.04 * (1.0 - nest));")
    # Increase Liquid Glass blur strength by 50% with smooth 10-tap Vogel disk
    body = body.replace("float rad = frost * mix(0.45, 1.0, smoothstep(0.0, bz, t));",
                        "float rad = (frost * 1.5) * mix(0.55, 1.0, smoothstep(0.0, bz, t));")
    body = body.replace("int taps = interior ? 6 : (frost <= 1.2 ? 6 : TAPS);", "int taps = TAPS;")
    body = body.replace("return clamp(log2(max(gap, 1.0)) - 0.15, 0.0, 6.0);",
                        "return clamp(log2(max(gap, 1.0)) - 0.65, 0.0, 5.0);")
    # Reduce top-left inner bevel/shadow by 60%
    body = body.replace("const float BROAD_SPEC = 0.2;", "const float BROAD_SPEC = 0.08;")
    body = body.replace("wide * 0.10 * (0.30 + spec)", "wide * 0.04 * (0.30 + spec)")
    body = body.replace("exp(-mx * mx) * 0.07 * (0.35 + spec)", "exp(-mx * mx) * 0.028 * (0.35 + spec)")
    body = body.replace("float spec = pow(max(facing, 0.0), 1.6) + 0.55 * pow(max(-facing, 0.0), 2.2);",
                        "float spec = 0.4 * pow(max(facing, 0.0), 1.6) + 0.4 * pow(max(-facing, 0.0), 2.2);")

    vert_src = r"""#version 300 es
precision highp float;
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aTexCoord;
out vec2 qt_TexCoord0;
void main() {
    qt_TexCoord0 = aTexCoord;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
"""

    frag_header = r"""#version 300 es
precision highp float;

in vec2 qt_TexCoord0;
out vec4 fragColor;

uniform float qt_Opacity;
uniform vec2 itemSize;
uniform vec4 radii;
uniform vec4 tintColor;
uniform float bezel;
uniform float thickness;
uniform float ior;
uniform float dispersion;
uniform float frost;
uniform float rim;
uniform float saturation;
uniform float tintAmount;
uniform vec4 srcRect;
uniform vec2 cursor;
uniform float hover;
uniform float clear;
uniform float glassPad;
uniform float shadowAmt;
uniform float energy;
uniform float nest;
uniform float morph;
uniform float motion;
uniform vec4 sampleBounds;
uniform float unpremul;
uniform vec4 fieldInfo;
uniform vec4 fs0;
uniform vec4 fs1;
uniform vec4 fs2;
uniform vec4 fs3;
uniform vec4 fs4;
uniform vec4 fs5;
uniform vec4 fr0;
uniform vec4 fr1;
uniform vec4 fr2;
uniform vec4 fr3;
uniform vec4 fr4;
uniform vec4 fr5;
uniform vec4 fk0;
uniform vec4 fk1;
uniform vec4 fo0;
uniform vec4 fo1;
uniform sampler2D src;

"""

    frag_src = frag_header + body

    with open(out_path, "w", encoding="utf-8") as out:
        out.write("#pragma once\n\n")
        out.write("static const char* const kLiquidGlassVertSrc = R\"GLSL(\n")
        out.write(vert_src)
        out.write(")GLSL\";\n\n")
        out.write("static const char* const kLiquidGlassFragSrc = R\"GLSL(\n")
        out.write(frag_src)
        out.write(")GLSL\";\n")

if __name__ == "__main__":
    main()
