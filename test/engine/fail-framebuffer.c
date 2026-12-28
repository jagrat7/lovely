// Loaded into the engine under test: the first framebuffer it checks after the file FAIL_FRAMEBUFFER appears is
// incomplete, as when the graphics card has no memory left.
#define _GNU_SOURCE
#include <GL/gl.h>
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef void (*Function) (void);

static GLenum (*real) (GLenum target);

static GLenum check (GLenum target) { return unlink (getenv ("FAIL_FRAMEBUFFER")) == 0 ? 0 : real (target); }

// GLEW asks for every function of OpenGL past 1.1 by its name
Function glXGetProcAddressARB (const GLubyte* name) {
    Function (*get) (const GLubyte*) = dlsym (RTLD_NEXT, "glXGetProcAddressARB");
    if (strcmp ((const char*)name, "glCheckFramebufferStatus") != 0) {
	return get (name);
    }
    real = (GLenum (*) (GLenum))get (name);
    return (Function)check;
}
