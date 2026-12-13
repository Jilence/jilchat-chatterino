#version 440

layout(location = 0) in vec4 position;
layout(location = 1) in float job;

layout(location = 0) out vec2 v_local;
layout(location = 1) flat out int v_job;

layout(std140, binding = 0) uniform Frame {
    vec4 toNdc;
};

void main()
{
    v_local = position.zw;
    v_job = int(job + 0.5);
    gl_Position = vec4(position.x * toNdc.x + toNdc.z,
                       position.y * toNdc.y + toNdc.w, 0.0, 1.0);
}
