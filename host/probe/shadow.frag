#version 450
layout(location=0) flat in float code;
layout(location=0) out float value;

void main() {
    // These steps near the clear value would disappear in a half-float atlas.
    value = 1.0 - code / 65536.0;
}
