// Loaded into the engine under test: the next call that uses the context after the file LOSE_CONTEXT
// appears fails like on a card that was reset or slept, without resetting anyone's card.
#define _GNU_SOURCE
#include <EGL/egl.h>
#include <dlfcn.h>
#include <stdlib.h>
#include <unistd.h>

static _Thread_local int lost;

static int lose (void) { return lost = unlink (getenv ("LOSE_CONTEXT")) == 0; }

EGLBoolean eglMakeCurrent (EGLDisplay display, EGLSurface draw, EGLSurface read, EGLContext context) {
    PFNEGLMAKECURRENTPROC real = dlsym (RTLD_NEXT, "eglMakeCurrent");
    return !lose () && real (display, draw, read, context);
}

EGLBoolean eglSwapBuffers (EGLDisplay display, EGLSurface surface) {
    PFNEGLSWAPBUFFERSPROC real = dlsym (RTLD_NEXT, "eglSwapBuffers");
    return !lose () && real (display, surface);
}

EGLint eglGetError (void) {
    PFNEGLGETERRORPROC real = dlsym (RTLD_NEXT, "eglGetError");
    const EGLint error = real ();
    return lost ? lost = 0, EGL_CONTEXT_LOST : error;
}
