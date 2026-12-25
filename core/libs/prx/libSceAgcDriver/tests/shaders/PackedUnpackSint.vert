#version 450
layout(location = 0) in ivec4 value;
layout(location = 0) out vec4 color;
void main() {
    gl_Position = vec4((float(gl_VertexIndex % 64) + 0.5) / 32.0 - 1.0, (float(gl_VertexIndex / 64) + 0.5) / 32.0 - 1.0, 0.0, 1.0);
    gl_PointSize = 1.0;
    color = gl_VertexIndex % 2 == 0 ? vec4(value) : vec4(float(value.x), float(value.y), float(value.z), float(value.w));
}
