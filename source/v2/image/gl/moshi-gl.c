// moshi-gl: OpenGL ES on the sandbox's GPU, drawn in Moshi's terminal
// (issue #810). Renders a spinning cube off-screen (EGL surfaceless + GLES 2),
// reads each frame back and shows it as a kitty-graphics image, then reports
// fps. Links the sandbox's own Mesa (/opt/moshi-gl, image/gl/build.sh), whose
// virpipe driver talks to unkernel's vtest bridge: virglrenderer on the page's
// WebGL2, so the phone's GPU draws. Without it, softpipe draws on the CPU.
//
//   moshi-gl            spin for 6 seconds (Ctrl-C ends it sooner)
//   moshi-gl --info     print the EGL/GL vendor, renderer and version only
//   moshi-gl -s SECS    spin that long
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <errno.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

static volatile sig_atomic_t stop;
static void on_int(int sig) { (void)sig; stop = 1; }

static double now(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

// Pacing by the terminal. Writing to the pty never waits for the screen: a
// program can push hundreds of frames a second into the pipe while the
// terminal shows a few of them, in bursts (on the phone it looked like 16 fps
// with uneven pauses). So, with a terminal that answers status reports (DSR,
// ESC[5n), each frame asks for one; the answer comes once the terminal has
// taken in everything before it, and the next frame waits until at most one
// is unanswered.
static struct termios saved_tio;
static int tio_saved, replies_owed;

static void raw_input(void) {
	if (!isatty(0) || tcgetattr(0, &saved_tio)) return;
	struct termios t = saved_tio;
	t.c_lflag &= ~(ICANON | ECHO); // replies are not echoed; Ctrl-C still signals
	t.c_cc[VMIN] = 0, t.c_cc[VTIME] = 0;
	if (!tcsetattr(0, TCSANOW, &t)) tio_saved = 1;
}

// Reads replies until at most `left` are owed; 0 when none came in time.
static int await_replies(int left, int timeout_ms) {
	double end = now() + timeout_ms / 1000.0;
	char buf[256];
	while (replies_owed > left) {
		int ms = (int)((end - now()) * 1000);
		if (ms <= 0) return 0;
		struct pollfd p = { .fd = 0, .events = POLLIN };
		int r = poll(&p, 1, ms);
		if (r < 0 && errno == EINTR && !stop) continue;
		if (r <= 0) return 0;
		ssize_t n = read(0, buf, sizeof buf);
		if (n <= 0) return 0;
		for (ssize_t i = 0; i < n; i++) // each reply, ESC[0n, ends in its only n
			if (buf[i] == 'n' && replies_owed > 0) replies_owed--;
	}
	return 1;
}

static void die(const char *what) {
	fprintf(stderr, "moshi-gl: %s (EGL error 0x%x, GL error 0x%x)\n", what, eglGetError(), glGetError());
	exit(1);
}

static GLuint shader(GLenum type, const char *src) {
	GLuint s = glCreateShader(type);
	glShaderSource(s, 1, &src, NULL);
	glCompileShader(s);
	GLint ok = 0;
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[1024];
		glGetShaderInfoLog(s, sizeof log, NULL, log);
		fprintf(stderr, "moshi-gl: shader: %s\n", log);
		exit(1);
	}
	return s;
}

static const char *VS =
	"attribute vec3 pos; attribute vec3 col; uniform mat4 mvp; varying vec3 v;\n"
	"void main() { v = col; gl_Position = mvp * vec4(pos, 1.0); }\n";
static const char *FS =
	"precision mediump float; varying vec3 v;\n"
	"void main() { gl_FragColor = vec4(v, 1.0); }\n";

// 6 faces x 2 triangles x 3 vertices: x y z r g b. Moshi greens and mints.
static float cube[36 * 6];
static void build_cube(void) {
	static const float face[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
	static const float tint[6][3] = {
		{0.20f, 0.80f, 0.45f}, {0.10f, 0.55f, 0.30f}, {0.55f, 0.95f, 0.75f},
		{0.05f, 0.35f, 0.20f}, {0.35f, 0.90f, 0.60f}, {0.15f, 0.65f, 0.40f}};
	static const float quad[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
	float *o = cube;
	for (int f = 0; f < 6; f++) {
		int ax = face[f][0] != 0 ? 0 : face[f][1] != 0 ? 1 : 2;
		float sgn = face[f][ax];
		int u = (ax + 1) % 3, w = (ax + 2) % 3;
		for (int k = 0; k < 6; k++) {
			float p[3];
			p[ax] = sgn;
			p[u] = quad[k][0];
			p[w] = quad[k][1] * sgn; // keep winding consistent per side
			float shade = 0.85f + 0.15f * (quad[k][0] * 0.5f + 0.5f);
			*o++ = p[0], *o++ = p[1], *o++ = p[2];
			*o++ = tint[f][0] * shade, *o++ = tint[f][1] * shade, *o++ = tint[f][2] * shade;
		}
	}
}

static void mul(float *r, const float *a, const float *b) {
	float t[16];
	for (int c = 0; c < 4; c++)
		for (int rr = 0; rr < 4; rr++)
			t[c * 4 + rr] = a[0 * 4 + rr] * b[c * 4 + 0] + a[1 * 4 + rr] * b[c * 4 + 1] + a[2 * 4 + rr] * b[c * 4 + 2] + a[3 * 4 + rr] * b[c * 4 + 3];
	memcpy(r, t, sizeof t);
}

static void mvp_at(float *m, float t, float aspect) {
	float n = 0.1f, f = 20.0f, fy = 1.0f / tanf(0.45f);
	float proj[16] = {fy / aspect, 0, 0, 0, 0, fy, 0, 0, 0, 0, (f + n) / (n - f), -1, 0, 0, 2 * f * n / (n - f), 0};
	float ay = t * 1.3f, ax = t * 0.7f;
	float ry[16] = {cosf(ay), 0, -sinf(ay), 0, 0, 1, 0, 0, sinf(ay), 0, cosf(ay), 0, 0, 0, 0, 1};
	float rx[16] = {1, 0, 0, 0, 0, cosf(ax), sinf(ax), 0, 0, -sinf(ax), cosf(ax), 0, 0, 0, 0, 1};
	float tr[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -5.2f, 1};
	float mv[16];
	mul(mv, rx, ry);
	mul(mv, tr, mv);
	mul(m, proj, mv);
}

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static size_t b64(char *out, const unsigned char *in, size_t n) {
	char *o = out;
	size_t i = 0;
	for (; i + 2 < n; i += 3) {
		unsigned v = in[i] << 16 | in[i + 1] << 8 | in[i + 2];
		*o++ = B64[v >> 18], *o++ = B64[v >> 12 & 63], *o++ = B64[v >> 6 & 63], *o++ = B64[v & 63];
	}
	if (i < n) {
		unsigned v = in[i] << 16 | (i + 1 < n ? in[i + 1] << 8 : 0);
		*o++ = B64[v >> 18], *o++ = B64[v >> 12 & 63];
		*o++ = i + 1 < n ? B64[v >> 6 & 63] : '=';
		*o++ = '=';
	}
	return o - out;
}

// One frame as a kitty image drawn at the cursor without moving it. Frames
// cycle through ids 1-3, each on top of the last (z = frame number), and a
// frame's image is deleted only two frames later. Ghostty draws nothing for a
// new image until its pixels are in, so deleting the previous frame at once
// (or replacing a single id) left blank moments: the cube flickered on the
// phone. The synchronized update (mode 2026) keeps a frame's commands together.
static void show(const unsigned char *rgb, int w, int h, int cols, int rows, unsigned char *z, char *enc, int frame) {
	int id = 1 + frame % 3, old = 1 + (frame + 1) % 3; // old: two frames ago
	uLongf zn = compressBound((uLong)w * h * 3);
	compress2(z, &zn, rgb, (uLong)w * h * 3, 1);
	size_t n = b64(enc, z, zn);
	fputs("\033[?2026h", stdout);
	for (size_t off = 0; off < n; off += 4096) {
		size_t len = n - off < 4096 ? n - off : 4096;
		int more = off + len < n;
		if (off == 0)
			printf("\033_Ga=T,i=%d,p=1,z=%d,q=2,C=1,f=24,o=z,s=%d,v=%d,c=%d,r=%d,m=%d;", id, frame + 1, w, h, cols, rows, more);
		else
			printf("\033_Gm=%d;", more);
		fwrite(enc + off, 1, len, stdout);
		fputs("\033\\", stdout);
	}
	if (frame >= 2) printf("\033_Ga=d,d=I,i=%d,q=2\033\\", old);
	fputs("\033[?2026l", stdout);
	fflush(stdout);
}

// A surfaceless EGL display with a current GLES 2 context (no window: the
// frames are read back).
static int start_gl(EGLDisplay *dpy, EGLint *major, EGLint *minor) {
	PFNEGLGETPLATFORMDISPLAYEXTPROC get_display = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
	*dpy = get_display ? get_display(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL) : EGL_NO_DISPLAY;
	if (*dpy == EGL_NO_DISPLAY || !eglInitialize(*dpy, major, minor)) return 0;
	static const EGLint cfg_attrs[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
		EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
	static const EGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
	EGLConfig cfg;
	EGLint ncfg = 0;
	if (!eglChooseConfig(*dpy, cfg_attrs, &cfg, 1, &ncfg) || ncfg < 1) return 0;
	eglBindAPI(EGL_OPENGL_ES_API);
	EGLContext ctx = eglCreateContext(*dpy, cfg, EGL_NO_CONTEXT, ctx_attrs);
	return ctx != EGL_NO_CONTEXT && eglMakeCurrent(*dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx);
}

int main(int argc, char **argv) {
	int info = 0;
	double secs = 6;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--info")) info = 1;
		else if (!strcmp(argv[i], "-s") && i + 1 < argc) secs = atof(argv[++i]);
		else {
			fprintf(stderr, "usage: moshi-gl [--info] [-s seconds]\n");
			return 2;
		}
	}

	// The GPU (virpipe) unless the caller picked a driver. When the page has
	// no GL renderer, virpipe aborts the process on its first call, so a child
	// tries it first; softpipe draws if the child doesn't come back clean.
	if (!getenv("GALLIUM_DRIVER")) {
		setenv("GALLIUM_DRIVER", "virpipe", 1);
		setenv("LIBGL_ALWAYS_SOFTWARE", "1", 1);
		pid_t pid = fork();
		if (pid == 0) {
			freopen("/dev/null", "w", stderr);
			EGLDisplay d;
			EGLint ma, mi;
			_exit(start_gl(&d, &ma, &mi) && glGetString(GL_RENDERER) ? 0 : 1);
		}
		int status = 0;
		if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
			setenv("GALLIUM_DRIVER", "softpipe", 1);
	}
	EGLDisplay dpy;
	EGLint major, minor;
	if (!start_gl(&dpy, &major, &minor)) die("no EGL display or GLES context");
	const char *renderer = (const char *)glGetString(GL_RENDERER);
	int on_gpu = !strncmp(renderer, "virgl", 5);
	if (info) {
		printf("EGL %d.%d  %s\n", major, minor, eglQueryString(dpy, EGL_VENDOR));
		printf("GL_VENDOR    %s\n", glGetString(GL_VENDOR));
		printf("GL_RENDERER  %s\n", renderer);
		printf("GL_VERSION   %s\n", glGetString(GL_VERSION));
		printf("GLSL         %s\n", glGetString(GL_SHADING_LANGUAGE_VERSION));
		return 0;
	}

	// Size the picture to the terminal: as many cells as fit, square pixels.
	struct winsize ws = {0};
	ioctl(1, TIOCGWINSZ, &ws);
	int tcols = ws.ws_col ? ws.ws_col : 44, trows = ws.ws_row ? ws.ws_row : 18;
	int cols = tcols - 4 < 40 ? tcols - 4 : 40;
	int rows = cols / 2;
	if (rows > trows - 5) rows = trows - 5, cols = rows * 2;
	if (rows < 4) rows = 4, cols = 8;
	int w = 256, h = 256;
	if (ws.ws_xpixel && ws.ws_ypixel) { // keep the cells' aspect
		double cw = (double)ws.ws_xpixel / tcols, ch = (double)ws.ws_ypixel / trows;
		h = (int)(w * (rows * ch) / (cols * cw));
	}

	GLuint fb, depth;
	glGenFramebuffers(1, &fb);
	glBindFramebuffer(GL_FRAMEBUFFER, fb);
	GLuint tex;
	glGenTextures(1, &tex);
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
	glGenRenderbuffers(1, &depth);
	glBindRenderbuffer(GL_RENDERBUFFER, depth);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, w, h);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) die("framebuffer incomplete");

	GLuint prog = glCreateProgram();
	glAttachShader(prog, shader(GL_VERTEX_SHADER, VS));
	glAttachShader(prog, shader(GL_FRAGMENT_SHADER, FS));
	glBindAttribLocation(prog, 0, "pos");
	glBindAttribLocation(prog, 1, "col");
	glLinkProgram(prog);
	glUseProgram(prog);
	GLint u_mvp = glGetUniformLocation(prog, "mvp");
	build_cube();
	GLuint vbo;
	glGenBuffers(1, &vbo);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof cube, cube, GL_STATIC_DRAW);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 24, (void *)0);
	glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 24, (void *)12);
	glViewport(0, 0, w, h);
	glEnable(GL_DEPTH_TEST);

	unsigned char *rgba = malloc((size_t)w * h * 4), *rgb = malloc((size_t)w * h * 3);
	unsigned char *z = malloc(compressBound((uLong)w * h * 3));
	char *enc = malloc(compressBound((uLong)w * h * 3) * 4 / 3 + 8);

	signal(SIGINT, on_int);
	signal(SIGTERM, on_int);
	printf("\n  \033[1m%s\033[0m\n  \033[2m%s\033[0m\n\n  ", on_gpu ? "OpenGL ES on this phone's GPU" : "OpenGL ES on the CPU (no GPU here)", renderer);
	// Room for the picture, then back to its top left.
	for (int i = 0; i < rows; i++) putchar('\n');
	printf("\033[%dA\033[2C\033[?25l", rows);
	fflush(stdout);

	// A first frame before the clock starts: compiling the shaders on the
	// page's WebGL takes about 2 s, and with the clock running the cube sat
	// still for that long and then jumped.
	{
		float m[16];
		mvp_at(m, 0, (float)w / h);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		glUniformMatrix4fv(u_mvp, 1, GL_FALSE, m);
		glDrawArrays(GL_TRIANGLES, 0, 36);
		glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
	}
	raw_input();
	// Pace by the terminal only when it answers. Moshi's Ghostty sends no
	// replies back (the sandbox's backpressure paces it instead: the page
	// reads the pty only while the app has room), and waiting for one there
	// froze the cube for the 2 s timeout. So ask once, before the clock.
	int paced = 0;
	if (tio_saved) {
		fputs("\033[5n", stdout);
		fflush(stdout);
		replies_owed = 1;
		paced = await_replies(0, 300);
	}
	// MOSHI_GL_TRACE=FILE: one line a frame (time, GL ms, ms waiting for the
	// terminal), for finding where a stall is.
	FILE *trace = getenv("MOSHI_GL_TRACE") ? fopen(getenv("MOSHI_GL_TRACE"), "w") : NULL;
	double start = now(), gpu = 0;
	int frames = 0;
	while (!stop) {
		// At most 120 frames a second, a ProMotion screen's rate; the terminal's
		// answers (below) set the real pace, so this goes as fast as the
		// terminal draws (Moshi's terminal ticks at 60 Hz today).
		double wait = start + frames / 120.0 - now();
		if (wait > 0) nanosleep(&(struct timespec){ 0, (long)(wait * 1e9) }, NULL);
		double t = now() - start;
		if (t >= secs) break;
		double g0 = now();
		float m[16];
		mvp_at(m, (float)t, (float)w / h);
		glClearColor(0.03f, 0.08f, 0.06f, 1);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		glUniformMatrix4fv(u_mvp, 1, GL_FALSE, m);
		glDrawArrays(GL_TRIANGLES, 0, 36);
		glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
		gpu += now() - g0;
		for (int y = 0; y < h; y++) { // GL rows are bottom-up
			const unsigned char *s = rgba + (size_t)(h - 1 - y) * w * 4;
			unsigned char *d = rgb + (size_t)y * w * 3;
			for (int x = 0; x < w; x++) d[x * 3] = s[x * 4], d[x * 3 + 1] = s[x * 4 + 1], d[x * 3 + 2] = s[x * 4 + 2];
		}
		double g1 = now();
		show(rgb, w, h, cols, rows, z, enc, frames);
		frames++;
		double w0 = now();
		if (paced) {
			fputs("\033[5n", stdout);
			fflush(stdout);
			replies_owed++;
			// A terminal that does not answer: stop asking.
			if (!await_replies(1, 2000) && !stop) paced = 0;
		}
		if (trace) fprintf(trace, "%4d %7.1f gl %6.1f show %6.1f wait %6.1f\n", frames, t * 1000, (g1 - g0) * 1000, (w0 - g1) * 1000, (now() - w0) * 1000);
	}
	double took = now() - start;
	if (trace) fclose(trace);
	// Collect the last answers so none is left for the shell to read as typing.
	if (tio_saved) {
		if (paced) await_replies(0, 500);
		if (replies_owed) tcflush(0, TCIFLUSH);
		tcsetattr(0, TCSANOW, &saved_tio);
	}
	// The picture goes with the program: a kitty image outlives clear and
	// Ctrl-L, so a frame left behind would cover the next commands' text.
	// The result line takes its place.
	printf("\033_Ga=d,d=I,i=1,q=2\033\\\033_Ga=d,d=I,i=2,q=2\033\\\033_Ga=d,d=I,i=3,q=2\033\\\r\033[J\033[?25h  \033[32m%.1f\033[0m fps · %dx%d · GL %.1f ms\n\n",
		frames / (took > 0 ? took : 1), w, h, frames ? gpu * 1000 / frames : 0);
	return 0;
}
