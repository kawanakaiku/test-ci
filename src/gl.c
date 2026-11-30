/* OpenGL の裏方 (llvmpipe)。--dll に Mesa の opengl32.dll を渡す。
 * GL の窓の座標は下が原点。頂点の y を反転すると、NDC の上 (+1) が窓の y の小さい側 = 記憶の 0 行目に来る。
 * そのため、ビューポートと矩形の y は D3D の値 (上が原点) をそのまま使えば、記憶の並びが D3D と揃う。 */
#include "bench.h"
#include <GL/gl.h>
#include <GL/glext.h>
#include <string.h>

typedef HGLRC (WINAPI *create_t)(HDC);
typedef BOOL (WINAPI *make_t)(HDC, HGLRC);
typedef PROC (WINAPI *gpa_t)(LPCSTR);
typedef int (WINAPI *choose_t)(HDC, const PIXELFORMATDESCRIPTOR *);
typedef BOOL (WINAPI *setpf_t)(HDC, int, const PIXELFORMATDESCRIPTOR *);
typedef HGLRC (WINAPI *create_attribs_t)(HDC, HGLRC, const int *);

#define GLFUNCS(X) \
    X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers) X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer) \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D) X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus) \
    X(PFNGLCREATESHADERPROC, glCreateShader) X(PFNGLSHADERSOURCEPROC, glShaderSource) \
    X(PFNGLCOMPILESHADERPROC, glCompileShader) X(PFNGLGETSHADERIVPROC, glGetShaderiv) \
    X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog) X(PFNGLCREATEPROGRAMPROC, glCreateProgram) \
    X(PFNGLATTACHSHADERPROC, glAttachShader) X(PFNGLLINKPROGRAMPROC, glLinkProgram) \
    X(PFNGLUSEPROGRAMPROC, glUseProgram) X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation) \
    X(PFNGLUNIFORM4FPROC, glUniform4f) X(PFNGLUNIFORM2FPROC, glUniform2f) X(PFNGLUNIFORM1FPROC, glUniform1f) \
    X(PFNGLUNIFORM1IPROC, glUniform1i) X(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays) \
    X(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray) X(PFNGLFENCESYNCPROC, glFenceSync) \
    X(PFNGLCLIENTWAITSYNCPROC, glClientWaitSync) X(PFNGLDELETESYNCPROC, glDeleteSync) \
    X(PFNGLGETSTRINGIPROC, glGetStringi)
#define DECL(t, f) static t p##f;
GLFUNCS(DECL)

/* GL 1.1 の関数も Mesa の opengl32 から取る (OS の opengl32 を混ぜない)。 */
#define GL11(X) \
    X(void, glViewport, (GLint, GLint, GLsizei, GLsizei)) X(void, glScissor, (GLint, GLint, GLsizei, GLsizei)) \
    X(void, glEnable, (GLenum)) X(void, glDisable, (GLenum)) X(void, glClear, (GLbitfield)) \
    X(void, glClearColor, (GLfloat, GLfloat, GLfloat, GLfloat)) X(void, glClearDepth, (GLdouble)) \
    X(void, glDepthMask, (GLboolean)) X(void, glDepthFunc, (GLenum)) X(void, glBlendFunc, (GLenum, GLenum)) \
    X(void, glBindTexture, (GLenum, GLuint)) X(void, glGenTextures, (GLsizei, GLuint *)) \
    X(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) \
    X(void, glTexParameteri, (GLenum, GLenum, GLint)) X(void, glDrawArrays, (GLenum, GLint, GLsizei)) \
    X(void, glReadPixels, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *)) \
    X(const GLubyte *, glGetString, (GLenum)) X(GLenum, glGetError, (void)) X(void, glPixelStorei, (GLenum, GLint)) \
    X(void, glColorMask, (GLboolean, GLboolean, GLboolean, GLboolean)) X(void, glFinish, (void))
#define DECL11(r, f, a) static r (WINAPI *q##f) a;
GL11(DECL11)

static GLuint fbo[MAX_TARGETS], texs[1 + MAX_TARGETS], depth_tex, program;
static GLint u_rect, u_tint, u_uvoff, u_flip;
static int cur_target;
static GLsync sync_obj;

static const char vs_src[] =
    "#version 330 core\n"
    "uniform vec4 rect; uniform float flip; out vec2 uv;\n"
    "void main() { vec2 c = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
    "  uv = vec2(c.x, flip > 0.5 ? 1.0 - c.y : c.y); vec2 p = rect.xy + c * rect.zw;\n"
    "  gl_Position = vec4(p.x, -p.y, 0.0, 1.0); }\n";
static const char fs_src[] =
    "#version 330 core\n"
    "uniform sampler2D tex; uniform vec4 tint; uniform vec2 uvoff; in vec2 uv; out vec4 color;\n"
    "void main() { color = texture(tex, uv + uvoff) * tint; }\n";

static GLuint shader(GLenum type, const char *src)
{
    GLuint s = pglCreateShader(type);
    GLint ok;
    pglShaderSource(s, 1, &src, NULL);
    pglCompileShader(s);
    pglGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        pglGetShaderInfoLog(s, sizeof(log), NULL, log);
        fail("GL shader: %s", log);
    }
    return s;
}

static void bind_target(int t)
{
    cur_target = t;
    pglBindFramebuffer(GL_FRAMEBUFFER, fbo[t]);
}

static void rect_gl(const int *r, int t, int *out)
{
    (void)t;
    memcpy(out, r, 4 * sizeof(int));
}

static void clear(const struct op *o)
{
    GLbitfield bits = (o->clear_color ? GL_COLOR_BUFFER_BIT : 0) | (o->clear_depth ? GL_DEPTH_BUFFER_BIT : 0);
    if (o->rect[2]) {
        int g[4];
        rect_gl(o->rect, cur_target, g);
        qglEnable(GL_SCISSOR_TEST);
        qglScissor(g[0], g[1], g[2], g[3]);
    }
    qglClearColor(o->color[0], o->color[1], o->color[2], o->color[3]);
    qglDepthMask(GL_TRUE);
    qglClear(bits);
    qglDisable(GL_SCISSOR_TEST);
}

static void run(const struct op *ops, int n)
{
    for (int i = 0; i < n; i++) {
        const struct op *o = &ops[i];
        if (o->kind == OP_BEGIN) {
            bind_target(o->target);
        } else if (o->kind == OP_VIEWPORT) {
            int g[4];
            rect_gl(o->rect, cur_target, g);
            qglViewport(g[0], g[1], g[2], g[3]);
        } else if (o->kind == OP_CLEAR) {
            clear(o);
        } else if (o->kind == OP_DRAW) {
            if (o->state == ST_NODEPTH) qglDisable(GL_DEPTH_TEST);
            else qglEnable(GL_DEPTH_TEST);
            qglDepthMask(o->state == ST_DEPTH_WRITE);
            if (o->state == ST_DEPTH_TEST_BLEND) qglEnable(GL_BLEND);
            else qglDisable(GL_BLEND);
            pglUniform4f(u_rect, o->pos[0], o->pos[1], o->pos[2], o->pos[3]);
            pglUniform4f(u_tint, o->tint[0], o->tint[1], o->tint[2], o->tint[3]);
            pglUniform2f(u_uvoff, o->uvoff[0], o->uvoff[1]);
            pglUniform1f(u_flip, (float)o->flip);
            qglBindTexture(GL_TEXTURE_2D, texs[o->src]);
            qglDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
    }
}

static int gl_init(const char *dll, struct result *r)
{
    HMODULE m = load_dll(*dll ? dll : "opengl32.dll");
    create_t create = (create_t)(void *)GetProcAddress(m, "wglCreateContext");
    make_t make = (make_t)(void *)GetProcAddress(m, "wglMakeCurrent");
    gpa_t gpa = (gpa_t)(void *)GetProcAddress(m, "wglGetProcAddress");
    choose_t choose = (choose_t)(void *)GetProcAddress(m, "wglChoosePixelFormat");
    setpf_t setpf = (setpf_t)(void *)GetProcAddress(m, "wglSetPixelFormat");
    if (!*dll || !choose) { choose = ChoosePixelFormat; setpf = SetPixelFormat; }
#define LOAD11(rt, f, a) q##f = (rt (WINAPI *) a)(void *)GetProcAddress(m, #f); if (!q##f) fail("no %s", #f);
    GL11(LOAD11)
    HWND hwnd = hidden_window(64, 64);
    HDC dc = GetDC(hwnd);
    PIXELFORMATDESCRIPTOR pfd = {sizeof(pfd), 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32};
    pfd.cDepthBits = 24;
    int pf = choose(dc, &pfd);
    if (!pf || !setpf(dc, pf, &pfd)) fail("pixel format %lu", GetLastError());
    HGLRC rc = create(dc);
    if (!rc || !make(dc, rc)) fail("wglCreateContext %lu", GetLastError());
    create_attribs_t ca = (create_attribs_t)(void *)gpa("wglCreateContextAttribsARB");
    if (ca) {
        const int attribs[] = {0x2091, 3, 0x2092, 3, 0x9126, 0x1, 0};
        HGLRC rc2 = ca(dc, NULL, attribs);
        if (rc2 && make(dc, rc2)) rc = rc2;
    }
#define LOADGL(t, f) p##f = (t)(void *)gpa(#f); if (!p##f) fail("no %s", #f);
    GLFUNCS(LOADGL)
    snprintf(r->driver, sizeof(r->driver), "%s|%s|%s", qglGetString(GL_RENDERER), qglGetString(GL_VERSION), qglGetString(GL_VENDOR));
    for (char *c = r->driver; *c; c++) if (*c == ' ') *c = '_';
    snprintf(r->note, sizeof(r->note), "gallium_driver=%s", getenv_or("GALLIUM_DRIVER", "-"));

    program = pglCreateProgram();
    pglAttachShader(program, shader(GL_VERTEX_SHADER, vs_src));
    pglAttachShader(program, shader(GL_FRAGMENT_SHADER, fs_src));
    pglLinkProgram(program);
    pglUseProgram(program);
    u_rect = pglGetUniformLocation(program, "rect");
    u_tint = pglGetUniformLocation(program, "tint");
    u_uvoff = pglGetUniformLocation(program, "uvoff");
    u_flip = pglGetUniformLocation(program, "flip");
    pglUniform1i(pglGetUniformLocation(program, "tex"), 0);
    GLuint vao;
    pglGenVertexArrays(1, &vao);
    pglBindVertexArray(vao);

    qglGenTextures(1 + MAX_TARGETS, texs);
    qglPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    for (int i = 0; i <= wl.ntargets; i++) {
        int w = i ? wl.targets[i - 1].w : TEX, h = i ? wl.targets[i - 1].h : TEX;
        qglBindTexture(GL_TEXTURE_2D, texs[i]);
        qglTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, i ? NULL : sprite_pixels);
        qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    }
    int need_depth = 0;
    for (int i = 0; i < wl.ntargets; i++) need_depth |= wl.targets[i].depth;
    if (need_depth) {
        qglGenTextures(1, &depth_tex);
        qglBindTexture(GL_TEXTURE_2D, depth_tex);
        qglTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT16, W, H, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, NULL);
        qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    pglGenFramebuffers(wl.ntargets, fbo);
    for (int i = 0; i < wl.ntargets; i++) {
        pglBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
        pglFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texs[1 + i], 0);
        if (wl.targets[i].depth) pglFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depth_tex, 0);
        if (pglCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) fail("framebuffer %d", i);
    }
    qglDepthFunc(GL_LEQUAL);
    qglClearDepth(1.0);
    qglBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (int i = 0; i < wl.ninit; i++) {
        bind_target(wl.init[i].target);
        struct op o = wl.init[i];
        memset(o.rect, 0, sizeof(o.rect));
        clear(&o);
    }
    qglFinish();
    if (qglGetError()) fail("GL error in init");
    return 1;
}

static void gl_frame(void)
{
    run(wl.ops, wl.nops);
    sync_obj = pglFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
}

static void gl_finish(void)
{
    while (pglClientWaitSync(sync_obj, GL_SYNC_FLUSH_COMMANDS_BIT, 1000000000) == GL_TIMEOUT_EXPIRED) {}
    pglDeleteSync(sync_obj);
}

static int gl_readback(uint8_t *rgba)
{
    const struct target_desc *t = &wl.targets[wl.readback];
    bind_target(wl.readback);
    qglPixelStorei(GL_PACK_ALIGNMENT, 4);
    qglReadPixels(0, 0, t->w, t->h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return qglGetError() == 0;
}

static void gl_shutdown(void) {}

const struct backend backend_gl = {"gl", gl_init, gl_frame, gl_finish, gl_readback, gl_shutdown};
