/* One frame of OpenGL as frame.c's is of Vulkan: a pass into a texture, then
 * two draws and a clear into the window, in debug groups. */
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/glx.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include "renderdoc_app.h"
enum { W = 160, H = 96, S = 32 };
static const char* vs = "#version 430\nlayout(location=0) in vec2 at; layout(location=1) in vec2 uv; layout(location=0) uniform vec4 place; out vec2 to_uv;\nvoid main() { to_uv = uv; gl_Position = vec4(at * place.xy + place.zw, 0, 1); }\n";
static const char* fs = "#version 430\nin vec2 to_uv; uniform sampler2D checker; out vec4 colour;\nvoid main() { colour = texture(checker, to_uv); }\n";
static GLuint shader(GLenum kind, const char* text, const char* name) { GLuint s = glCreateShader(kind); GLint ok; glShaderSource(s, 1, &text, 0); glCompileShader(s); glGetShaderiv(s, GL_COMPILE_STATUS, &ok); if (!ok) exit(3); glObjectLabel(GL_SHADER, s, -1, name); return s; }
int main(int argc, char** argv) {
    RENDERDOC_API_1_1_2* rd = 0; void* so = dlopen("librenderdoc.so", RTLD_NOW | RTLD_NOLOAD);
    if (so) ((pRENDERDOC_GetAPI)dlsym(so, "RENDERDOC_GetAPI"))(eRENDERDOC_API_Version_1_1_2, (void**)&rd);
    if (rd) rd->SetCaptureFilePathTemplate(argc > 1 ? argv[1] : "glframe");
    Display* x = XOpenDisplay(0); int fa[] = {GLX_RENDER_TYPE, GLX_RGBA_BIT, GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT, GLX_DOUBLEBUFFER, 1, GLX_RED_SIZE, 8, GLX_DEPTH_SIZE, 24, 0}, n; GLXFBConfig* fc = glXChooseFBConfig(x, 0, fa, &n); XVisualInfo* vi = glXGetVisualFromFBConfig(x, fc[0]);
    XSetWindowAttributes at = {0}; at.colormap = XCreateColormap(x, DefaultRootWindow(x), vi->visual, AllocNone); Window w = XCreateWindow(x, DefaultRootWindow(x), 0, 0, W, H, 0, vi->depth, InputOutput, vi->visual, CWColormap | CWBorderPixel, &at); XMapWindow(x, w);
    int ca[] = {GLX_CONTEXT_MAJOR_VERSION_ARB, 4, GLX_CONTEXT_MINOR_VERSION_ARB, 5, GLX_CONTEXT_PROFILE_MASK_ARB, GLX_CONTEXT_CORE_PROFILE_BIT_ARB, 0};
    GLXContext c = ((PFNGLXCREATECONTEXTATTRIBSARBPROC)glXGetProcAddress((const GLubyte*)"glXCreateContextAttribsARB"))(x, fc[0], 0, 1, ca); glXMakeCurrent(x, w, c);
    const float v[] = {-1, -1, 0, 0, 1, -1, 2, 0, 0, 1, 1, 2, 1, 1, 0, 1}; const unsigned short ix[] = {0, 1, 2}; GLuint va, b[2], tex[2], fb, p = glCreateProgram();
    glGenVertexArrays(1, &va); glBindVertexArray(va); glGenBuffers(2, b); glBindBuffer(GL_ARRAY_BUFFER, b[0]); glBufferData(GL_ARRAY_BUFFER, sizeof v, v, GL_STATIC_DRAW); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, b[1]); glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof ix, ix, GL_STATIC_DRAW);
    glObjectLabel(GL_BUFFER, b[0], -1, "Shapes"); glVertexAttribPointer(0, 2, GL_FLOAT, 0, 16, 0); glVertexAttribPointer(1, 2, GL_FLOAT, 0, 16, (void*)8); glEnableVertexAttribArray(0); glEnableVertexAttribArray(1);
    static unsigned char px[S * S * 4]; for (int i = 0; i < S * S; ++i) { int on = ((i % S) / 8 + (i / S) / 8) & 1; px[i * 4] = on ? 60 : 240; px[i * 4 + 1] = on ? 200 : 240; px[i * 4 + 2] = on ? 120 : 220; px[i * 4 + 3] = 255; }
    glGenTextures(2, tex); for (int k = 0; k < 2; ++k) { glBindTexture(GL_TEXTURE_2D, tex[k]); glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, S, S); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST); if (!k) glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, S, S, GL_RGBA, GL_UNSIGNED_BYTE, px); glObjectLabel(GL_TEXTURE, tex[k], -1, k ? "Small picture" : "Checker"); }
    glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[1], 0); glObjectLabel(GL_FRAMEBUFFER, fb, -1, "Small");
    glAttachShader(p, shader(GL_VERTEX_SHADER, vs, "scene.vert")); glAttachShader(p, shader(GL_FRAGMENT_SHADER, fs, "scene.frag")); glLinkProgram(p); glObjectLabel(GL_PROGRAM, p, -1, "Textured");
    for (int f = 0; f < 3; ++f) {
        if (rd && f == 1) rd->TriggerCapture();
        glUseProgram(p); glBindVertexArray(va); glPushDebugGroup(GL_DEBUG_SOURCE_APPLICATION, 1, -1, "Small picture"); glBindFramebuffer(GL_FRAMEBUFFER, fb); glViewport(0, 0, S, S); glClearColor(0.3f, 0.1f, 0.1f, 1); glClear(GL_COLOR_BUFFER_BIT); glBindTexture(GL_TEXTURE_2D, tex[0]); glUniform4f(0, 0.8f, 0.8f, 0, 0); glDrawArrays(GL_TRIANGLES, 0, 3); glPopDebugGroup();
        glPushDebugGroup(GL_DEBUG_SOURCE_APPLICATION, 2, -1, "Window"); glBindFramebuffer(GL_FRAMEBUFFER, 0); glViewport(0, 0, W, H); glClearColor(0.1f, 0.1f, 0.3f, 1); glClear(GL_COLOR_BUFFER_BIT); glBindTexture(GL_TEXTURE_2D, tex[1]); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); glUniform4f(0, 0.45f, 0.8f, -0.5f, 0); glDrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, 0); glBindTexture(GL_TEXTURE_2D, tex[0]); glUniform4f(0, 0.45f, -0.8f, 0.5f, 0); glDrawElementsInstanced(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, 0, 2); glPopDebugGroup();
        glXSwapBuffers(x, w);
    }
    if (rd) printf("captures: %u\n", rd->GetNumCaptures()); return 0;
}
