// Only the private engine loads this. Make one real swap report context loss
// after the test has seen the clip playing, without resetting anyone's GPU.
#define _GNU_SOURCE
#include <EGL/egl.h>
#include <dlfcn.h>
#include <stdlib.h>
#include <unistd.h>

static _Thread_local int lost;

EGLBoolean eglSwapBuffers (EGLDisplay display, EGLSurface surface) {
    const char* marker = getenv ("LOSE_CONTEXT");
    if (marker && unlink (marker) == 0) {
	lost = 1;
	return EGL_FALSE;
    }
    PFNEGLSWAPBUFFERSPROC swap = dlsym (RTLD_NEXT, "eglSwapBuffers");
    return swap (display, surface);
}

EGLint eglGetError (void) {
    if (lost) {
	lost = 0;
	return EGL_CONTEXT_LOST;
    }
    PFNEGLGETERRORPROC error = dlsym (RTLD_NEXT, "eglGetError");
    return error ();
}
