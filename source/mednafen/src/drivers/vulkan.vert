#version 450
// Mednafen - Multi-system Emulator.  GPL-2.0-or-later.

// The scissor selects the exact destination rectangle of each draw. A single
// triangle avoids interpolation seams, even between one-line video strips.
void main()
{
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(2.0 * p - 1.0, 0.0, 1.0);
}
