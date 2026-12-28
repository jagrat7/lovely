// Loaded into the engine under test: writes a line to the file STRICT_EGL for each window surface that is destroyed
// while it is current, and for OpenGL objects that are deleted without a current context, which frees nothing.
#define _GNU_SOURCE
#include <EGL/egl.h>
#include <GL/gl.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

static void fault (const char* what) {
    FILE* log = fopen (getenv ("STRICT_EGL"), "a");
    fprintf (log, "%s\n", what);
    fclose (log);
}

EGLBoolean eglDestroySurface (EGLDisplay display, EGLSurface surface) {
    PFNEGLDESTROYSURFACEPROC real = dlsym (RTLD_NEXT, "eglDestroySurface");
    if (eglGetCurrentSurface (EGL_DRAW) == surface) {
	fault ("a surface was destroyed while it was current");
    }
    return real (display, surface);
}

void glDeleteTextures (GLsizei count, const GLuint* textures) {
    void (*real) (GLsizei, const GLuint*) = dlsym (RTLD_NEXT, "glDeleteTextures");
    if (eglGetCurrentContext () == EGL_NO_CONTEXT) {
	fault ("textures were deleted without a context");
    }
    real (count, textures);
}
